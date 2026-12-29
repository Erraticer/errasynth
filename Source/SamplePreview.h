#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>
#include <cmath>
#include <thread>
#include <utility>

namespace errasynth
{
// ============================================================================
//  The held-mouse audition, for both pictures that have one.
//
//  Pressing the picture itself - away from every handle - plays it back while
//  the button is held. Two pages mean the same gesture: SAMPLE auditions the
//  selected zone out of the engine, REC auditions the take it just recorded out
//  of the copy the picture owns. The difference is only which PCM the caller
//  hands over and whether the edit's shape is baked into the level; everything
//  else (the fades, the mix-into-the-block, the progress the highlight reads) is
//  one implementation for both.
//
//  It is deliberately NOT a note: a note
//  would go through the patch's envelope, filter and effects, which is the
//  wrong answer to "what does this clip sound like". The two questions are
//  different and this one is about the file, so the preview is mixed straight
//  into the output by PluginProcessor::processBlock, after the engine has
//  written its block - nothing between the PCM and the speakers.
//
//  What that buys, and what it costs:
//
//    - Audible immediately, whatever the patch is doing. A pad with a four
//      second attack auditions like a one-shot, because no envelope is in the
//      way. Master volume does not move it either - the preview is not the
//      patch talking, it is the file talking.
//    - No pitch. A note would transpose from the zone's root; reading the PCM
//      directly plays it at its own rate, which is what "audition the file"
//      means.
//    - The trim window is honoured. The user who just dragged `in`/`out` has
//      to hear the result of that drag, so playback runs [play_start,
//      play_end) exactly as the engine would. The zone's level and gain are
//      NOT applied: those are mix decisions about the part this zone plays in
//      the instrument, and the preview is not that.
//    - REC supplies the same trimmed stereo buffer as export. Both channels
//      already share the edit's envelope and peak correction.
//    - The fades are ours. With no envelope there is nothing to hide a step
//      behind, so two milliseconds in and six out are ramps this class owns -
//      without them every press would be a click.
//
//  Threading, same three rules as TakeRecorder (which is where this shape was
//  copied from): the audio thread never allocates and never waits; the message
//  thread spins for at most one block only where it has to; and the audio
//  thread gives up a block rather than wait for the message thread. A dropped
//  block here is silence from a control the user is in the middle of touching.
// ============================================================================
class SamplePreview
{
public:
    //  Short enough to feel immediate, long enough that the step is not a
    //  click. The out-ramp is longer because a release is often the second half
    //  of a shape the ear is following.
    static constexpr double kFadeInSeconds  = 0.002;
    static constexpr double kFadeOutSeconds = 0.006;
    static constexpr double kEdgeSeconds    = 0.001;

    //  Fixed rather than the patch's level, and short of unity so a clip that
    //  peaks at 0 dBFS cannot clip the master on its own. The preview sits on
    //  top of whatever the synth is doing, so it has to leave room.
    static constexpr float kGain = 0.7f;

    // ---- message thread -----------------------------------------------------

    //  The editor copies the selected window while it owns the sample.
    //  Playback then uses only this private buffer. A long audition never
    //  pins an engine BankRead across callbacks or borrows the editor's PCM.
    void setSource (const float* pcm, int length, double sourceRate,
                    const float* right = nullptr, bool repeat = false)
    {
        if (pcm == nullptr || length <= 0 || ! std::isfinite (sourceRate) || sourceRate <= 0.0)
        {
            reset();
            return;
        }

        juce::AudioBuffer<float> next (right != nullptr ? 2 : 1, length);
        next.copyFrom (0, 0, pcm, length);
        if (right != nullptr) next.copyFrom (1, 0, right, length);
        if (repeat)
        {
            // Smooth the seam once on the private copy, keeping the head and period intact.
            const int count = juce::jmin (length / 4, (int) std::lround (sourceRate * 0.001));
            for (int ch = 0; ch < next.getNumChannels(); ++ch)
            {
                auto* x = next.getWritePointer (ch);
                for (int k = 0; k < count; ++k)
                {
                    auto& v = x[length - count + k];
                    v += (x[0] - v) * ((k + 1.0f) / count);
                }
            }
        }
        setPreparedSource (std::move (next), sourceRate, repeat);
    }

