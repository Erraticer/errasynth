#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <thread>

// ============================================================================
//  A ring of the synth's most recent output, for the `listen` audio stream.
//
//  Same three rules as TakeRecorder, for the same reasons:
//
//    - The audio thread never allocates, never locks and never touches a file.
//      The ring is sized once in prepare() - message thread, from prepareToPlay -
//      and write() only copies into it. When nobody is listening it returns on
//      the first atomic load, so an unused tap costs one load per block.
//    - The audio thread is never made to wait. If prepare() is inside the gate
//      (a device change), the block is dropped rather than waited on.
//    - prepare() is the only waiter, and it waits for exactly one thing: the
//      audio thread to leave write() before it resizes the ring.
//
//  Readers are the Connection threads that asked for `listen`. Each keeps its
//  own cursor (an int64_t on its Client), so several listeners can read the
//  same ring without sharing state. A slow reader is never blocked and cannot
//  block the audio thread: when it has fallen more than the ring's capacity
//  behind, the oldest frames are skipped and counted in `dropped`.
// ============================================================================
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

            if (rate == rate_ && channels == channels_ && capacity == capacity_
                && ring_.getNumSamples() >= capacity && ring_.getNumChannels() >= channels)
                return;

            enabled_.store (false, std::memory_order_seq_cst);
            settle();
            //  A connection thread may be inside readInterleaved() right now.
            //  It re-checks enabled_ after announcing itself, so a reader that
            //  raced the store above leaves without touching the ring; one that
            //  got past the check is waited out here before the resize. Seq_cst
            //  on both sides is what makes one of those two cases certain.
            while (readers_.load (std::memory_order_seq_cst) > 0)
                std::this_thread::yield();

            rate_ = rate;
            channels_ = channels;
            capacity_ = capacity;
            written_.store (0, std::memory_order_relaxed);
            ring_.setSize (channels, capacity, false, true, true);
            enabled_.store (true, std::memory_order_release);
        }

        bool isPrepared() const noexcept { return rate_ > 0 && capacity_ > 0; }
        double sampleRate() const noexcept { return (double) rate_; }
        int channels() const noexcept { return channels_; }
        int capacity() const noexcept { return capacity_; }

        // ---- listener count (connection threads) ----------------------------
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

            const int cap = capacity_;
            if (data != nullptr && cap > 0 && numSamples > 0)
            {
                const int ch = juce::jmin (channels, channels_, ring_.getNumChannels());
                const int at = (int) (written_.load (std::memory_order_relaxed) % cap);
                const int n  = juce::jmin (numSamples, cap);
                const int first = juce::jmin (n, cap - at);

                for (int c = 0; c < ch; ++c)
                {
                    const float* src = data[c];
                    if (src == nullptr)
                        continue;

                    ring_.copyFrom (c, at, src, first);
                    if (n > first)
                        ring_.copyFrom (c, 0, src + first, n - first);
                }

                // Release, not relaxed: the reader acquire-loads this count and
                // then reads the samples behind it.
                written_.store (written_.load (std::memory_order_relaxed) + n,
                                std::memory_order_release);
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

            const int64_t w = written_.load (std::memory_order_acquire);

            // A prepare() (device change) reset written_ to zero: a cursor from
            // before it is meaningless, so start from what arrives next.
            if (cursor > w)
                cursor = w;

            int64_t avail = w - cursor;
            if (avail > (int64_t) capacity_)
            {
                dropped = avail - (int64_t) capacity_;
                cursor = w - (int64_t) capacity_;
                avail = capacity_;
            }

            const int n = (int) juce::jmin ((int64_t) maxFrames, avail);
            if (n <= 0)
            {
                readers_.fetch_sub (1, std::memory_order_seq_cst);
                return 0;
            }

            const float* left  = ring_.getReadPointer (0);
            const float* right = channels_ > 1 ? ring_.getReadPointer (1) : nullptr;

            for (int i = 0; i < n; ++i)
            {
                const int pos = (int) ((cursor + i) % capacity_);
                if (outChannels == 1)
                {
                    out[i] = right != nullptr ? 0.5f * (left[pos] + right[pos]) : left[pos];
                }
                else
                {
                    out[i * 2]     = left[pos];
                    out[i * 2 + 1] = right != nullptr ? right[pos] : left[pos];
                }
            }

            cursor += n;
            readers_.fetch_sub (1, std::memory_order_seq_cst);
            return n;
        }

    private:
        // Wait for the audio thread to leave write().
        //
        // The gate is held by the audio thread for the length of one copy and
        // by this thread to make that wait possible. write() itself never spins -
        // it sees the gate taken and returns - so the only thread that can ever
        // wait here is the message thread, and only for one block.
        void settle()
        {
            while (gate_.test_and_set (std::memory_order_acquire))
                std::this_thread::yield();
            gate_.clear (std::memory_order_release);
        }

        juce::AudioBuffer<float> ring_;
        std::atomic_flag gate_ = ATOMIC_FLAG_INIT;

        // Message thread only, and only while enabled_ is false.
        int rate_ = 0;
        int channels_ = 0;
        int capacity_ = 0;

        // Total frames written since the last prepare(). Wraps by modulo for
        // the ring position; the reader compares cursors against this count.
        std::atomic<int64_t> written_ { 0 };
        std::atomic<int> listeners_ { 0 };
        std::atomic<bool> enabled_ { false };
        mutable std::atomic<int> readers_ { 0 };

        JUCE_DECLARE_NON_COPYABLE (AudioTap)
    };
}
