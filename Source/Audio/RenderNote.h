#pragma once
#include "sound_engine.h"
#include <juce_audio_basics/juce_audio_basics.h>

namespace erra_analysis
{
// Caller owns the engine for the duration of this render.
template <typename Engine>
bool renderNote (Engine* vital, double rate, int wanted, int numChannels,
                 int note, float velocity, double& lastSecondsTime,
                 juce::AudioBuffer<float>& out, juce::MidiBuffer* phrase = nullptr)
{
    out.setSize (numChannels, wanted);
    out.clear();

    // Reach a state the next measurement can be compared against.
    //
    // Everything here was measured as a problem before it was written. Ten
    // readings of the same patch gave levels 5.2 dB apart, crests 2.8 apart
    // and attacks from 3 to 24 ms - wider than most of the changes a
    // measurement exists to see, which made the before/after comparison the
    // agent relies on worthless.
    //
    // allNotesOff() is not enough: it puts the voices into release, so the
    // previous render is still sounding when the new note-on arrives. All
    // eight of them, that is - and a C2 read right before a C4 put the C4's
    // centroid at 69 Hz instead of 264, which is a reading of the note before
    // it rather than of the patch.
    //
    // allSoundsOff() marks every voice dead and clears the effect chain, and
    // after it the engine is run on silence until it really is quiet. The
    // blocks are kMaxBufferSize, not more: the engine's internal buffers are
    // sized for it, and handing it 256 samples per call is not a longer block
    // but an overrun. Capped at three seconds so a long reverb tail cannot
    // stall the call.
    //
    // Nothing here touches a parameter, so the patch after a measurement is
    // the patch before it.
    vital->getEngine()->allSoundsOff();
    {
        const int block = juce::jmin (256, (int) vital::kMaxBufferSize);
        juce::AudioBuffer<float> quiet (numChannels, block);
        const int maxBlocks = (int) ((rate * 3.0) / block);

        for (int i = 0; i < maxBlocks; ++i)
        {
            quiet.clear();
            vital->processAudio (&quiet, numChannels, block, 0);
            if (quiet.getMagnitude (0, block) < 1.0e-4f)     // -80 dBFS
                break;
        }
    }

    juce::MidiBuffer midi;
    if (! phrase) midi.addEvent (juce::MidiMessage::noteOn (1, juce::jlimit (0, 127, note),
                                              juce::jlimit (0.0f, 1.0f, velocity)), 0);

    // Start the clock at zero: a free-running LFO would otherwise sit at a
    // different phase on every call, and the fingerprint has to repeat.
    lastSecondsTime = 0.0;
    vital->getEngine()->correctToTime (0.0);
    vital->processModulationChanges();

    const double sampleTime = 1.0 / juce::jmax (1.0, rate);
    auto* renderThread = juce::Thread::getCurrentThread();
    for (int offset = 0; offset < wanted; )
    {
        if (renderThread && renderThread->threadShouldExit())
        {
            vital->getEngine()->allSoundsOff();
            return false;
        }
        const int numSamples = juce::jmin (wanted - offset, (int) vital::kMaxBufferSize);
        vital->getEngine()->correctToTime (lastSecondsTime);
        vital->processMidi (phrase ? *phrase : midi, offset, offset + numSamples);
        vital->processAudio (&out, numChannels, numSamples, offset);
        lastSecondsTime += numSamples * sampleTime;
        offset += numSamples;
    }

    // The rendered note never got a note-off (it would eat the very tail the
    // measurement wants), so silence it here or it keeps sounding in the host.
    vital->getEngine()->allNotesOff (wanted);
    return true;
}
}
