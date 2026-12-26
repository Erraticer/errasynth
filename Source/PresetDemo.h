#pragma once
#include "NotePattern.h"
#include <juce_audio_basics/juce_audio_basics.h>

namespace errasynth
{
struct PresetDemo
{
    NotePattern pattern;         // read-only projection, never a scheduling source
    juce::MemoryBlock smf;
    double bpm = 120.0, seconds = 0.0;
    struct Event
    {
        int tick, status, key, value;
        double time = 0;
        int micros = 500000;
    };
    std::vector<Event> events;
    int division = 0;

    double ppq (double time) const
    {
        auto it = std::upper_bound (events.begin(), events.end(), time,
            [] (double s, const Event& e) { return s < e.time; });
        if (it == events.begin()) return time * 2.;
        const auto& e = *--it;
        return double (e.tick) / division + (time - e.time) * 1000000.0 / e.micros;
    }
};
}
