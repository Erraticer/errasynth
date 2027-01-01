#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>
#include <cmath>
#include <thread>

// ============================================================================
//  Recording the synth's own output.
//
//  The REC page's audio half, and the only part of it that runs on the audio
//  thread. Three rules, in the order they are expensive to get wrong:
//
//    - The audio thread never allocates, never locks and never touches a file.
//      The buffer is sized once in prepare() - message thread, from
//      prepareToPlay - for the ceiling, kMaxSeconds. So changing the page's
//      3/5/10 limit between takes is not an allocation either; the limit is a
//      number to count to, not a size.
//    - The audio thread is never made to wait. write() gives up and returns if
//      another thread is inside it, which drops at most one block, and only
//      while a stop is in progress - which is exactly when the block is being
//      thrown away anyway.
//    - stop() is the one place that waits, and it waits for exactly one thing:
//      the audio thread to leave write(). Without it the page would read the
//      buffer while the audio thread was still filling it, which is not a
//      glitch, it is a data race.
//
//  None of this is a lock in the sense that matters - the side that could block
//  a deadline (the audio thread) only ever tries once - and the shape is the
//  same try-lock/stand-off the engine's own buffer swap uses on a preset load.
//
//  It records OUT, and only OUT. The synth's own output is a buffer that
//  processBlock has just finished rendering, so the tap is a read of something
//  that already exists and no channel index moves: the VST3 and VST builds
//  behave exactly as they did before this class existed. Recording the input
//  means the microphone and the audio bus, which is a standalone-only concern
//  and is the second stage - see Source::in on the page.
// ============================================================================
namespace errasynth
{
    class TakeRecorder
    {
    public:
        // Spelled out because JUCE_DECLARE_NON_COPYABLE below declares a
        // constructor, and a user-declared constructor is what stops the
        // implicit default one from existing.
        TakeRecorder() = default;

        // The hard ceiling, whatever the page's own limit is. Ten seconds is the
        // whole of the current feature, and the allocation is sized for it rather
        // than for the chosen limit so that 3 -> 5 -> 10 costs nothing.
        static constexpr int kMaxSeconds = 10;

        // ---- message thread, from prepareToPlay -----------------------------
        //  A host calls prepareToPlay again on every device change, so this is
        //  idempotent: reallocating a few megabytes each time would be a stall
        //  the user hears as a click on their own patch.
        void prepare (double sampleRate, int channels)
        {
            channels = juce::jlimit (1, 2, channels);
            const int rate = juce::jmax (1, (int) std::lround (sampleRate));
            const int maxSamples = rate * kMaxSeconds;

            if (rate == rate_ && channels == channels_
                && buffer_.getNumSamples() >= maxSamples
                && buffer_.getNumChannels() >= channels)
                return;

            // Parked first: setSize frees the old storage, so the audio thread
            // must not be inside write() while it runs. Nothing is recording
            // during prepareToPlay, but "nothing is recording" is an assumption
            // worth enforcing rather than one worth trusting.
            stop();
            rate_ = rate;
            channels_ = channels;
            target_ = 0;
            written_.store (0, std::memory_order_relaxed);
            peak_.store (0.0f, std::memory_order_relaxed);
            autoStopped_.store (false, std::memory_order_relaxed);
            buffer_.setSize (channels, maxSamples, false, true, true);
        }

        bool isPrepared() const noexcept { return rate_ > 0 && buffer_.getNumSamples() > 0; }

        // ---- message thread, the button -------------------------------------
        //  Returns false when the engine has not been prepared yet, which is the
        //  one case where starting would silently record nothing.
        bool start (int seconds)
        {
            if (! isPrepared())
                return false;

            // An automatic stop may still be releasing the previous take.
            stop();

            seconds = juce::jlimit (1, kMaxSeconds, seconds);
            target_ = juce::jmin (buffer_.getNumSamples(), seconds * rate_);
            written_.store (0, std::memory_order_relaxed);
            peak_.store (0.0f, std::memory_order_relaxed);
            autoStopped_.store (false, std::memory_order_relaxed);

            // Released last: everything above is read by the audio thread only
            // once this flag says it may look.
            recording_.store (true, std::memory_order_release);
            return true;
        }

