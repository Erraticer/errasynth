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

    // Count source messages for the copy prompt only. Neither the schedule
    // nor the PROJECT projection should receive additional MIDI events.
    int modWheelCount = 0, pitchBendCount = 0, otherControlCount = 0, otherChannelCount = 0;

    enum class WheelCopy { available, absent, channels, grid, boundary, density };

    WheelCopy projectWheel (PatternWheel& into) const noexcept
    {
        into.count = 0;
        if (! modWheelCount) return WheelCopy::absent;
        if (modWheelCount > PatternWheel::capacity) return WheelCopy::density;
        int channel = -1;
        PatternWheel tmp;
        for (const auto& e : events)
        {
            const bool cc = (e.status >> 4) == 11 && e.key == 1;
            if (! cc && ! ((e.status >> 4) == 9 && e.value)) continue;
            if (channel < 0) channel = e.status & 15;
            if (channel != (e.status & 15)) return WheelCopy::channels;
            if (! cc) continue;
            const auto t = std::int64_t (e.tick) * PatternWheel::ppq;
            if (division <= 0 || t % division || t / division > pattern.length * NotePattern::wheelScale)
                return WheelCopy::grid;
            if (! tmp.add (int (t / division), e.value)) return WheelCopy::density;
        }
        if (! tmp.closes (pattern.length * NotePattern::wheelScale)) return WheelCopy::boundary;
        if (tmp.count != modWheelCount || ! tmp.fits (pattern.length * NotePattern::wheelScale))
            return WheelCopy::density;
        into = tmp;
        return WheelCopy::available;
    }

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
