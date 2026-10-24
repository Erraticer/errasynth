//  extract_loudness - the third stage, and the only input the ADSR head sees.
//
//  From ddsp_pytorch via core.py:106, and every detail below is load-bearing
//  because the numbers have to match the reference.json values to ~1e-7:
//
//    torch.stft(n_fft=2048, hop=160, center=True, pad_mode='reflect')
//      - window is NOT specified, and torch.stft's default is a vector of ones,
//        i.e. a rectangular window.  Putting a Hann window here (the reflex when
//        you see "STFT") changes every loudness value.
//    amplitude = |X|[:, :, :-1]      one frame dropped at the end
//    power_db  = 20 * log10(clamp(amplitude, min=1e-20))
//    A-weighting added in dB, then averaged as power: 10*log10(mean(10^(x/10)))
//
//  The normalisation constants are Syntheon's training statistics and are part of
//  the model's contract, not a tunable.
#pragma once

#include <string>
#include <vector>

namespace ossm
{

struct LoudnessTrack
{
    /** 400 values in dB, one per hop. */
    std::vector<float> db;

    /** (db - mean) / std, ready for the graph. */
    std::vector<float> normalized;
};

/** Syntheon's training statistics - see preprocessor.py:168. */
constexpr double kLoudnessMean = -39.74668743704927;
constexpr double kLoudnessStd  = 54.19612404969509;

/**
    Computes the A-weighted loudness curve of mono 16 kHz audio.

    `numSamples` should be a multiple of the 160-sample hop; the caller pads to
    exactly four seconds, matching preprocess(signal_length=sr*4).
*/
bool computeLoudness (const float* samples, int numSamples,
                      LoudnessTrack& out, std::string& error);

} // namespace ossm