        // Ends a take and returns once the audio thread is out of the buffer, so
        // every read below it is safe. Also the way a *limit* stop is finished
        // off: when the audio thread stopped itself, this is what confirms it
        // has left.
        void stop()
        {
            cancelCapture();
            settle();
        }

        // A host replacing project state may be on a non-UI thread.
        // Disarm only. Do not wait, touch storage, or publish this take.
        void cancelCapture() noexcept
        {
            recording_.store (false, std::memory_order_release);
            generation_.fetch_add (1, std::memory_order_acq_rel);
        }

        // Drops the take without keeping it. Message thread; settles first for
        // the same reason.
        void clear()
        {
            stop();
            written_.store (0, std::memory_order_relaxed);
            peak_.store (0.0f, std::memory_order_relaxed);
            autoStopped_.store (false, std::memory_order_relaxed);
        }

        // ---- audio thread ---------------------------------------------------
        //  `data` is read and never written. At most what is left of the take is
        //  copied, so a stop that lands mid-block cannot push the write pointer
        //  past the target or past the buffer.
        void write (const float* const* data, int channels, int numSamples) noexcept
        {
            const auto generation = generation_.load (std::memory_order_acquire);
            if (! recording_.load (std::memory_order_acquire))
                return;

            // A stop is in progress: drop the block rather than wait for it.
            if (gate_.test_and_set (std::memory_order_acquire))
                return;

            // stop() can complete between the fast check and taking the gate.
            // A rapid restart may even have set recording_ to true again.
            if (! recording_.load (std::memory_order_acquire)
                || generation != generation_.load (std::memory_order_acquire))
            {
                gate_.clear (std::memory_order_release);
                return;
            }

            const int room = target_ - written_.load (std::memory_order_relaxed);
            const int n = juce::jmin (numSamples, room, buffer_.getNumSamples() - written_.load (std::memory_order_relaxed));

            if (data != nullptr && n > 0)
            {
                const int ch = juce::jmin (channels, channels_, buffer_.getNumChannels());
                const int at = written_.load (std::memory_order_relaxed);
                float p = peak_.load (std::memory_order_relaxed);

                for (int c = 0; c < ch; ++c)
                {
                    const float* src = data[c];
                    if (src == nullptr)
                        continue;

                    buffer_.copyFrom (c, at, src, n);

                    // The peak is taken here rather than in a second pass the
                    // page would have to run: this loop is already touching
                    // every sample that gets kept, and the level of a take is
                    // the one number that says whether it recorded anything at
                    // all.
                    for (int i = 0; i < n; ++i)
                        p = juce::jmax (p, std::abs (src[i]));
                }

                peak_.store (p, std::memory_order_relaxed);

                // Release rather than relaxed, since the pages started drawing a
                // take while it is still being written: the count is what a
                // reader takes first, and a reader that has seen this value has
                // to see the samples behind it. Relaxed would let a live
                // waveform draw the *previous* block's samples under the new
                // count - a picture that lags by one block rather than a crash,
                // which is exactly the kind of bug that only a measurement finds.
                written_.store (at + n, std::memory_order_release);
            }

            if (written_.load (std::memory_order_relaxed) >= target_)
            {
                // The limit ended it, not the user. Written before `recording_`
                // goes false so that a page which sees the flag down also sees
                // the reason it is down.
                autoStopped_.store (true, std::memory_order_relaxed);
                recording_.store (false, std::memory_order_release);
            }

            gate_.clear (std::memory_order_release);
        }

