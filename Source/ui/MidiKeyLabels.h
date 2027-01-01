#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

// One octave convention for every keyboard and note label in the editor.
// Stored notes, MIDI files and external API fields keep their original numbers.
namespace osui::midiKey
{
    inline constexpr int middleCOctave = 3;

    inline juce::String label (int note)
    {
        if (! juce::isPositiveAndBelow (note, 128))
            return "?";

        return juce::MidiMessage::getMidiNoteName (note, true, true, middleCOctave);
    }

    inline juce::String withNumber (int note)
    {
        if (! juce::isPositiveAndBelow (note, 128))
            return "?";

        return label (note) + " (MIDI " + juce::String (note) + ")";
    }
}
