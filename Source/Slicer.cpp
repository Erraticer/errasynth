#include "Slicer.h"

#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <cmath>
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

} // namespace

std::vector<int> detectOnsets (const juce::AudioBuffer<float>& audio, double sampleRate,
                               const Options& options, Result* out)
{
    std::vector<int> onsets;

    const int length = audio.getNumSamples();
    if (length < kFftSize || sampleRate <= 0.0)
        return onsets;

    const int hop = hopFor (sampleRate);
    const int numChannels = juce::jmax (1, audio.getNumChannels());

    //  Mix to one channel for the detector. The kit keeps the source's channels;
    //  this copy exists only so a hit panned hard left still registers, and it is
    //  the average rather than the sum so a stereo file does not read 6 dB louder
    //  than a mono one.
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
        result.forcedPieces = (int) cutAt.size();
        windowSeconds = (double) juce::jmax (1, length / windows) / sampleRate;

        if (! options.force)
        {
            result.note = "this is continuous sound, not hits: "
                        + juce::String (result.onsetsFound) + " cuts in "
                        + juce::String (seconds, 1) + " s ("
                        + juce::String (result.density, 1) + " per second). A kit needs "
                          "gaps between the sounds - try a shorter excerpt of one hit at a time";
            return result;
        }

        result.forced = true;
    }

    //  The cut sits one hop *before* the detected frame centre. The detector
    //  fires on the frame that first contains the attack, so cutting at the
    //  centre keeps the attack in the next piece - which is the piece that should
    //  have it, and the reason this is a pre-roll rather than a plain cut.
    const int preRoll = hopFor (sampleRate);

    std::vector<int> cuts;
    cuts.reserve (cutAt.size());
    for (int onset : cutAt)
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
    else
        parts.add (juce::String ((int) result.pieces.size()) + " piece"
                   + (result.pieces.size() == 1 ? "" : "s"));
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
