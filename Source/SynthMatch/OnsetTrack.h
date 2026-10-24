//  Onset detection and pitch monotonisation - the second stage.
//
//  This stage exists because infer_wavetables() never sees the raw CREPE curve.
//  monotonize_pitch() replaces every frame between two onsets with a single
//  aggregated value, and only that piecewise-constant curve ever contains eleven
//  frames that agree within 0.01 Hz.  Feed the raw curve to the run test and it
//  walks past every note into the silence at the end of the file.
//
//  Reproduced from librosa 1.0.0, in preprocess()'s order:
//    melspectrogram(sr=16000, n_fft=2048, hop=512, fmax=8000, n_mels=128, power=2)
//    power_to_db(ref=1.0, amin=1e-10, top_db=80)
//    onset envelope = mean over mel of max(0, S[t+1]-S[t]), 3 zeros prepended
//    peak_pick(pre_max=0, post_max=1, pre_avg=3, post_avg=4, delta=0.07, wait=0)
//    sanitize_onsets: drop anything <= 0.05 s after the previous kept onset
//    prepend frame 0
//
//  The aggregate is `mean`, not `median`.  preprocess() computes a median
//  envelope and then passes it to sanitize_onsets, which ignores the argument;
//  the frames that actually get picked come from onset_detect(), which uses the
//  default mean.  Using the median produces a plausible but different onset set
//  (spark: 19 frames instead of 22).
#pragma once

#include <string>
#include <vector>

namespace ossm
{

struct OnsetTrack
{
    /** STFT column indices, always starting with 0. */
    std::vector<int> onsets;

    /** The pitch curve with each inter-onset run flattened, 400 frames. */
    std::vector<float> monotonized;

    /** Onset envelope, kept for diagnostics only. */
    std::vector<float> envelope;
};

/**
    Detects onsets and flattens `pitch400` between them.

    `pitch400` must hold exactly 400 frames - the grid the model reads.
*/
bool computeOnsetTrack (const float* samples, int numSamples,
                        const std::vector<float>& pitch400,
                        OnsetTrack& out, std::string& error);

} // namespace ossm