    // Transfer owned PCM only. Allocation, edits and disposal of the old
    // buffer all stay on the message thread outside the audio gate.
    void setPreparedSource (juce::AudioBuffer<float>&& prepared, double sourceRate, bool repeat = false)
    {
        // A hard trim can end at full scale, even on a right-only take.
        // Guard the monitor edge only. Leave loops, soft endings and files intact.
        const int n = prepared.getNumSamples();
        const bool hardEnd = ! repeat && n > 1 && prepared.getMagnitude (n - 1, 1) > .001f;
        ++sourceId_;
        takeGate();
        active_.store (false, std::memory_order_relaxed);
        releasing_ = false;
        envelope_ = 0.0f;
        position_ = 0.0;
        progress_.store (0.0f, std::memory_order_relaxed);
        std::swap (source_, prepared);
        length_ = source_.getNumSamples();
        sourceRate_ = sourceRate;
        looping_ = repeat;
        tailSamples_ = hardEnd ? juce::jmin (n * .25, sourceRate * kEdgeSeconds) : 0.0;
        giveGate();
    }

    // Message thread generation, invalidated when another page takes over.
    std::uint64_t sourceId() const noexcept { return sourceId_; }

    void start()
    {
        takeGate();
        if (length_ >= 2)
        {
            position_ = 0.0;
            envelope_ = 0.0f;
            releasing_ = false;
            progress_.store (0.0f, std::memory_order_relaxed);
            peak_.store (0.0f, std::memory_order_relaxed);
            active_.store (true, std::memory_order_release);
        }
        giveGate();
    }

    //  Asks rather than cuts: render walks the level down and only then clears
    //  the flag, which is what keeps a release from stepping.
    void stop()
    {
        takeGate();
        if (active_.load (std::memory_order_relaxed))
            releasing_ = true;
        giveGate();
    }

    //  Nothing loaded, nothing playing, buffer released. Used when the press
    //  lands on a zone that has no file yet - a row waiting for one, not a
    //  failure.
    void reset() { setPreparedSource ({}, 44100.0); }

    bool isActive() const noexcept { return active_.load (std::memory_order_relaxed); }

    // Audio thread only. Drop playback without waiting on the editor or
    // releasing its PCM. A new press initialises its own cursor and envelope.
    void interruptPlayback() noexcept { active_.store (false, std::memory_order_release); }

    //  0..1 across the slice this audition was given, published by the audio
    //  thread every block. The caller maps it into "where in the file" (see
    //  PluginProcessor::samplePreviewPhase) and the picture's own highlight -
    //  the same boost_ trail a note lights up - follows it. Without this the
    //  audition was silent *and* invisible: the trail reads the engine's phase,
    //  and an audition is not the engine.
    float progress() const noexcept { return progress_.load (std::memory_order_relaxed); }

    //  The loudest sample this audition has produced since start(), cleared by
    //  the next start(). Not a meter for the page - there is already one for
    //  the output - but the answer to the one question a silent press raises:
    //  "did any audio come out at all". Same job as TakeRecorder::peak, and
    //  for the same reason: a test that can only say "the trace says it
    //  started" cannot tell a missing press from a press that produced zeros.
    float lastPeak() const noexcept { return peak_.load (std::memory_order_relaxed); }

    // ---- audio thread -------------------------------------------------------

