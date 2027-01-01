// Issue #2. The registry is shared inside one module. Never unload an earlier
// instance until all five have played. Test the VST3 surface, not engine internals.
#pragma once
#include <array>

namespace five
{
constexpr int frames = 1024;
constexpr double hz = 44100.0;
struct Setting { const char* name; float normalised; };
constexpr Setting settings[] {
    { "Oversampling", 1.f / 3.f }, // raw 1 (2x), raw range 0..3
    { "Filter 1 Switch", 1.f },
    { "Filter 1 Cutoff", (70.f - 8.f) / 128.f },
    { "Filter 1 Resonance", 0.1f },
    { "Oscillator 1 Phase Randomization", 0.f }
};

bool configure (juce::AudioPluginInstance& p, bool write)
{
    for (auto setting : settings)
    {
        juce::AudioProcessorParameter* target = nullptr;
        for (auto* param : p.getParameters())
            if (param->getName (128).trim() == setting.name)
            {
                if (target) return false;
                target = param;
            }
        if (target && write) target->setValueNotifyingHost (setting.normalised);
        if (!target || !std::isfinite (target->getValue())
                    || std::abs (target->getValue() - setting.normalised) > 0.0001f)
        {
            std::fprintf (stderr, "FIVE_PARAMETER %s %.9g\n", setting.name,
                          target ? target->getValue() : -1.f);
            return false;
        }
    }
    return true;
}

int test (juce::VST3PluginFormat& format, const juce::PluginDescription& desc)
{
    std::array<std::unique_ptr<juce::AudioPluginInstance>, 5> instruments;
    juce::MemoryBlock state;
    for (auto& p : instruments)
    {
        juce::String error;
        p = format.createInstanceFromDescription (desc, hz, frames, error);
        if (!p) return 50;
        p->setNonRealtime (true);
        p->setPlayConfigDetails (0, 2, hz, frames);
        p->prepareToPlay (hz, frames);
        if (state.getSize() == 0)
        {
            if (!configure (*p, true)) return 51;
            // Flush VST3 parameter queues before serialising the shared state.
            juce::AudioBuffer<float> dry (2, frames);
            dry.clear();
            juce::MidiBuffer empty;
            p->processBlock (dry, empty);
            p->getStateInformation (state);
            if (state.getSize() < 256 || state.getSize() > 128 * 1024 * 1024) return 52;
        }
        p->setStateInformation (state.getData(), static_cast<int> (state.getSize()));
    }

    int index = 0;
    bool continuous = true;
    for (auto& p : instruments)
    {
        ++index;
        juce::AudioBuffer<float> audio (2, frames);
        juce::MidiBuffer midi;
        midi.addEvent (juce::MidiMessage::noteOn (1, 57, (juce::uint8) 51), 0);
        double edge = 0, inside = 0, previous = 0;
        for (int n = 0; n < 64; ++n)
        {
            audio.clear();
            p->processBlock (audio, midi);
            midi.clear();
            for (int i = 0; i < frames; ++i)
            {
                const double sample = audio.getSample (0, i);
                if (!std::isfinite (sample) || !std::isfinite (audio.getSample (1, i))) return 53;
                if (n >= 20)
                    (i % 128 == 0 ? edge : inside) += std::abs (sample - previous);
                previous = sample;
            }
        }
        if (!configure (*p, false)) return 54;
        if (!(inside > 0.01)) return 55;
        const double ratio = 127 * edge / inside;
        std::printf ("FIVE_AUDIO %d %.17g %.17g\n", index, ratio, inside);
        continuous = continuous && ratio < 2.0;
    }
    for (auto& p : instruments) p->releaseResources();
    return continuous ? 0 : 56;
}
}
