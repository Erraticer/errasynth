//  infer_wavetables - the only stage that produces a wavetable, and not a
//  network: forty lines of numpy that pick one period out of the recording and
//  resample it (model.py:57).  Upstream labels it "VERY BUGGY CODE" and it is.
//
//  What is reproduced on purpose:
//    - the first run of pitch that stays within 1e-2 Hz for more than ten steps
//      wins, and the offset is taken back to the START of that run.  For any
//      material whose first onset is at 0.096 s that run is 9 frames long, so the
//      search always skips to the SECOND segment.
//    - the wavelet is searched for as a local minimum over 1600 samples (two
//      periods at the 100 Hz grid), then resampled 512 -> min-max -> 2048.
//
//  The cut point has two forms and `absoluteCut` picks one:
//    - false (default) is upstream's, bug included.  It computes
//      `min_idx = argmin(y[offset:offset+1600])` and then slices
//      `y[min_idx : min_idx+period]`, using a window-relative index as an
//      absolute one, so the period always comes from the first 1600 samples of
//      the file whatever the stable run found.  This is what the native engine
//      did, so it is what the alignment gate has to compare against.
//    - true adds the offset back, so the period comes from the minimum the search
//      actually found.  Same measurement, other answer: lead0160 goes from rms
//      0.0000 to 0.5403 (the source's own one-period rms is 0.5446, so within
//      0.8 %), while the three reference materials stay where they were because
//      their first 1600 samples already hold the note.  A person needs this one
//      as soon as the lead-in is trimmed - with upstream's form the cut is
//      dragged back into the silence that was just cut away, and the table
//      comes out as 2048 zeros.  See MatchOptions::cutAtAbsoluteMinimum.
//
//  What is refused rather than reproduced:
//    - a pitch of 0 (a wholly silent or unpitched recording) makes `1/pitch`
//      infinite; upstream then takes int(inf) as the period and feeds a
//      meaningless slice to torch.  Here it is a reported failure.
//    - a period whose samples all carry the same value: the normalisation is
//      skipped, the table is flat, and upstream ships it as a success.
//      `WavetablePick::silent` marks it and `runMatch` refuses it.
#pragma once

#include <string>
#include <vector>

namespace ossm
{

struct WavetablePick
{
    /** 2048 samples in [-1, 1] - what a .vital wavetable holds. */
    std::vector<float> table;

    /** The 512-point normalised stage before the 2048 resample.  The ONNX graph
        declares its `wavetables` input as [1,1,512], so this is what it gets. */
    std::vector<float> table512;

    /** Pitch the period was cut at, in Hz. */
    double pitchHz = 0.0;

    /** Period length in samples at 16 kHz. */
    int periodSamples = 0;

    /** Sample index the period was cut at (already includes the run offset). */
    int startSample = 0;

    /** False when no 11-frame stable run existed and frame 0 was used instead. */
    bool stableRunFound = false;

    /** True when the cut window held no signal, so the table is all zeros. */
    bool silent = false;
};

/**
    Cuts one period out of `samples` (mono 16 kHz) using `pitch400`.

    `absoluteCut` picks which index the slice starts at: false reproduces
    upstream's window-relative `start`, true adds the search offset back so the
    period comes from the minimum the search actually found. See
    MatchOptions::cutAtAbsoluteMinimum for the measurements behind the default.

    Returns false with `error` set when no period can be cut at all - which now
    includes the silent-recording case that upstream turns into INT_MIN.
*/
bool pickWavetable (const float* samples, int numSamples,
                    const std::vector<float>& pitch400,
                    bool absoluteCut,
                    WavetablePick& out, std::string& error);

} // namespace ossm
