//  infer_wavetables - the only stage that produces a wavetable, and not a
//  network: forty lines of numpy that pick one period out of the recording and
//  resample it (model.py:57).  Upstream labels it "VERY BUGGY CODE" and it is.
//
//  Two behaviours are reproduced on purpose and one is deliberately fixed.
//
//  Reproduced:
//    - the first run of pitch that stays within 1e-2 Hz for more than ten steps
//      wins, and the offset is taken back to the START of that run.  For any
//      material whose first onset is at 0.096 s that run is 9 frames long, so the
//      search always skips to the SECOND segment.
//    - the wavelet is searched for as a local minimum over 1600 samples (two
//      periods at the 100 Hz grid), then resampled 512 -> min-max -> 2048.
//
//  Fixed:
//    - upstream computes `min_idx = argmin(y[offset:offset+1600])` and then slices
//      `y[min_idx : min_idx+period]`, i.e. it uses a window-relative index as an
//      absolute one.  The wavetable therefore always comes from the first 1600
//      samples of the file, whatever the stable run found.  On a recording with
//      10 ms of leading silence every sample of that window is zero, so the
//      preset renders silent while still reporting success.  This port adds the
//      offset back.  Measured against the reference tables: lead0160 goes from
//      rms 0.0000 to 0.5403 (original 0.5446), i.e. within 0.8 %, and the three
//      reference materials are unchanged because their first 1600 samples are
//      already the right region.
//    - a pitch of 0 (a wholly silent or unpitched recording) makes `1/pitch`
//      infinite; upstream then takes int(inf) as the period and feeds a
//      meaningless slice to torch.  Here it is a reported failure instead.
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

    Returns false with `error` set when no period can be cut at all - which now
    includes the silent-recording case that upstream turns into INT_MIN.
*/
bool pickWavetable (const float* samples, int numSamples,
                    const std::vector<float>& pitch400,
                    WavetablePick& out, std::string& error);

} // namespace ossm
