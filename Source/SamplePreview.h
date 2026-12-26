#pragma once
#include <juce_core/juce_core.h>

//  The take path carries the editor's shape, and the shape is envelopeAt() - the
//  same function the picture draws and the bake writes (see the two rules at the
//  top of SampleEdit.h). A second copy of that mapping here is how "what I heard"
//  and "what got exported" start disagreeing, so this header takes the model
//  rather than the numbers.
#include "ui/SampleEdit.h"

#include <atomic>
#include <cmath>
#include <thread>
#include <vector>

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
//    - On the REC page the *shape* IS applied, and the opposite argument holds
//      there: a take's trim, fades and level have no meaning outside "this is
//      what will be exported", so an audition that skipped them would be
//      answering a question about a file that is never going to exist. The shape
//      arrives as osui::sampleedit::Edit and is read through envelopeAt(), so
//      the curve the picture draws is the curve the ear gets.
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

    //  Fixed rather than the patch's level, and short of unity so a clip that
    //  peaks at 0 dBFS cannot clip the master on its own. The preview sits on
    //  top of whatever the synth is doing, so it has to leave room.
    static constexpr float kGain = 0.7f;

    // ---- message thread -----------------------------------------------------

    //  The editor copies the selected window while it owns the sample.
    //  Playback then uses only this private buffer. A long audition never
    //  pins an engine BankRead across callbacks or borrows the editor's PCM.
    void setSource (const float* pcm, int length, double sourceRate,
                    const osui::sampleedit::Edit* shape = nullptr, const float* right = nullptr, bool repeat = false)
    {
        ++sourceId_;
        takeGate();
        active_.store (false, std::memory_order_relaxed);
        length_ = 0;
        releasing_ = false;
        envelope_ = 0.0f;
        position_ = 0.0;
        progress_.store (0.0f, std::memory_order_relaxed);

        //  The shape is copied with the audio and read on the audio thread, so
        //  moving a fade handle while the button is held cannot make the block
        //  half-old/half-new: the two are published together under the gate.
        looping_ = repeat;
        shapeOn_ = shape != nullptr;
        shape_ = shape != nullptr ? *shape : osui::sampleedit::Edit();
        shapeGain_ = shapeOn_ ? shape_.levelGain() : 1.0f;

        right_.clear();
        if (pcm != nullptr && length > 0 && sourceRate > 0.0)
        {
            pcm_.assign (pcm, pcm + length);
            if (right != nullptr) right_.assign (right, right + length);
            if (looping_)
            {
                // Smooth a non-zero boundary on the private preview copy only.
                // Keep the head and period intact. No per-wrap work or allocation.
                const auto bridge = [length, sourceRate] (std::vector<float>& x)
                {
                    if (x.empty()) return;
                    const int count = juce::jmin (length / 4, (int) std::lround (sourceRate * 0.001));
                    const float head = x.front();
                    for (int k = 0; k < count; ++k)
                    {
                        auto& v = x[(size_t) (length - count + k)];
                        v += (head - v) * ((k + 1.0f) / count);
                    }
                };
                bridge (pcm_);
                bridge (right_);
            }
            length_ = length;
            sourceRate_ = sourceRate;
        }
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
    void reset()
    {
        ++sourceId_;
        takeGate();
        active_.store (false, std::memory_order_relaxed);
        releasing_ = false;
        envelope_ = 0.0f;
        position_ = 0.0;
        length_ = 0;
        progress_.store (0.0f, std::memory_order_relaxed);
        shapeOn_ = false;
        shape_ = osui::sampleedit::Edit();
        shapeGain_ = 1.0f;
        std::vector<float>().swap (pcm_);
        std::vector<float>().swap (right_);
        giveGate();
    }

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

        const float* pcm = pcm_.data();
        const float* stereo = right_.empty() ? nullptr : right_.data();

        //  The shape, read once per block. `invSpan` maps a slice position to
        //  the file fraction envelopeAt() expects, and the gain is the edit's
        //  level - both are copies taken under the gate when the source was set,
        //  so nothing here reads a member the message thread can move.
        const bool shaped = shapeOn_;
        const float shapeFrom = shape_.in;
        const float shapeSpan = juce::jmax (1.0e-6f, shape_.out - shape_.in);
        const float shapeGain = shapeGain_;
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
            if (! looping_ && index >= last)
            {
                //  The window ran out under the button. Stopping is the honest
                //  answer: the file is over, not the gesture.
                peak_.store (loudest, std::memory_order_relaxed);
                active_.store (false, std::memory_order_relaxed);
                return;
            }

            const float fraction = (float) (position_ - index);
            const float a = pcm[index];
            const int next = index == last ? 0 : index + 1;
            const float b = pcm[next];
            float value = (a + (b - a) * fraction) * envelope_ * kGain;

            if (shaped)
            {
                //  The slice is the whole take; `in`/`out` are the trim. The
                //  fraction handed to envelopeAt is a fraction of the FILE, so
                //  the fades (stored against the file too) land where the
                //  picture draws them.
                const float u = shapeFrom + (float) (position_ * invLength) * shapeSpan;
                value *= osui::sampleedit::envelopeAt (shape_, u) * shapeGain;
            }

            float other = value;
            if (stereo != nullptr)
            {
                const float r = stereo[index];
                other = (r + (stereo[next] - r) * fraction) * envelope_ * kGain;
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
    std::vector<float> pcm_, right_;
    int length_ = 0;
    double sourceRate_ = 44100.0;
    double position_ = 0.0;
    float envelope_ = 0.0f;
    bool releasing_ = false;
    bool looping_ = false;

    //  The take's edit, or a default one. Copied under the gate with the audio;
    //  read on the audio thread only while the gate is held. shapeGain_ is
    //  levelGain() hoisted out of the sample loop - one std::pow, not 48000.
    osui::sampleedit::Edit shape_;
    bool  shapeOn_ = false;
    float shapeGain_ = 1.0f;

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
