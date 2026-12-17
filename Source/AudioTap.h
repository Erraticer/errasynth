#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <thread>
#include <memory>

// ============================================================================
//  A ring of the synth's most recent output, for the `listen` audio stream.
//
//  A single real-time writer reserves its range before copying and publishes
//  the end afterwards. Readers validate against the reservation after copying.
//  Atomic samples keep concurrent wraparound defined; readers never block audio.
//  A format change drains active users before swapping the allocation.
namespace errasynth
{
    class AudioTap
    {
    public:
        // Ring capacity. Two seconds is far more than one 20-50 ms push needs,
        // and small enough that a stalled listener loses old audio rather than
        // pinning megabytes it will never read.
        static constexpr int kMaxSeconds = 2;

        AudioTap() = default;

        // ---- message thread, from prepareToPlay -----------------------------
        //  A host calls prepareToPlay again on every device change, so this is
        //  idempotent: nothing is reallocated when the rate and channel count
        //  are unchanged.
        void prepare (double sampleRate, int channels)
        {
            channels = juce::jlimit (1, 2, channels);
            const int rate = juce::jmax (1, (int) std::lround (sampleRate));
            const int capacity = rate * kMaxSeconds;

            if (rate == rate_ && channels == channels_) return;
            auto next = std::make_unique<std::atomic<float>[]> ((size_t) capacity * channels);
            generation_.fetch_add (1);
            enabled_.store (false);
            while (gate_.test_and_set (std::memory_order_acquire)) std::this_thread::yield();
            while (readers_.load() != 0) std::this_thread::yield();
            ring_ = std::move (next);
            rate_ = rate;
            channels_ = channels;
            capacity_ = capacity;
            written_ = 0;
            reserved_ = 0;
            generation_.fetch_add (1);
            enabled_.store (true);
            gate_.clear (std::memory_order_release);
        }

        bool isPrepared() const noexcept { return enabled_.load(); }
        double sampleRate() const noexcept { return rate_.load(); }
        int channels() const noexcept { return channels_.load(); }
        int capacity() const noexcept { return capacity_.load(); }
        uint64_t generation() const noexcept { return generation_.load(); }

        void addListener() noexcept { listeners_.fetch_add (1, std::memory_order_acq_rel); }

        void removeListener() noexcept
        {
            int cur = listeners_.load (std::memory_order_relaxed);
            while (cur > 0
                   && ! listeners_.compare_exchange_weak (cur, cur - 1,
                                                          std::memory_order_acq_rel,
                                                          std::memory_order_relaxed))
            {
            }
        }

        int listenerCount() const noexcept { return listeners_.load (std::memory_order_relaxed); }

        // Frames written so far (monotonic until the next prepare()). A new
        // listener starts its cursor here so it hears from now, not the ring's
        // history.
        int64_t written() const noexcept { return written_.load (std::memory_order_acquire); }

        // ---- audio thread ---------------------------------------------------
        void write (const float* const* data, int channels, int numSamples) noexcept
        {
            // The ordinary path when nobody is listening: one load, then out.
            if (listeners_.load (std::memory_order_acquire) <= 0)
                return;

            if (! enabled_.load (std::memory_order_acquire))
                return;

            // prepare() is resizing: drop this block, never wait for it.
            if (gate_.test_and_set (std::memory_order_acquire))
                return;

            const int cap = capacity_.load (std::memory_order_relaxed);
            if (data && cap > 0 && numSamples > 0)
            {
                const int ch = channels_.load (std::memory_order_relaxed);
                const auto start = written_.load (std::memory_order_relaxed);
                const auto end = start + numSamples;
                reserved_.store (end, std::memory_order_release);
                const int first = juce::jmax (0, numSamples - cap);
                int pos = (int) ((start + first) % cap);
                for (int i = first; i < numSamples; ++i)
                {
                    for (int c = 0; c < ch; ++c)
                        ring_[pos * ch + c].store (c < channels && data[c] ? data[c][i] : 0.0f,
                                                   std::memory_order_release);
                    if (++pos == cap) pos = 0;
                }
                written_.store (end, std::memory_order_release);
            }
            gate_.clear (std::memory_order_release);
        }

        // ---- connection thread ----------------------------------------------
        //  Interleave the frames written since `cursor` into `out` (float, -1..1).
        //  outChannels 1 = channel average, 2 = stereo (a mono tap duplicates to
        //  both). `dropped` receives the frames skipped because the reader fell
        //  more than the ring's capacity behind. Returns the frames copied and
        //  advances `cursor` by the same amount.
        int readInterleaved (int64_t& cursor, int outChannels, float* out,
                             int maxFrames, int64_t& dropped) const noexcept
        {
            dropped = 0;
            if (out == nullptr || maxFrames <= 0 || capacity_ <= 0
                || outChannels < 1 || outChannels > 2)
                return 0;

            if (! enabled_.load (std::memory_order_seq_cst))
                return 0;

            //  Announce this reader, then check again: prepare() clears
            //  enabled_ before waiting on readers_, so either it sees us and
            //  waits, or we see the clear and never touch the old ring.
            readers_.fetch_add (1, std::memory_order_seq_cst);
            if (! enabled_.load (std::memory_order_seq_cst))
            {
                readers_.fetch_sub (1, std::memory_order_seq_cst);
                return 0;
            }

            const auto w = written_.load (std::memory_order_acquire);
            const int cap = capacity_.load();
            const int ch = channels_.load();
            cursor = juce::jlimit<int64_t> (0, w, cursor);
            const auto oldest = juce::jmax<int64_t> (0, w - cap);
            if (cursor < oldest) { dropped = oldest - cursor; cursor = oldest; }
            int n = (int) juce::jmin<int64_t> (maxFrames, w - cursor);
            for (int i = 0; i < n; ++i)
            {
                const int pos = (int) ((cursor + i) % cap) * ch;
                const float l = ring_[pos].load (std::memory_order_acquire);
                const float r = ch == 2 ? ring_[pos + 1].load (std::memory_order_acquire) : l;
                out[i * outChannels] = outChannels == 1 ? 0.5f * (l + r) : l;
                if (outChannels == 2) out[i * 2 + 1] = r;
            }
            // Seeing any overwritten sample also observes the preceding reservation.
            // Discard the copy and account for loss against the next published end.
            if (reserved_.load (std::memory_order_acquire) - cap > cursor) n = 0;
            cursor += n;
            readers_.fetch_sub (1);
            return n;
        }

    private:
        static_assert (std::atomic<float>::is_always_lock_free && std::atomic<int64_t>::is_always_lock_free);
        std::unique_ptr<std::atomic<float>[]> ring_;
        std::atomic<int64_t> reserved_ { 0 };
        std::atomic<uint64_t> generation_ { 0 };
        std::atomic_flag gate_ = ATOMIC_FLAG_INIT;

        // Message thread only, and only while enabled_ is false.
        std::atomic<int> rate_ { 0 };
        std::atomic<int> channels_ { 0 };
        std::atomic<int> capacity_ { 0 };

        // Total frames written since the last prepare(). Wraps by modulo for
        // the ring position; the reader compares cursors against this count.
        std::atomic<int64_t> written_ { 0 };
        std::atomic<int> listeners_ { 0 };
        std::atomic<bool> enabled_ { false };
        mutable std::atomic<int> readers_ { 0 };

        JUCE_DECLARE_NON_COPYABLE (AudioTap)
    };
}