        // ---- message thread, after stop() -----------------------------------
        bool isRecording() const noexcept { return recording_.load (std::memory_order_acquire); }
        int  written() const noexcept { return written_.load (std::memory_order_relaxed); }
        int  target() const noexcept { return target_; }
        int  channels() const noexcept { return channels_; }
        double sampleRate() const noexcept { return (double) rate_; }
        float peak() const noexcept { return peak_.load (std::memory_order_relaxed); }
        bool autoStopped() const noexcept { return autoStopped_.load (std::memory_order_relaxed); }
        bool hasTake() const noexcept { return written() > 0; }

        // How far along the take is, 0..1. Read every timer tick by the page, so
        // a progress bar cannot be the thing that is wrong when a recording looks
        // like it did nothing.
        float progress() const noexcept
        {
            return target_ > 0 ? (float) written() / (float) target_ : 0.0f;
        }

        // What was captured, as a copy the caller owns: the page hands it to the
        // editor and to the baker, both of which want a buffer that outlives the
        // next recording. Message thread, and allocates - which is why it is not
        // the thing the audio thread writes into.
        juce::AudioBuffer<float> takeBuffer() const
        {
            juce::AudioBuffer<float> out;
            const int n = written();
            if (n <= 0 || channels_ <= 0)
                return out;

            out.setSize (channels_, n);
            for (int c = 0; c < channels_; ++c)
                out.copyFrom (c, 0, buffer_.getReadPointer (c), n);
            return out;
        }

        // ---- message thread, while it is still rolling -----------------------
        //  The live picture's half of the deal. The REC page hands these to the
        //  take editor so it can draw a take that does not exist yet - and
        //  deliberately not takeBuffer(), because that copies, and a copy of a
        //  10s stereo take thirty times a second is a cost the picture would be
        //  charging to the recorder.
        //
        //  What makes reading with no lock safe is the pair of counters rather
        //  than luck: write() only ever writes at or above its own written(), so
        //  the samples below the count this returns are ones nothing is filling.
        //  The acquire pairs with the release in write(), so the samples behind
        //  the count are the ones it is claiming and not the block before them.
        //
        //  Meaningful only while isRecording(). Once stop() has settled, the
        //  caller who wants the audio wants takeBuffer() (or, on the page,
        //  setTake) - these pointers stay valid but the take has become a thing
        //  to hand over rather than a thing to watch.
        int liveWritten() const noexcept { return written_.load (std::memory_order_acquire); }

        const float* liveChannel (int channel) const noexcept
        {
            if (channel < 0 || channel >= buffer_.getNumChannels())
                return nullptr;
            return buffer_.getReadPointer (channel);
        }

    private:
        // Wait for the audio thread to leave write().
        //
        // The gate is held by the audio thread for the length of one copy and by
        // this thread to make that wait possible. write() itself never spins -
        // it sees the gate taken and returns - so the only thread that can ever
        // wait here is the message thread, and only for one block.
        void settle()
        {
            while (gate_.test_and_set (std::memory_order_acquire))
                std::this_thread::yield();
            gate_.clear (std::memory_order_release);
        }

        juce::AudioBuffer<float> buffer_;
        std::atomic_flag gate_ = ATOMIC_FLAG_INIT;
        std::atomic<unsigned> generation_ { 0 };

        // Message thread only, and only while recording_ is false - which is
        // what the settle() in prepare() and start() is for.
        int rate_ = 0;
        int channels_ = 0;
        int target_ = 0;

        // Written by the audio thread, read by the page. Relaxed everywhere
        // because the values only have to be *eventually* right for a readout,
        // and the ones that have to be right at a decision point are read after
        // stop() has settled - which is an ordering, not a value.
        std::atomic<int>   written_ { 0 };
        std::atomic<float> peak_ { 0.0f };
        std::atomic<bool>  autoStopped_ { false };
        std::atomic<bool>  recording_ { false };

        JUCE_DECLARE_NON_COPYABLE (TakeRecorder)
    };
}
