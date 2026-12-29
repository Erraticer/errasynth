#pragma once

// VST3 only. These values come from the new IMidiMapping slots, never from
// the host event list or a physical MIDI input. Keep them out of MIDI Learn.
namespace juce { class AudioProcessor; }

namespace erra
{
struct ZoneBlock
{
    static constexpr int controllers[] { 101, 100, 6, 99, 98 };
    static constexpr int capacity = 64;
    struct Point { int sample, channel, cc, value; };
    Point points[capacity];
    int count = 0;
    bool overflow = false;

    void begin() noexcept { count = 0; overflow = false; }

    // JUCE visits one parameter queue at a time. Sort just the rare setup
    // messages, with a fixed upper bound even for malformed automation.
    void add (int sample, int channel, int cc, int value) noexcept
    {
        if (count == capacity || sample < 0) { overflow = true; return; }
        int pos = count++;
        while (pos && points[pos - 1].sample > sample)
        {
            points[pos] = points[pos - 1];
            --pos;
        }
        points[pos] = { sample, channel, cc, value };
    }
};

// Bound only while JUCE holds this processor's callback lock.
ZoneBlock*& zoneBlockFor (juce::AudioProcessor&) noexcept;

// The VST3 wrapper suppresses notifications for equal values. Remember
// those input points for preset undo without generating an output point.
void repeatedHostPoint (juce::AudioProcessor&, int parameterIndex) noexcept;

struct ZoneInput
{
    ZoneBlock* block = nullptr;
    struct Select { int msb = -1, lsb = -1; } selected[2];
    int next = 0;
    void clear() noexcept { selected[0] = selected[1] = {}; }

    void begin (bool enabled) noexcept
    {
        next = 0;
        if (! enabled || (block && block->overflow))
        {
            clear();
            if (block) next = block->count;
        }
    }

    template <class Apply>
    void through (int sample, Apply&& apply) noexcept
    {
        while (block && next < block->count && block->points[next].sample <= sample)
        {
            // Simultaneous queues have no cross-controller order. Require
            // unambiguous selectors and only one data value per master.
            struct Group
            {
                int hi = -1, lo = -1, data = -1;
                bool cancel = false;
                void set (int& field, int value) noexcept
                {
                    if (field >= 0 && field != value) cancel = true;
                    field = value;
                }
            } group[2];
            const auto stamp = block->points[next].sample;
            do
            {
                const auto& p = block->points[next++];
                auto& g = group[p.channel == 1 ? 0 : 1];
                switch (p.cc)
                {
                    case 101: g.set (g.hi, p.value); break;
                    case 100: g.set (g.lo, p.value); break;
                    case 6:   g.set (g.data, p.value); break;
                    default:  g.cancel = true; break; // NRPN
                }
            } while (next < block->count && block->points[next].sample == stamp);

            int sizes[] { -1, -1 };
            for (int i = 0; i < 2; ++i)
            {
                auto& sel = selected[i];
                const auto& g = group[i];
                if (g.cancel || g.hi > 0 || (g.lo >= 0 && g.lo != 6))
                {
                    sel = {};
                    continue;
                }
                if (g.hi == 0) sel.msb = 0;
                if (g.lo == 6) sel.lsb = 6;
                if (sel.msb == 0 && sel.lsb == 6 && g.data >= 0 && g.data <= 15)
                    sizes[i] = g.data;
            }
            // Incompatible simultaneous zone sizes would depend on queue order.
            if (sizes[0] > 0 && sizes[1] > 0 && sizes[0] + sizes[1] > 14) { clear(); continue; }
            if (sizes[0] >= 0) apply (1, sizes[0]);
            if (sizes[1] >= 0) apply (16, sizes[1]);
        }
    }
};
}
