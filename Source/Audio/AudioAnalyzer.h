#pragma once
#include <juce_audio_basics/juce_audio_basics.h>

namespace erra_analysis
{
    // Offline only. Allocates scratch space and serialises the result to JSON.
    juce::String analysisToJson (const juce::AudioBuffer<float>&, double sampleRate,
                                 double seconds, int note, float velocity);
}