    //  Adds into the block. Called after the engine has written it and before
    //  the REC tap, so a take records what the room heard.
    void render (float* left, float* right, int numSamples, double outputRate) noexcept
    {
        if (left == nullptr || numSamples <= 0)
            return;
        if (! active_.load (std::memory_order_acquire))
            return;

        //  The message thread is replacing the buffer: drop this block instead
        //  of waiting for it. It happens only when a preview is being started or
        //  stopped, which is not a moment anyone is listening to the preview.
        if (gate_.test_and_set (std::memory_order_acquire))
            return;

        renderLocked (left, right, numSamples, outputRate);

        gate_.clear (std::memory_order_release);
    }

private:
    void renderLocked (float* left, float* right, int numSamples, double outputRate) noexcept
    {
        const int last = length_ - 1;
        if (last < 1)
        {
            active_.store (false, std::memory_order_relaxed);
            return;
        }

        const double rate = outputRate > 0.0 ? outputRate : 44100.0;
        const double step = sourceRate_ / rate;
        const float fadeIn  = (float) (1.0 / (kFadeInSeconds * rate));
        const float fadeOut = (float) (1.0 / (kFadeOutSeconds * rate));

        const float* pcm = source_.getReadPointer (0);
        const float* stereo = source_.getNumChannels() > 1 ? source_.getReadPointer (1) : nullptr;
        const double invLength = 1.0 / (double) length_;

        //  Accumulated across the block and published once, or the early exits
        //  below would each need their own store. Carried over from the last
        //  block, so the number a page reads after the release is the loudest of
        //  the whole audition rather than of its final fragment.
        float loudest = peak_.load (std::memory_order_relaxed);

        for (int i = 0; i < numSamples; ++i)
        {
            if (releasing_)
            {
                envelope_ -= fadeOut;
                if (envelope_ <= 0.0f)
                {
                    envelope_ = 0.0f;
                    peak_.store (loudest, std::memory_order_relaxed);
                    active_.store (false, std::memory_order_relaxed);
                    return;
                }
            }
            else if (envelope_ < 1.0f)
            {
                envelope_ = juce::jmin (1.0f, envelope_ + fadeIn);
            }

            // Preserve fractional overshoot at the seam, including on rate conversion.
            if (looping_ && position_ >= length_)
                position_ = std::fmod (position_, (double) length_);
            const int index = (int) position_;
            if (! looping_ && index > last)
            {
                //  The window ran out under the button. Stopping is the honest
                //  answer: the file is over, not the gesture.
                peak_.store (loudest, std::memory_order_relaxed);
                active_.store (false, std::memory_order_relaxed);
                return;
            }

            const float fraction = (float) (position_ - index);
            const float a = pcm[index];
            // A one-shot includes its final sample, without wrapping interpolation to the head.
            const int next = index == last ? (looping_ ? 0 : last) : index + 1;
            const float b = pcm[next];
            float gain = envelope_;
            if (tailSamples_ > 0.0 && last - position_ < tailSamples_)
                gain *= (float) (juce::jmax (0.0, last - position_) / tailSamples_);
            float value = (a + (b - a) * fraction) * gain * kGain;

            float other = value;
            if (stereo != nullptr)
            {
                const float r = stereo[index];
                other = (r + (stereo[next] - r) * fraction) * gain * kGain;
                if (right == nullptr) value = 0.5f * (value + other);
            }

            loudest = juce::jmax (loudest, std::abs (value), std::abs (other));

            left[i] += value;
            if (right != nullptr)
                right[i] += other;

            position_ += step;
        }

        if (looping_ && position_ >= length_)
            position_ = std::fmod (position_, (double) length_);
        progress_.store (juce::jlimit (0.0f, 1.0f, (float) (position_ * invLength)),
                         std::memory_order_relaxed);
        peak_.store (loudest, std::memory_order_relaxed);
    }

    void takeGate()
    {
        while (gate_.test_and_set (std::memory_order_acquire))
            std::this_thread::yield();
    }

    void giveGate() { gate_.clear (std::memory_order_release); }

    std::uint64_t sourceId_ = 0;
    juce::AudioBuffer<float> source_;
    int length_ = 0;
    double sourceRate_ = 44100.0;
    double tailSamples_ = 0.0;
    double position_ = 0.0;
    float envelope_ = 0.0f;
    bool releasing_ = false;
    bool looping_ = false;

    //  Written by the audio thread once per block, read by the picture's timer.
    //  See progress().
    std::atomic<float> progress_ { 0.0f };

    //  Read on the audio thread without the gate as a fast path, written on
    //  both sides (the audio thread clears it when the window runs out).
    std::atomic<bool> active_ { false };

    //  Written by the audio thread only, read anywhere. See lastPeak().
    std::atomic<float> peak_ { 0.0f };

    std::atomic_flag gate_ = ATOMIC_FLAG_INIT;
};
} // namespace errasynth
