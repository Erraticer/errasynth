// CI only. Open one explicit VST3 in a private process, with no scanner, UI or audio device.
#include <juce_audio_processors/juce_audio_processors.h>
#include <cmath>
#include <cstdio>
#include <memory>

namespace
{
constexpr int frames = 256;
constexpr double rate = 48000.0;

bool setControl (juce::AudioProcessor& processor, const char* name, float value)
{
    for (auto* parameter : processor.getParameters())
        if (parameter->getName (128).trim() == name)
        {
            parameter->setValueNotifyingHost (value);
            return true;
        }
    return false;
}

// The instrument must sound in response to MIDI. FX must produce a tail after
// the stereo input stops, and that tail must disappear with the reverb off.
double measure (juce::AudioProcessor& processor, bool effect, bool active)
{
    if (effect && (! setControl (processor, "Reverb Mix", 1.0f)
                   || ! setControl (processor, "Reverb Switch", active ? 1.0f : 0.0f)))
        return -1.0;

    juce::AudioBuffer<float> audio (2, frames);
    juce::MidiBuffer midi;
    double sum = 0;
    int count = 0;
    for (int block = 0; block < 200; ++block)
    {
        audio.clear();
        midi.clear();
        if (! effect && active && block == 12)
            midi.addEvent (juce::MidiMessage::noteOn (1, 60, 0.8f), 0);
        if (! effect && active && block == 160)
            midi.addEvent (juce::MidiMessage::noteOff (1, 60), 0);
        if (effect && block >= 12 && block < 68)
            for (int i = 0; i < frames; ++i)
            {
                const double t = juce::MathConstants<double>::twoPi * (frames * block + i) / rate;
                audio.setSample (0, i, (float) (0.25 * std::sin (440.0 * t)));
                audio.setSample (1, i, (float) (0.15 * std::sin (660.0 * t)));
            }

        processor.processBlock (audio, midi);
        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < frames; ++i)
            {
                const double sample = audio.getSample (channel, i);
                if (! std::isfinite (sample)) return -1.0;
                if (effect ? block >= 115 : (block >= 18 && block < 82))
                {
                    sum += sample * sample;
                    ++count;
                }
            }
    }
    return std::sqrt (sum / count);
}
}

int main (int argc, char** argv)
{
    if (argc != 3 && argc != 4) return 2;
    const bool effect = juce::String (argv[1]) == "ErraSynthFX";
    if (! effect && juce::String (argv[1]) != "ErraSynth") return 2;
    juce::ScopedJuceInitialiser_GUI init;
    const juce::File file (juce::String::fromUTF8 (argv[2]));
    if (! file.isDirectory()) return 3;
    juce::VST3PluginFormat format;
    juce::OwnedArray<juce::PluginDescription> descriptions;
    format.findAllTypesForFile (descriptions, file.getFullPathName());
    if (descriptions.size() != 1 || descriptions[0]->name != (effect ? "ErraSynth FX" : "ErraSynth"))
        return 4;
    juce::String error;
    auto instance = format.createInstanceFromDescription (*descriptions[0], rate, frames, error);
    if (! instance) return 5;
    instance->setPlayConfigDetails (effect ? 2 : 0, 2, rate, frames);
    if (instance->getTotalNumInputChannels() != (effect ? 2 : 0)
        || instance->getTotalNumOutputChannels() != 2) return 6;
    instance->setNonRealtime (true);
    instance->prepareToPlay (rate, frames);
    if (argc == 4)
    {
        if (effect) return 8;
        const juce::File stop (juce::String::fromUTF8 (argv[3]));
        const double end = juce::Time::getMillisecondCounterHiRes() + 180000.0;
        juce::AudioBuffer<float> audio (2, frames);
        juce::MidiBuffer midi;
        while (! stop.existsAsFile())
        {
            if (juce::Time::getMillisecondCounterHiRes() > end) return 9;
            juce::MessageManager::getInstance()->runDispatchLoopUntil (10);
            audio.clear();
            midi.clear();
            instance->processBlock (audio, midi);
        }
        instance->releaseResources();
        return 0;
    }
    const double baseline = measure (*instance, effect, false);
    const double output = measure (*instance, effect, true);
    instance->releaseResources();
    if (! (baseline >= 0 && output > 1.0e-5 && output > 10.0 * baseline)) return 7;
    std::printf ("PASS VST3 %s baseline=%.9g output=%.9g\n", effect ? "reverb" : "note", baseline, output);
    return 0;
}
