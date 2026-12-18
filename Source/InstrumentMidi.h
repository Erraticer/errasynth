#pragma once
#include "NotePattern.h"
#include <juce_audio_basics/juce_audio_basics.h>

namespace errasynth
{
// JUCE keeps MidiBuffer sorted. Walk the final event list once, after keyboard
// and sequencer insertion. No mutation of the buffer until this cursor expires.
class MidiChunkCursor
{
public:
    explicit MidiChunkCursor (const juce::MidiBuffer& source)
        : next (source.begin()), end (source.end()) {}

    template <class Send>
    void dispatch (int offset, int count, Send&& send)
    {
        while (next != end)
        {
            const auto event = *next;
            if (event.samplePosition >= offset + count) break;
            ++next;
            if (event.samplePosition >= offset)
                send (event, event.samplePosition - offset);
        }
    }

private:
    juce::MidiBufferIterator next, end;
};

class InstrumentMidi
{
public:
    // Up to two short events per pattern note, plus keyboard/host headroom.
    // Oversized SysEx or very long host blocks may grow the buffer.
    void prepare() { events.ensureSize (64 * 1024 + 2 * 9 * NotePattern::kMaxNotes); }

    const void* storage() const noexcept { return events.data.getRawDataPointer(); }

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
