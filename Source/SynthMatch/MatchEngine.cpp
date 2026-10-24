#define NOMINMAX
#define WIN32_LEAN_AND_MEAN

#include "MatchEngine.h"

#include "Loudness.h"
#include "OnsetTrack.h"
#include "OrtSession.h"
#include "PitchTrack.h"
#include "WavetablePick.h"

#include <algorithm>
#include <cmath>

namespace ossm
{
namespace
{

//  The ADSR head.  Sizes are the graph's declared shapes, not preferences:
//  wtsv2_tail.onnx was exported with loudness (1,400,1) and wavetables (1,1,512).
bool runAdsrHead (const std::vector<float>& loudnessNormalised,
                  const std::vector<float>& wavetable512,
                  MatchResult& out)
{
    OrtSession& session = tailSession();
    if (! session.isOpen())
    {
        out.error = session.error().empty() ? "ADSR model unavailable" : session.error();
        return false;
    }

    std::vector<float> lo ((size_t) 400 * 1, 0.0f);
    for (int i = 0; i < 400; ++i)
        lo[(size_t) i] = loudnessNormalised[(size_t) i];

    std::vector<float> wt ((size_t) 512, 0.0f);
    if (wavetable512.size() == 512)
        wt = wavetable512;
    else
        for (int i = 0; i < 512 && i < (int) wavetable512.size(); ++i)
            wt[(size_t) i] = wavetable512[(size_t) i];

    const std::vector<int64_t> loShape { 1, 400, 1 };
    const std::vector<int64_t> wtShape { 1, 1, 512 };

    const char* outputNames[] = { "attack", "decay", "sustain", "attention" };

    std::vector<std::vector<float>> outputs;
    if (! session.run2 ("loudness", lo.data(), loShape,
                        "wavetables", wt.data(), wtShape,
                        outputNames, 4, outputs))
    {
        out.error = session.error().empty() ? "ADSR inference failed" : session.error();
        return false;
    }

    if (outputs.size() < 4
        || outputs[0].empty() || outputs[1].empty() || outputs[2].empty())
    {
        out.error = "ADSR head returned no envelope";
        return false;
    }

    out.attackSec = (double) outputs[0][0];
    out.decaySec  = (double) outputs[1][0];
    out.sustain   = (double) outputs[2][0];
    out.attention = outputs[3].empty() ? 1.0 : (double) outputs[3][0];

    //  A head that returns nan would silently poison the preset (json cannot even
    //  represent it, and the engine reads -1 as "unset").
    if (! std::isfinite (out.attackSec) || ! std::isfinite (out.decaySec)
        || ! std::isfinite (out.sustain))
    {
        out.error = "ADSR head returned a non-finite value";
        return false;
    }

    return true;
}

/** Index of the first window that carries signal, or 0 when nothing does. */
int findFirstAudibleWindow (const float* x, int n, const MatchOptions& options)
{
    if (n <= 0 || options.trimWindow <= 1)
        return 0;

    float peak = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        const float a = std::fabs (x[i]);
        if (a > peak)
            peak = a;
    }

    if (! (peak > 0.0f))
        return 0;                       // digital silence: leave it alone

    const float threshold = (float) (options.trimRelative * (double) peak);
    const int win   = options.trimWindow;
    const int step  = std::max (1, win / 2);

    for (int i = 0; i + win <= n; i += step)
    {
        float local = 0.0f;
        for (int k = 0; k < win; ++k)
        {
            const float a = std::fabs (x[i + k]);
            if (a > local)
                local = a;
        }

        if (local > threshold)
            return i;
    }

    return 0;
}

/**
    Fills window[filled .. target) by looping the last stretch of real audio.

    `filled` samples are already in the window and are left untouched; the loop
    only ever writes past them, so the cut point (which lives in the first 1600
    samples) cannot move because of this.  Returns how many samples were added.
*/
int extendTail (std::vector<float>& window, int filled, int target,
                const MatchOptions& options)
{
    if (filled <= 0 || filled >= target)
        return 0;

    const int tailLen = std::min (filled, std::max (2, options.extendTailSamples));

    if (tailLen < 2)
        return 0;

    const int tailStart = filled - tailLen;
    const int fade = std::max (1, std::min (options.extendFadeSamples, tailLen / 4));

    //  The last sample of the material, carried into the first seam - and
    //  refreshed at the end of every loop so each seam ramps from the sample
    //  that actually precedes it.
    float last = window[(size_t) (filled - 1)];

    for (int i = filled; i < target; ++i)
    {
        const int k = (i - filled) % tailLen;
        float v = window[(size_t) (tailStart + k)];

        if (k < fade)
            v = last + (v - last) * ((float) k / (float) fade);

        window[(size_t) i] = v;

        if (k == tailLen - 1)
            last = v;
    }

    return target - filled;
}

} // namespace

