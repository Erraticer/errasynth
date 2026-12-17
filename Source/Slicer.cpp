#include "Slicer.h"

#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>

namespace osslice
{

namespace
{

constexpr int kFftOrder = 10;
constexpr int kFftSize  = 1 << kFftOrder;
constexpr int kNumBins  = kFftSize / 2;

//  ~5.8 ms at 44.1 kHz. The cut point is placed from a frame's *centre*, so this
//  is also how wrong a cut can be, and the caller's pre-roll has to be at least
//  this big or a hit loses its attack. Finer would cost linear time for nothing:
//  the shortest gap a kit cares about is 30-40 ms.
int hopFor (double sampleRate)
{
    return juce::jmax (64, (int) std::lround (sampleRate * 0.0058));
}

//  Median of a copy, because the caller's window is a view of the flux array and
//  sorting it in place would destroy the signal.
float medianOf (std::vector<float> v)
{
    if (v.empty())
        return 0.0f;

    const auto mid = v.begin() + (v.size() / 2);
    std::nth_element (v.begin(), mid, v.end());
    return *mid;
}

float percentileOf (std::vector<float> v, float fraction)
{
    if (v.empty())
        return 0.0f;

    const size_t at = (size_t) juce::jlimit<size_t> (0, v.size() - 1,
                                                     (size_t) (fraction * (float) (v.size() - 1)));
    std::nth_element (v.begin(), v.begin() + at, v.end());
    return v[at];
}

//  One channel-mixed frame of log-compressed magnitudes. Compression before the
//  difference matters: without it a kick's 60 Hz energy is three orders of
//  magnitude above a hi-hat's 8 kHz, and a hi-hat landing on a kick contributes
//  nothing to the sum - the kit comes out with kicks only.
void frameMagnitudes (juce::dsp::FFT& fft, const std::vector<float>& mono,
                      int offset, int size, const std::vector<float>& window,
                      std::vector<float>& out)
{
    std::vector<float> scratch ((size_t) (2 * kFftSize), 0.0f);

    for (int i = 0; i < kFftSize; ++i)
    {
        const int at = offset + i;
        scratch[(size_t) i] = (at >= 0 && at < size) ? mono[(size_t) at] * window[(size_t) i] : 0.0f;
    }

    fft.performFrequencyOnlyForwardTransform (scratch.data());

    //  JUCE leaves the transform unnormalised, so a full-scale sine reads ~256
    //  here. Dividing puts a full-scale sine at 0.5 and keeps the numbers below
    //  independent of the FFT size.
    constexpr float kNormalise = 1.0f / (float) kFftSize;

    out.resize ((size_t) kNumBins);
    for (int b = 0; b < kNumBins; ++b)
    {
        const float mag = scratch[(size_t) b] * kNormalise;
        //  log1p of the power, scaled so a musically quiet bin still survives the
        //  rounding: 1 % of full scale lands at 0.095, full scale at 5.5.
        out[(size_t) b] = std::log1p (mag * mag * 1000.0f);
    }
}

//  One cut per equal window, across the whole material.
//
//  The ceiling's own answer - "keep the first maxSlices" - is right for a drum
//  loop (the kit is the first 18 seconds, and the fix is to load a shorter
//  excerpt) and wrong here, for a reason the numbers made obvious first: a
//  25.6 s selection produced 280 cuts, the table holds 64, and taking the first
//  64 covers **5.8 s** of it. The user framed 25.6 s; handing back a fifth of
//  that with no sign the rest exists reads as a bug, not as a limit.
//
//  So: divide the material into `windows` equal spans and keep the *first* onset
//  in each. An empty window contributes nothing, so the count is at most
//  `windows`, and a sparse passage simply gets a longer piece - which is what it
//  sounds like anyway.
//
//  First rather than loudest: the flux that found them is local to detectOnsets
//  and is not carried this far, and on material dense enough to reach the guard
//  the first and the strongest onset in a 400 ms window are the same event to
//  within a few milliseconds.
std::vector<int> thinOnePerWindow (const std::vector<int>& onsets, int length, int windows)
{
    if (onsets.empty() || length <= 0 || windows <= 0)
        return onsets;

    const int window = juce::jmax (1, length / windows);

    std::vector<int> kept;
    kept.reserve ((size_t) juce::jmin (onsets.size(), (size_t) windows));

    for (int onset : onsets)
        if (kept.empty() || onset / window > kept.back() / window)
            kept.push_back (onset);

    return kept;
}

//  One channel, averaged. The kit keeps the source's channels; this copy exists
//  so a hit panned hard left still registers, and it is the average rather than
//  the sum so a stereo file does not read 6 dB louder than a mono one.
std::vector<float> mixToMono (const juce::AudioBuffer<float>& audio, int length)
{
    const int numChannels = juce::jmax (1, audio.getNumChannels());

    std::vector<float> mono ((size_t) length, 0.0f);

    for (int c = 0; c < numChannels; ++c)
    {
        const float* src = audio.getReadPointer (c);
        for (int i = 0; i < length; ++i)
            mono[(size_t) i] += src[i];
    }

    if (numChannels > 1)
        for (auto& s : mono)
            s /= (float) numChannels;

    return mono;
}

//  Nine log-spaced bands, in dB relative to the loudest one.
//
//  Whether two hits are the same instrument is a question about *shape*, not
//  about level: the piece's gain already carries how loud it was. Relative to
//  its own loudest band also means a quiet take and a loud one group together,
//  which is what "the same snare, hit twice" should do.
//
//  Nine bands is coarse on purpose. Finer and the same drum splits by how hard
//  it was hit; coarser and a kick joins a tom.
constexpr int kNumBands = 9;

void bandShapeOf (juce::dsp::FFT& fft, const std::vector<float>& mono, int length,
                  const std::vector<float>& window, double sampleRate,
                  int offset, std::array<float, kNumBands>& out)
{
    std::vector<float> scratch ((size_t) (2 * kFftSize), 0.0f);

    for (int i = 0; i < kFftSize; ++i)
    {
        const int at = offset + i;
        scratch[(size_t) i] = (at >= 0 && at < length)
                                ? mono[(size_t) at] * window[(size_t) i] : 0.0f;
    }

    fft.performFrequencyOnlyForwardTransform (scratch.data());

    static const double edges[kNumBands - 1] = { 60.0, 120.0, 240.0, 480.0,
                                                 960.0, 1920.0, 3840.0, 7680.0 };

    float band[kNumBands] = {};
    int lo = 1;     //  bin 0 is a DC offset, not a sound

    for (int b = 0; b < kNumBands; ++b)
    {
        int hi = kNumBins;

        if (b < kNumBands - 1)
            hi = (int) std::lround (juce::jlimit (0.0, (double) kNumBins,
                                                  edges[b] * kFftSize / sampleRate));

        hi = juce::jlimit (juce::jmin (lo, kNumBins - 1) + 1, kNumBins, hi);

        double sum = 0.0;
        for (int k = juce::jmin (lo, kNumBins - 1); k < hi; ++k)
            sum += (double) scratch[(size_t) k] * scratch[(size_t) k];

        band[b] = (float) (10.0 * std::log10 (sum + 1.0e-12));
        lo = hi;
    }

    float top = band[0];
    for (int b = 1; b < kNumBands; ++b)
        top = juce::jmax (top, band[b]);

    for (int b = 0; b < kNumBands; ++b)
        out[(size_t) b] = band[b] - top;
}

float voiceDistance (const std::array<float, kNumBands>& a, const std::array<float, kNumBands>& b)
{
    double sum = 0.0;
    for (size_t i = 0; i < kNumBands; ++i)
    {
        const double d = (double) a[i] - (double) b[i];
        sum += d * d;
    }

    return (float) std::sqrt (sum / (double) kNumBands);
}

//  One key per sound: group the pieces by shape, keep one instance per group.
//
//  Complete-link agglomeration, globally: merge the closest pair first, and a
//  group may only grow while its *worst* pair stays within `threshold`, so it
//  cannot creep across the material by transitivity. Single-link does exactly
//  that - a piano note is close to its neighbour, the neighbour to the next - and
//  on real material it merged 61 of 62 pieces into one "sound", which is a grand
//  piano with one key on it.
//
//  The first version of this was greedy: walk the pieces in time order and join
//  the nearest group that will have you. Against the same material it merged far
//  harder than the criterion intends - a drum loop the global pass called seven
//  sounds came out as three - because each group's worst member walks towards
//  the threshold and every later piece is measured against that walk.
//  Closest-pair-first costs O(n^3) on a list of a few hundred and is the
//  criterion the threshold actually describes.
//
//  The instance kept is the one whose tail had decayed furthest at its own cut:
//  the least truncated take of that sound. This is the answer to "too short"
//  that does not invent audio - a closed hat is 75 ms in every instance it
//  appears in, and stays 75 ms, because that is what a closed hat is.
std::vector<Piece> keepOnePerSound (const std::vector<Piece>& pieces,
                                    const std::vector<std::array<float, kNumBands>>& shapes,
                                    const std::vector<float>& tailDb,
                                    float threshold,
                                    int   longEnoughSamples,
                                    int*  groupsOut)
{
    const int count = (int) pieces.size();

    std::vector<std::vector<int>> members ((size_t) count);
    std::vector<bool> alive ((size_t) count, true);

    for (int i = 0; i < count; ++i)
        members[(size_t) i] = { i };

    //  Distance between clusters, held as the linkage (their worst pair) and
    //  updated with Lance-Williams' max rule when two of them merge. Mirrored so
    //  either order of the indices reads the same value.
    std::vector<float> d ((size_t) count * (size_t) count, 0.0f);

    for (int i = 0; i < count; ++i)
        for (int j = i + 1; j < count; ++j)
        {
            const float dij = voiceDistance (shapes[(size_t) i], shapes[(size_t) j]);
            d[(size_t) i * (size_t) count + (size_t) j] = dij;
            d[(size_t) j * (size_t) count + (size_t) i] = dij;
        }

    while (true)
    {
        float best = std::numeric_limits<float>::max();
        int   into = -1, from = -1;

        for (int i = 0; i < count; ++i)
        {
            if (! alive[(size_t) i])
                continue;

            for (int j = i + 1; j < count; ++j)
            {
                if (! alive[(size_t) j])
                    continue;

                const float dij = d[(size_t) i * (size_t) count + (size_t) j];

                if (dij <= threshold && dij < best)
                {
                    best = dij;
                    into = i;
                    from = j;
                }
            }
        }

        if (from < 0)
            break;

        for (int k = 0; k < count; ++k)
        {
            if (! alive[(size_t) k] || k == into || k == from)
                continue;

            const float merged = juce::jmax (d[(size_t) into * (size_t) count + (size_t) k],
                                             d[(size_t) from * (size_t) count + (size_t) k]);
            d[(size_t) into * (size_t) count + (size_t) k] = merged;
            d[(size_t) k * (size_t) count + (size_t) into] = merged;
        }

        members[(size_t) into].insert (members[(size_t) into].end(),
                                       members[(size_t) from].begin(),
                                       members[(size_t) from].end());
        members[(size_t) from].clear();
        alive[(size_t) from] = false;
    }

    std::vector<Piece> kept;
    kept.reserve ((size_t) count);

    int groups = 0;

    for (int i = 0; i < count; ++i)
    {
        const auto& group = members[(size_t) i];

        if (group.empty())
            continue;

        ++groups;

        //  Which instance speaks for the family. First choice: one long enough
        //  to be played (Options::minKeyMs), because a family usually contains
        //  both a truncated take and a full one. Among those - or among all of
        //  them, when the family is short by nature - the least truncated.
        int pick = -1;

        for (int member : group)
        {
            if (pick < 0)
            {
                pick = member;
                continue;
            }

            const bool memberLong = pieces[(size_t) member].end - pieces[(size_t) member].start
                                      >= longEnoughSamples;
            const bool pickLong = pieces[(size_t) pick].end - pieces[(size_t) pick].start
                                    >= longEnoughSamples;

            if (memberLong != pickLong)
            {
                if (memberLong)
                    pick = member;

                continue;
            }

            const int memberLength = pieces[(size_t) member].end - pieces[(size_t) member].start;
            const int pickLength = pieces[(size_t) pick].end - pieces[(size_t) pick].start;

            if (tailDb[(size_t) member] < tailDb[(size_t) pick]
                || (tailDb[(size_t) member] == tailDb[(size_t) pick] && memberLength > pickLength))
                pick = member;
        }

        kept.push_back (pieces[(size_t) pick]);
    }

    if (groupsOut != nullptr)
        *groupsOut = groups;

    //  Keys follow the take, not the order the groups were discovered in.
    std::sort (kept.begin(), kept.end(),
               [] (const Piece& a, const Piece& b) { return a.start < b.start; });

    return kept;
}

} // namespace

std::vector<int> detectOnsets (const juce::AudioBuffer<float>& audio, double sampleRate,
                               const Options& options, Result* out)
{
    std::vector<int> onsets;

    const int length = audio.getNumSamples();
    if (length < kFftSize || sampleRate <= 0.0)
        return onsets;

    const int hop = hopFor (sampleRate);

    const std::vector<float> mono = mixToMono (audio, length);

    //  fillWindowingTables, not multiplyWithWindowingTable: a std::vector<float>
    //  of a size is value-initialised, so multiplying a table into it multiplies
    //  by zero. That mistake costs nothing visible - every magnitude comes out 0,
    //  every difference is 0, and the detector reports "no transients" for a
    //  drum loop. It was found by exactly that symptom.
    std::vector<float> window ((size_t) kFftSize, 0.0f);
    juce::dsp::WindowingFunction<float> hann ((size_t) kFftSize,
                                             juce::dsp::WindowingFunction<float>::hann,
                                             false);
    hann.fillWindowingTables (window.data(), (size_t) kFftSize,
                              juce::dsp::WindowingFunction<float>::hann, false);

    juce::dsp::FFT fft (kFftOrder);

    const int frames = (length - kFftSize) / hop + 1;
    if (out != nullptr)
        out->frames = frames;

    if (frames < 3)
        return onsets;

    std::vector<float> flux ((size_t) frames, 0.0f);
    std::vector<float> previous, current;

    for (int f = 0; f < frames; ++f)
    {
        frameMagnitudes (fft, mono, f * hop, length, window, current);

        if (f > 0)
        {
            double sum = 0.0;
            for (int b = 0; b < kNumBins; ++b)
            {
                const float d = current[(size_t) b] - previous[(size_t) b];
                if (d > 0.0f)
                    sum += (double) d;
            }
            flux[(size_t) f] = (float) (sum / kNumBins);
        }

        previous.swap (current);
    }

    //  Adaptive line. The median in a window around each frame says what "quiet
    //  for this passage" is; the 90th percentile of the whole file says how far
    //  above that a hit usually sits. Both are needed: the median alone makes a
    //  drum roll at a constant level read as one hit every window, and the
    //  percentile alone makes a take that is loud throughout read as silent.
    const int halfWindow = juce::jmax (2, (int) std::lround (sampleRate * 0.05 / hop));

    const float p90 = percentileOf (flux, 0.90f);
    const float p50 = percentileOf (flux, 0.50f);
    const float spread = juce::jmax (p90 - p50, juce::jmax (p50 * 0.5f, 1.0e-6f));

    const float margin = (0.25f + 0.90f * (1.0f - juce::jlimit (0.0f, 1.0f, options.sensitivity)))
                       * spread;

    if (out != nullptr)
    {
        out->threshold = margin;
        out->fluxP50 = p50;
        out->fluxP90 = p90;
        out->fluxPeak = percentileOf (flux, 1.0f);
        out->aboveLine = 0;
        out->localMaxima = 0;
    }

    std::vector<float> local;
    for (int f = 1; f < frames - 1; ++f)
    {
        const float here = flux[(size_t) f];
        if (here <= 0.0f)
            continue;

        const int from = juce::jmax (0, f - halfWindow);
        const int to   = juce::jmin (frames - 1, f + halfWindow);
        local.assign (flux.begin() + from, flux.begin() + to + 1);

        if (here <= medianOf (local) + margin)
            continue;

        if (out != nullptr)
            ++out->aboveLine;

        //  A plateau keeps its first frame: `>=` on the way up, `>` on the way
        //  down. Without that asymmetry a single hit whose flux saturates for two
        //  frames would be counted twice.
        if (here < flux[(size_t) f - 1] || here <= flux[(size_t) f + 1])
            continue;

        if (out != nullptr)
            ++out->localMaxima;

        onsets.push_back (juce::jlimit (0, length - 1, f * hop + kFftSize / 2));
    }

    //  Two hits closer than minGap are one hit. Keeping the stronger of the two
    //  rather than the first is what makes a flam collapse to its body instead of
    //  to its grace note.
    const int minGap = juce::jmax (1, (int) std::lround (options.minGapMs * sampleRate / 1000.0));

    std::vector<int> merged;
    for (int onset : onsets)
    {
        if (! merged.empty() && onset - merged.back() < minGap)
        {
            const int frame = juce::jlimit (0, frames - 1, onset / hop);
            const int keptFrame = juce::jlimit (0, frames - 1, merged.back() / hop);

            if (flux[(size_t) frame] > flux[(size_t) keptFrame])
                merged.back() = onset;

            continue;
        }

        merged.push_back (onset);
    }

    return merged;
}

Result slice (const juce::AudioBuffer<float>& audio, double sampleRate, const Options& options)
{
    Result result;

    const int length = audio.getNumSamples();
    if (length <= 0 || sampleRate <= 0.0)
    {
        result.note = "the audio is empty";
        return result;
    }

    const std::vector<int> onsets = detectOnsets (audio, sampleRate, options, &result);
    result.onsetsFound = (int) onsets.size();

    if (onsets.empty())
    {
        result.note = "no transients found - this sounds like a sustained or continuous "
                      "recording, and a kit needs hits with gaps between them";
        return result;
    }

    const double seconds = (double) length / sampleRate;
    result.density = seconds > 0.0 ? (float) ((double) result.onsetsFound / seconds) : 0.0f;

    //  Where the cuts go: every onset, unless the material is dense enough that
    //  the table cannot hold them - then one per equal window (see
    //  thinOnePerWindow). `windowSeconds` is only for the sentence at the end.
    //
    //  Both branches compute this, including the refusal: the number is what the
    //  caller offers as a button, so it has to be the number the same code would
    //  deliver, not an estimate from the outside.
    std::vector<int> cutAt = onsets;
    double windowSeconds = 0.0;

    if (result.density > options.maxDensityPerSecond)
    {
        const int windows = juce::jmax (1, options.maxSlices);
        cutAt = thinOnePerWindow (onsets, length, windows);
        // The offered key count is only known after filtering and grouping.
        windowSeconds = (double) juce::jmax (1, length / windows) / sampleRate;

        result.forced = options.force;
    }

    //  No key shorter than minKeyMs, while every key is a hit.
    //
    //  A hit closer than that to the piece it would start does not start one: it
    //  stays inside the piece before it, and that piece ends up holding two hits.
    //  This is the difference between a fragment and a sound, and without it the
    //  shortest keys on real material were 41-75 ms.
    //
    //  When the pieces are grouped by sound this fold happens later and more
    //  carefully - a short piece only joins its neighbour if that neighbour is
    //  the same instrument (see the grouping block). Folding on length alone
    //  here would swallow every hi-hat on a drum loop, which is a missing sound
    //  rather than a short key.
    const int minKey = juce::jmax (1, (int) std::lround (options.minKeyMs * sampleRate / 1000.0));

    std::vector<int> spaced;
    spaced.reserve (cutAt.size());

    for (int onset : cutAt)
    {
        if (! options.onePerSound && ! spaced.empty() && onset - spaced.back() < minKey)
        {
            ++result.hitsFolded;
            continue;
        }

        spaced.push_back (onset);
    }

    //  The cut sits one hop *before* the detected frame centre. The detector
    //  fires on the frame that first contains the attack, so cutting at the
    //  centre keeps the attack in the next piece - which is the piece that should
    //  have it, and the reason this is a pre-roll rather than a plain cut.
    const int preRoll = hopFor (sampleRate);

    std::vector<int> cuts;
    cuts.reserve (spaced.size());
    for (int onset : spaced)
        cuts.push_back (juce::jmax (0, onset - preRoll));

    std::vector<Piece> pieces;
    pieces.reserve (cuts.size());

    for (size_t k = 0; k < cuts.size(); ++k)
    {
        Piece piece;
        piece.start = cuts[k];
        piece.end   = (k + 1 < cuts.size()) ? cuts[k + 1] : length;

        if (piece.end <= piece.start)
            continue;

        //  Peak over all channels, so a hit that lives only in the side channel
        //  still counts as material.
        float peak = 0.0f;
        int peakAt = piece.start;
        for (int c = 0; c < audio.getNumChannels(); ++c)
        {
            const float* src = audio.getReadPointer (c);
            for (int i = piece.start; i < piece.end; ++i)
            {
                const float a = std::abs (src[i]);
                if (a > peak)
                {
                    peak = a;
                    peakAt = i;
                }
            }
        }

        piece.peak = peak;
        piece.peakIndex = peakAt - piece.start;
        pieces.push_back (piece);
    }

    //  Too short to be a piece. Folded forward rather than dropped: the fragment
    //  is the tail of a real hit, and deleting it would cut that hit's decay in
    //  half at a point the user did not choose.
    const int minPiece = juce::jmax (1, (int) std::lround (options.minPieceMs * sampleRate / 1000.0));

    std::vector<Piece> kept;
    kept.reserve (pieces.size());
    for (auto& piece : pieces)
    {
        if (! kept.empty() && piece.end - piece.start < minPiece)
        {
            kept.back().end = piece.end;
            kept.back().peak = juce::jmax (kept.back().peak, piece.peak);
            if (piece.peak > kept.back().peak)
                kept.back().peakIndex = piece.start - kept.back().start + piece.peakIndex;

            ++result.droppedShort;
            continue;
        }

        kept.push_back (piece);
    }

    //  Silence is not a hit. A transient detector fires on the *envelope* of a
    //  fade-in too, and a key that plays nothing is a key the user reports as
    //  broken - better to say "I dropped four silent pieces" than to hand over a
    //  table with holes in it.
    std::vector<Piece> audible;
    audible.reserve (kept.size());
    for (auto& piece : kept)
    {
        if (piece.peak < 1.0e-4f)   // ~ -80 dBFS
        {
            ++result.droppedSilent;
            continue;
        }

        audible.push_back (piece);
    }

    //  One key per sound, before the ceiling - not after. Grouping after the
    //  ceiling would cluster whatever the first 64 keys happened to be, which is
    //  the first eighteen seconds of a thirty-second take: the sounds that only
    //  appear later would never be offered, and the count would say "9 sounds"
    //  about a kit that heard a third of the material.
    if (options.onePerSound && audible.size() > 1)
    {
        const std::vector<float> mono = mixToMono (audio, length);

        std::vector<float> window ((size_t) kFftSize, 0.0f);
        juce::dsp::WindowingFunction<float> hann ((size_t) kFftSize,
                                                 juce::dsp::WindowingFunction<float>::hann,
                                                 false);
        hann.fillWindowingTables (window.data(), (size_t) kFftSize,
                                  juce::dsp::WindowingFunction<float>::hann, false);

        juce::dsp::FFT fft (kFftOrder);

        std::vector<std::array<float, kNumBands>> shapes (audible.size());
        std::vector<float> tailDb (audible.size(), 0.0f);

        const int tailSpan = juce::jmax (16, (int) std::lround (sampleRate * 0.015));

        //  How far a piece had decayed at its own cut point, against its own
        //  peak. The instance with the lowest number is the least truncated take
        //  of that sound, and that is the one worth a key.
        auto tailOf = [&mono, tailSpan] (const Piece& piece)
        {
            const int from = juce::jmax (piece.start, piece.end - tailSpan);
            double sum = 0.0;
            int count = 0;

            for (int i = from; i < piece.end; ++i)
            {
                const double v = mono[(size_t) i];
                sum += v * v;
                ++count;
            }

            const float rms = count > 0 ? (float) std::sqrt (sum / (double) count) : 0.0f;
            return 20.0f * std::log10 (1.0e-7f + rms / juce::jmax (1.0e-7f, piece.peak));
        };

        for (size_t p = 0; p < audible.size(); ++p)
        {
            const Piece& piece = audible[p];

            //  One frame 40 ms in, i.e. inside the hit's body rather than its
            //  first millisecond: the attack's first sample is mostly the room
            //  and the converter, and a later frame is the room only.
            const int at = juce::jlimit (piece.start, juce::jmax (piece.start, piece.end - kFftSize),
                                         piece.start + (int) std::lround (sampleRate * 0.04));

            bandShapeOf (fft, mono, length, window, sampleRate, at, shapes[p]);
            tailDb[p] = tailOf (piece);
        }

        //  Too short to be played, and the same sound as the piece before it: the
        //  two become one piece, which is then long enough.
        //
        //  "The same sound" is the whole condition. Folding on length alone is
        //  what the first version did, and on an 8 s drum loop it swallowed every
        //  hi-hat - they arrive every 110-186 ms - so the kit came out with kick,
        //  kick-ish and snare, and no hats. A short key is a worse key; a missing
        //  sound is a broken kit. Repeated hits of one instrument are exactly the
        //  case where merging costs nothing: the key plays that instrument twice
        //  instead of once, and the user gets a piece they can hold.
        std::vector<Piece> folded;
        std::vector<std::array<float, kNumBands>> foldedShapes;
        std::vector<float> foldedTail;

        folded.reserve (audible.size());
        foldedShapes.reserve (audible.size());
        foldedTail.reserve (audible.size());

        for (size_t p = 0; p < audible.size(); ++p)
        {
            const Piece& piece = audible[p];

            if (! folded.empty()
                && piece.end - piece.start < minKey
                && voiceDistance (shapes[p], foldedShapes.back()) <= options.soundMergeDb)
            {
                folded.back().end = piece.end;
                folded.back().peak = juce::jmax (folded.back().peak, piece.peak);
                ++result.hitsFolded;
                continue;
            }

            folded.push_back (piece);
            foldedShapes.push_back (shapes[p]);
            foldedTail.push_back (tailDb[p]);
        }

        //  The pieces that grew have a new cut point, so their tail is measured
        //  again. Their shape is not: it belongs to the attack, which has not
        //  moved.
        for (size_t p = 0; p < folded.size(); ++p)
            foldedTail[p] = tailOf (folded[p]);

        int groups = 0;
        std::vector<Piece> grouped = keepOnePerSound (folded, foldedShapes, foldedTail,
                                                     options.soundMergeDb, minKey, &groups);

        //  The length guarantee, and it has to come last.
        //
        //  A family whose every instance is short keeps a short representative -
        //  on a piano, four of nineteen sounds came out at 41-99 ms - and a key
        //  you cannot press is not a key. Folding cannot fix this from the family
        //  side: the instances are short because another hit arrives inside them,
        //  not because the sound is wrong. So the kept piece is allowed to ring
        //  into whatever comes next, which is the same trade as the folding
        //  above - one key holds the following hit - and is what "a whole stretch
        //  can be a key, as long as it is long enough" means when it has to be
        //  decided frame by frame.
        for (auto& piece : grouped)
        {
            if (piece.start >= length || piece.end - piece.start >= minKey)
                continue;

            const int wantEnd = juce::jmin (length, piece.start + minKey);

            //  Counted the same way as the folds: the hits that now live inside
            //  a key instead of getting one of their own.
            for (const auto& other : folded)
                if (other.start > piece.end && other.start < wantEnd)
                    ++result.hitsFolded;

            piece.end = wantEnd;
        }

        result.soundsFound = groups;
        result.soundsDropped = (int) folded.size() - (int) grouped.size();
        audible = std::move (grouped);
    }

    //  More hits than keys. The table's ceiling is the limit, and the pieces kept
    //  are the ones from the *start* in time order.
    //
    //  Ranking by loudness was the first thing tried and it is wrong here, for a
    //  reason the numbers made obvious: on a 30 s loop it keeps the loud hits and
    //  drops the quiet ones, so the kit that comes out has a hi-hat that appears
    //  in bar 1 and bar 5 but not bar 3 - a shape that has nothing to do with the
    //  music and that the user cannot explain. Keeping the first N is at least an
    //  honest answer to "it stopped at 64": the kit is the first 18 seconds, and
    //  the fix is a shorter excerpt, which the caller is told.
    if ((int) audible.size() > juce::jmax (1, options.maxSlices))
    {
        result.droppedOver = (int) audible.size() - juce::jmax (1, options.maxSlices);
        audible.resize ((size_t) juce::jmax (1, options.maxSlices));
    }

    if (result.density > options.maxDensityPerSecond)
    {
        result.forcedPieces = (int) audible.size();
        if (! options.force)
        {
            result.note = "this is continuous sound, not hits: "
                        + juce::String (result.onsetsFound) + " cuts in "
                        + juce::String (seconds, 1) + " s ("
                        + juce::String (result.density, 1) + " per second). A kit needs "
                          "gaps between the sounds - try a shorter excerpt of one hit at a time";
            return result;
        }
    }

    if (audible.empty())
    {
        result.note = "found " + juce::String (result.onsetsFound)
                    + " transients but every one of them was silent or too short";
        return result;
    }

    result.pieces = std::move (audible);
    result.ok = true;

    juce::StringArray parts;

    //  A forced cut says so, with both numbers: "cut anyway" is a promise the
    //  caller made on the user's behalf, and what arrived has to be checkable
    //  against it ("64 of 280, one per 0.40 s window").
    if (result.forced)
        parts.add ("cut anyway - " + juce::String ((int) result.pieces.size()) + " of "
                   + juce::String (result.onsetsFound) + " cuts, one per "
                   + juce::String (windowSeconds, 2) + " s window");
    else if (result.soundsFound > 0)
        parts.add (juce::String ((int) result.pieces.size()) + " sound"
                   + (result.pieces.size() == 1 ? "" : "s") + " from "
                   + juce::String (result.onsetsFound) + " hits");
    else
        parts.add (juce::String ((int) result.pieces.size()) + " piece"
                   + (result.pieces.size() == 1 ? "" : "s"));

    if (result.hitsFolded > 0)
        parts.add (juce::String (result.hitsFolded) + " closer than "
                   + juce::String (options.minKeyMs) + " ms, kept with the hit before");

    if (result.droppedShort > 0)
        parts.add (juce::String (result.droppedShort) + " too short to be a key");
    if (result.droppedSilent > 0)
        parts.add (juce::String (result.droppedSilent) + " silent");
    if (result.droppedOver > 0)
        parts.add (juce::String (result.droppedOver)
                   + " past the key limit - load a shorter excerpt to reach them");

    result.note = parts.joinIntoString (", ");
    return result;
}

juce::String pieceName (int index, int total)
{
    const int digits = total < 10 ? 1 : (total < 100 ? 2 : 3);
    return juce::String (index + 1).paddedLeft ('0', digits);
}

} // namespace osslice
