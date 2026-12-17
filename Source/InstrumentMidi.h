#pragma once
#include "NotePattern.h"
#include <juce_audio_basics/juce_audio_basics.h>

namespace errasynth
{
class InstrumentMidi
{
public:
    // Up to two short events per pattern note, plus keyboard/host headroom.
    // Oversized SysEx or very long host blocks may grow the buffer.
    void prepare() { events.ensureSize (64 * 1024 + 2 * 9 * NotePattern::kMaxNotes); }

    juce::MidiBuffer& beginBlock (const juce::MidiBuffer& input)
    {
        events.clear();
        if (! input.isEmpty())
            events.data.addArray (input.data.getRawDataPointer(), input.data.size());
        return events;
    }

private:
    juce::MidiBuffer events;
};
}
