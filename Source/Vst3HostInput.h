#pragma once

#include <atomic>
#include <cstdint>
#include <vector>

namespace juce { class AudioProcessor; }

namespace erra
{
// A DAW can queue a controller edit until a future process call. Keep
// track of the first input pass following each edit, even for process(0).
// Older input may still arrive later and is always applied normally.
struct HostInputs
{
    using Ticket = std::uint64_t;
    static_assert (std::atomic<Ticket>::is_always_lock_free);
    struct Lane
    {
        std::atomic<unsigned>* epoch = nullptr;
        Ticket posted = 0;  // message thread only
    };
    std::vector<Lane> lanes; // allocated once at parameter registration
    std::atomic<Ticket> latest { 0 }, processed { 0 };

    bool valid (int i) const noexcept { return i >= 0 && (std::size_t) i < lanes.size(); }

    void repeatedHostPoint (int i) noexcept
    {
        if (valid (i))
            if (auto* epoch = lanes[(std::size_t) i].epoch)
                epoch->fetch_add (1, std::memory_order_relaxed);
    }

    // Both methods run on the message thread. Waiting is per control.
    void sent (int i) noexcept
    {
        if (valid (i)) lanes[(std::size_t) i].posted = latest.fetch_add (1, std::memory_order_release) + 1;
    }
    bool awaitingInput (int i) const noexcept
    {
        return valid (i) && lanes[(std::size_t) i].posted > processed.load (std::memory_order_acquire);
    }

    // The audio thread only reads counters when there is no new edit.
    Ticket beginInput() const noexcept { return latest.load (std::memory_order_acquire); }
    void endInput (Ticket ticket) noexcept
    {
        if (ticket > processed.load (std::memory_order_relaxed))
            processed.store (ticket, std::memory_order_release);
    }
};

HostInputs& hostInputsFor (juce::AudioProcessor&) noexcept;
}
