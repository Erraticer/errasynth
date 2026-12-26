#pragma once
#include <array>
#include <juce_graphics/juce_graphics.h>

namespace errasynth::moduleviz
{
struct DynamicsFrame
{
    // All arrays run from HIGH to MID to LOW. Gain changes are positive magnitudes in dB.
    std::array<float, 3> upDb {}, downDb {};
    std::array<float, 3> bandInDb { -96.f, -96.f, -96.f };
    bool hasBands = false;
    bool bypass = false;
    float mix = 1.f;
};
struct CombFrame
{
    // Uniformly spaced on a logarithmic 35 Hz..18 kHz axis, magnitude dBFS.
    static constexpr int count = 320;
    std::array<float, count> inputDb {}, outputDb {};
    bool hasSignal = false;
    float spacingHz = 196.f, sweepPos = .5f, sweep = .58f, feedback = .42f, mix = .78f;
    double sampleRateHz = 48000.0;
};
} // namespace errasynth::moduleviz
