// Temporary in-memory instance for external client smoke tests. No audio device,
// editor, saved standalone state or DAW project. Stop automatically after 90s.
#include "PluginProcessor.h"
#include <cstdio>

int main()
{
    juce::ScopedJuceInitialiser_GUI gui;
    auto p = std::make_unique<ErraSynthAudioProcessor>();
    p->setRateAndBufferSizeDetails (48000, 256);
    p->prepareToPlay (48000, 256);
    if (! p->getControlPort()) return 1;
    std::printf ("PORT %d\n", p->getControlPort());
    std::fflush (stdout);
    // Drive the processor locally so listen can distinguish idle and MIDI.
    juce::AudioBuffer<float> audio (2, 256);
    juce::MidiBuffer midi;
    const auto start = juce::Time::getMillisecondCounterHiRes();
    int blocks = 0;
    while (juce::Time::getMillisecondCounterHiRes() - start < 90000)
    {
        if (! juce::MessageManager::getInstance()->runDispatchLoopUntil (4)) break;
        const double elapsed = juce::Time::getMillisecondCounterHiRes() - start;
        while (blocks * 256.0 < elapsed * 48.0)
        {
            ++blocks;
            audio.clear();
            midi.clear();
            if (! p->isSuspended()) p->processBlock (audio, midi);
        }
    }
    p->releaseResources();
}
