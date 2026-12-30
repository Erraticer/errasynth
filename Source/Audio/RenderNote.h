#pragma once
#include "sound_engine.h"
#include <juce_audio_basics/juce_audio_basics.h>
#include <functional>

namespace erra_analysis
{
// Caller owns the engine for the duration of this render.
template <typename Engine>
bool renderNote (Engine* vital, double rate, int wanted, int numChannels,
                 int note, float velocity, double& lastSecondsTime,
                 juce::AudioBuffer<float>& out, juce::MidiBuffer* phrase = nullptr,
                 const std::function<int (int, int)>& advanceRoll = {})
{
    out.setSize (numChannels, wanted);
    out.clear();
    auto* engine = vital->getEngine();
    constexpr int block = vital::kMaxBufferSize;
    juce::AudioBuffer<float> quiet (numChannels, block);
    // A hard stop removes the entire SIMD group before it processes the
    // kill trigger. Its sibling can then bring the old lane's fade into
    // another render. Run the existing kill ramp off-tape, with the group
    // still scheduled. This is bounded independently of patch release.
    auto stop = [&]
    {
        if (engine->getNumActiveVoices() > 0)
        {
            engine->beginOfflineKill();
            const int limit = juce::roundToInt (rate * vital::kVoiceKillTime) + 2 * block;
            for (int i = 0; i < limit && engine->getNumActiveVoices() > 0; i += block)
            {
                quiet.clear();
                vital->processAudio (&quiet, numChannels, block, 0);
            }
        }
        engine->allSoundsOff();
    };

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
    stop();
    {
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
    if (! phrase && ! advanceRoll) midi.addEvent (juce::MidiMessage::noteOn (1, juce::jlimit (0, 127, note),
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
            stop();
            return false;
        }
        int numSamples = juce::jmin (wanted - offset, (int) vital::kMaxBufferSize);
        if (advanceRoll)
        {
            const int end = advanceRoll (offset, offset + numSamples);
            if (end <= offset || end > offset + numSamples) { stop(); return false; }
            numSamples = end - offset;
        }
        vital->getEngine()->correctToTime (lastSecondsTime);
        if (! advanceRoll) vital->processMidi (phrase ? *phrase : midi, offset, offset + numSamples);
        vital->processAudio (&out, numChannels, numSamples, offset);
        lastSecondsTime += numSamples * sampleTime;
        offset += numSamples;
    }

    // The requested span is complete. No future note-off or tail in the host.
    stop();
    return true;
}
}
