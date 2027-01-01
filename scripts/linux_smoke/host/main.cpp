// Independent JUCE VST3 host. All state stays in memory on the message thread.
#include <juce_audio_processors/juce_audio_processors.h>
#include <cmath>
#include <cstdio>
#include <memory>
#include <cstring>
#include "five.h"

namespace
{
constexpr int block = 512;
constexpr double rate = 48000;
constexpr float marker = 0.625f;
using Plugin = juce::AudioPluginInstance;

juce::AudioProcessorParameter* macro (Plugin& p)
{
    for (auto* param : p.getParameters())
        if (param->getName (128).trim() == "Macro 1")
            return param;
    return nullptr;
}

// Measure a silent control, then a real note-on followed by note-off.
int play (Plugin& p, float& peak)
{
    juce::AudioBuffer<float> audio (2, block);
    float baseline = 0.0f;
    for (int i = 0; i < 80; ++i)
    {
        audio.clear();
        juce::MidiBuffer events;
        if (i == 12) events.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
        if (i == 60) events.addEvent (juce::MidiMessage::noteOff (1, 60), 0);
        p.processBlock (audio, events);
        for (int ch = 0; ch < 2; ++ch)
            for (int s = 0; s < block; ++s)
            {
                const float value = std::abs (audio.getSample (ch, s));
                if (! std::isfinite (value)) return 1;
                if (i >= 4 && i < 12) baseline = juce::jmax (baseline, value);
                if (i >= 12 && i < 60) peak = juce::jmax (peak, value);
            }
    }
    return peak > 1.0e-5f && peak > 4.0f * baseline ? 0 : 2;
}
}

int main (int argc, char** argv)
{
    const bool serve = argc == 3 && std::strcmp (argv[2], "--bridge-pair") == 0;
    const bool multi = argc == 3 && std::strcmp (argv[2], "--five") == 0;
    if (argc != 2 && !multi && !serve) return 30;
    juce::ScopedJuceInitialiser_GUI gui;
    juce::VST3PluginFormat format;
    juce::OwnedArray<juce::PluginDescription> found;
    format.findAllTypesForFile (found, juce::String::fromUTF8 (argv[1]));
    if (found.size() != 1 || found[0]->name != "ErraSynth" || ! found[0]->isInstrument)
        return 31;
    if (serve)
    {
        // Exercise two real processors in one process, including message-thread writes.
        const auto stop = juce::File::getCurrentWorkingDirectory().getChildFile ("finish-host");
        if (stop.exists()) return 61;
        std::array<std::unique_ptr<Plugin>, 2> pair;
        for (auto& p : pair)
        {
            juce::String error;
            p = format.createInstanceFromDescription (*found[0], rate, block, error);
            if (!p) return 62;
            p->setPlayConfigDetails (0, 2, rate, block);
            p->prepareToPlay (rate, block);
        }
        juce::AudioBuffer<float> audio (2, block);
        const auto start = juce::Time::getMillisecondCounterHiRes();
        while (!stop.existsAsFile())
        {
            for (auto& p : pair)
            {
                audio.clear();
                juce::MidiBuffer midi;
                p->processBlock (audio, midi);
            }
            if (!juce::MessageManager::getInstance()->runDispatchLoopUntil (10)
                || juce::Time::getMillisecondCounterHiRes() - start > 150000.0)
                return 63;
        }
        for (auto& p : pair) p->releaseResources();
        return 0;
    }
    if (multi) return five::test (format, *found[0]);
    juce::MemoryBlock state;
    float peaks[2] {};
    for (int pass = 0; pass < 2; ++pass)
    {
        juce::String error;
        std::unique_ptr<Plugin> instance (format.createInstanceFromDescription (*found[0], rate, block, error));
        if (! instance) return 32 + pass;
        instance->setPlayConfigDetails (0, 2, rate, block);
        instance->prepareToPlay (rate, block);
        auto* param = macro (*instance);
        if (param == nullptr) return 34;
        if (! std::isfinite (param->getValue()) || std::abs (param->getValue() - marker) < 0.1f)
            return 35;
        if (pass == 0)
            param->setValueNotifyingHost (marker);
        else
            instance->setStateInformation (state.getData(), static_cast<int> (state.getSize()));
        const int failure = play (*instance, peaks[pass]);
        if (failure != 0) return 40 + pass * 2 + failure;
        if (! std::isfinite (param->getValue()) || std::abs (param->getValue() - marker) > 0.001f)
            return 36 + pass;
        if (pass == 0)
        {
            instance->getStateInformation (state);
            if (state.getSize() < 256 || state.getSize() > 128 * 1024 * 1024) return 38;
        }
        instance->releaseResources();
    }
    std::printf ("HOST_PASS %.9g %.9g %zu\n", peaks[0], peaks[1], state.getSize());
    return 0;
}
