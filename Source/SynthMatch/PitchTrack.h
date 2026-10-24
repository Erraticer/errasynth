//  CREPE pitch tracking, the first stage of the Syntheon pipeline.
//
//  The whole point of this stage is the *shape* of the curve, not its precision:
//  infer_wavetables() looks for the first run of eleven frames that agree within
//  0.01 Hz, so a single frame that drifts breaks the run and moves the wavetable
//  to a completely different part of the recording.  Every detail below therefore
//  exists to reproduce torchcrepeV2 exactly:
//
//    - centre-pad 512 zeros, frames of 1024, hop 160, no window
//    - per frame: subtract mean, divide by population std.  A silent frame gives
//      0/0, which numpy turns into nan; nan runs through the model and the
//      reference curve comes out as 0 Hz on exactly those frames.  Reproducing
//      that matters because "0 Hz" is how silence is spelled, and the run test
//      then correctly refuses to pick a period out of it.
//    - Viterbi over 360 bins with a triangular transition of half-width 12
//    - weighted mean of cents over the +/-4 bins around the path
//    - resample the timeline to the 400 frames the model wants
#pragma once

#include <string>
#include <vector>

namespace ossm
{

struct PitchTrack
{
    /** One entry per CREPE frame (~100/s). 0.0 marks an unvoiced/silent frame. */
    std::vector<float> f0;

    /** The same curve resampled onto Syntheon's fixed 400-frame grid. */
    std::vector<float> pitch400;

    /** Samples of 16 kHz audio the track was computed from. */
    int sampleCount = 0;
};

/**
    Computes the pitch track of mono 16 kHz audio.

    Returns false only when the model could not run; `error` then explains why.
    A track full of zeros is a legitimate result (silence) and still returns true.
*/
bool computePitchTrack (const float* samples, int numSamples,
                        PitchTrack& out, std::string& error);

} // namespace ossm
