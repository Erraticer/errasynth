#pragma once
#include <atomic>
#include <array>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <mutex>

namespace errasynth
{
// One producer (processBlock). Only non-audio readers take the control mutex.
// Lifetime totals plus a sliding window of per-block budget ratios.
class CallbackMeter
{
    using U = std::uint64_t;
    using Clock = std::chrono::steady_clock;
    static_assert (std::atomic<U>::is_always_lock_free);
    static constexpr size_t capacity = 2048;
    struct Values
    {
        U count = 0, elapsedNs = 0, budgetNs = 0, worstNs = 0, over = 0;
        U lastNs = 0, frames = 0, rate = 0, lastVoices = 0, peakVoices = 0;
        U growths = 0, maxMidiBytes = 0, peakPpm = 0;
    };
public:
    struct Report : Values
    {
        bool enabled = false;
        U epoch = 0, window = 0;
        double p50 = 0, p95 = 0, p99 = 0;
    };
    U start (bool onlyIfIdle = false)
    {
        std::lock_guard<std::mutex> guard (control);
        if (onlyIfIdle && (command.load() & 1)) return 0;
        const U next = (command.load() & ~U(1)) + 3;
        command.store (next);
        return next;
    }
    void stop (U expected = 0)
    {
        std::lock_guard<std::mutex> guard (control);
        if (! expected || expected == command.load()) command.fetch_and (~U(1));
    }
    class Block
    {
    public:
        Block (CallbackMeter& owner, int size, double hz) noexcept
            : meter (owner), ticket (owner.command.load (std::memory_order_relaxed)), frames (size), rate (hz)
        {
            if (active()) begin = Clock::now();
        }
        bool active() const noexcept { return (ticket & 1) && frames > 0 && rate > 0; }
        ~Block() noexcept
        {
            if (active())
                meter.record (ticket, frames, rate, (U) std::chrono::duration_cast<std::chrono::nanoseconds>
                              (Clock::now() - begin).count(), voices, midiBytes, moved);
        }
        int voices = 0, midiBytes = 0;
        bool moved = false;
    private:
        CallbackMeter& meter;
        U ticket;
        int frames;
        double rate;
        Clock::time_point begin;
    };

    // Publish a completed block. A stop discards a block still in flight.
    void record (U ticket, int frames, double rate, U ns, int voices, int bytes, bool moved) noexcept
    {
        if (! (ticket & 1) || command.load() != ticket || frames <= 0 || ! (rate > 0)) return;
        const U budget = std::max<U> (1, (U) std::llround (frames * 1.0e9 / rate));
        const U ppm = (U) std::llround (ns * 1.0e6 / budget);
        if (writerTicket != ticket) { running = {}; writerTicket = ticket; }
        auto& v = running;
        ++v.count;
        v.elapsedNs += ns;
        v.budgetNs += budget;
        v.worstNs = std::max (v.worstNs, ns);
        v.peakPpm = std::max (v.peakPpm, ppm);
        v.over += ns > budget;
        v.lastNs = ns;
        v.frames = (U) frames;
        v.rate = (U) std::llround (rate);
        v.lastVoices = (U) voices;
        v.peakVoices = std::max (v.peakVoices, v.lastVoices);
        v.growths += moved;
        v.maxMidiBytes = std::max (v.maxMidiBytes, (U) bytes);
        // A non-blocking handoff. The reader never touches the writer's totals.
        if (! publishing.test_and_set (std::memory_order_acquire))
        {
            if (command.load() == ticket)
            {
                if (publishedTicket != ticket) { samples = 0; publishedTicket = ticket; }
                recent[samples++ % capacity] = ppm;
                published = v;
            }
            publishing.clear (std::memory_order_release);
        }
    }

    Report read()
    {
        std::lock_guard<std::mutex> guard (control);
        std::array<U, capacity> window;
        Report out;
        const auto ticket = command.load();
        out.enabled = (ticket & 1) != 0;
        out.epoch = ticket ? (ticket | 1) : 0;
        while (publishing.test_and_set (std::memory_order_acquire)) {}
        if ((ticket | 1) == publishedTicket)
        {
            static_cast<Values&> (out) = published;
            out.window = std::min<U> (samples, capacity);
            std::copy_n (recent.begin(), out.window, window.begin());
        }
        publishing.clear (std::memory_order_release);
        if (out.window)
        {
            std::sort (window.begin(), window.begin() + out.window);
            auto pct = [&] (U n) { return window[(n * out.window - 1) / 100] / 10000.0; };
            out.p50 = pct (50); out.p95 = pct (95); out.p99 = pct (99);
        }
        return out;
    }
private:
    std::mutex control;
    std::atomic<U> command { 0 };
    U writerTicket = 0;
    Values running;
    std::atomic_flag publishing = ATOMIC_FLAG_INIT;
    Values published;
    U publishedTicket = 0, samples = 0;
    std::array<U, capacity> recent {};
};
}