bool runMatch (const float* mono16k, int numSamples, MatchResult& out)
{
    return runMatch (mono16k, numSamples, MatchOptions{}, out);
}

bool runMatch (const float* mono16k, int numSamples,
               const MatchOptions& options, MatchResult& out)
{
    out = MatchResult{};

    if (mono16k == nullptr || numSamples <= 0)
    {
        out.error = "no audio";
        return false;
    }

    //  Skip the dead air.  Not part of Syntheon - see MatchOptions' comment for
    //  the measured reason it is needed.  Snapped down to the hop so the
    //  analysis grid is the one upstream would have used; see trimHop.
    int start = 0;
    if (options.trimLeadingSilence)
    {
        start = findFirstAudibleWindow (mono16k, numSamples, options);

        if (options.trimHop > 1)
            start -= start % options.trimHop;
    }

    out.trimmedSamples = start;

    const int available = numSamples - start;
    if (available <= 0)
    {
        out.error = "recording is silent";
        return false;
    }

    //  Fixed four-second window, exactly like preprocess(..., signal_length=sr*4).
    //  Short material is zero-padded - that is upstream's behaviour, and it is
    //  why the extend knob exists; see MatchOptions::extendToWindowLength.
    std::vector<float> window ((size_t) kAnalysisLength, 0.0f);
    const int copy = std::min (available, kAnalysisLength);
    std::copy (mono16k + start, mono16k + start + copy, window.begin());

    out.sampleCount     = copy;
    out.extendedSamples = options.extendToWindowLength
                            ? extendTail (window, copy, kAnalysisLength, options)
                            : 0;

    // ---- 1. pitch ---------------------------------------------------------
    PitchTrack pitch;
    std::string error;

    if (! computePitchTrack (window.data(), kAnalysisLength, pitch, error))
    {
        out.error = error;
        return false;
    }

    out.crepeFrames = (int) pitch.f0.size();

    // ---- 2. onsets + monotonise -------------------------------------------
    OnsetTrack onset;
    if (! computeOnsetTrack (window.data(), kAnalysisLength, pitch.pitch400, onset, error))
    {
        out.error = error;
        return false;
    }

    out.onsets   = onset.onsets;
    out.pitch400 = onset.monotonized;

    // ---- 3. the wavetable -------------------------------------------------
    WavetablePick pick;
    if (! pickWavetable (window.data(), kAnalysisLength, onset.monotonized,
                         options.cutAtAbsoluteMinimum, pick, error))
    {
        //  Two of this stage's three refusals still know what they refused:
        //  "no pitch at all" and "a period that does not fit the file" are
        //  different sentences in front of a person, and an unset field reads
        //  as zero in both cases. `error` stays the stage's own string, which
        //  is the stable identifier the control port reports; these two are
        //  what the page branches on.
        out.tablePitchHz  = pick.pitchHz;
        out.periodSamples = pick.periodSamples;
        out.error = error;
        return false;
    }

    out.tablePitchHz   = pick.pitchHz;
    out.periodSamples  = pick.periodSamples;
    out.startSample    = pick.startSample;
    out.stableRunFound = pick.stableRunFound;

    //  A period was cut, but it holds no dynamic range: every sample in the
    //  window is the same value, so the table is a flat line whatever the
    //  normalisation does. Upstream ships it as a success. Measured: a 2.010 s
    //  pluck16 with 160 samples of lead-in reports "built 1 cycle at 772.4 Hz"
    //  and installs 2048 zeros, and the preset renders silent - the number on
    //  screen says the run worked and the ear says nothing came out.
    if (pick.silent)
    {
        out.tableSilent = true;
        out.error = "the period that was cut holds no signal";
        return false;
    }

    out.wavetable     = pick.table;
    out.tableSilent   = false;

    // ---- 4. loudness ------------------------------------------------------
    LoudnessTrack loudness;
    if (! computeLoudness (window.data(), kAnalysisLength, loudness, error))
    {
        out.error = error;
        return false;
    }

    out.loudnessDb = loudness.db;

    // ---- 5. envelope ------------------------------------------------------
    if (! runAdsrHead (loudness.normalized, pick.table512, out))
        return false;

    out.ok = true;
    return true;
}

} // namespace ossm
