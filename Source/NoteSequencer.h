#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <thread>

#include "NotePattern.h"

// ============================================================================
//  NoteSequencer.h — the piano roll's audio half.
//
//  The scheduler that turns a NotePattern into MIDI events and drops them into
//  the same MidiBuffer the on-screen keyboard already uses. It is the third
//  writer of that buffer and nothing else: see §1.1 of _notes/docs/PIANO_ROLL_PLAN.md
//  and ADR-4. There is no second call to processMidi and no new audio path -
//  the events simply appear where the engine already looks.
//
//  The three rules from TakeRecorder.h apply here unchanged, and the shape of
//  the snapshot exchange below is deliberately the same try-lock/stand-off:
//
//    - The audio thread never allocates, never locks and never touches a file.
//      Everything is fixed-size and lives in the object; publish() is the only
//      side that copies a pattern, and it is on the message thread.
//    - The audio thread is never made to wait. takeSnapshot() gives up if a
//      publish is in progress and keeps the copy it already had - at worst one
//      block late in picking up an edit, which nobody can hear.
//    - publish() is the one place that waits, and it waits for exactly one
//      thing: the audio thread to leave takeSnapshot().
//
//  The pattern is taken *by value* into local_, so the audio thread schedules
//  from its own memory and never reads the shared slots while working. That is
//  what lets the two slots be enough: a publish writes whichever slot is not
//  active, and the audio thread is not looking at either of them by then.
// ============================================================================

namespace errasynth
{
    // ========================================================================
    //  One pass of the pattern as a Standard MIDI File.
    //
    //  Here rather than on the page because two callers need it and they are on
    //  different threads: the grid's drag-out and the port's `pattern export`.
    //  One writer means the file a user drags into their DAW and the file an
    //  agent asks for are the same file, and neither can drift from the other.
    //
    //  One pass, not a repeat count: the pattern is a loop, and a loop written
    //  out N times is a decision the host can make (copy the clip). Written at
    //  960 ticks to the quarter note. The pattern's own resolution is 96, so
    //  the conversion is one integer multiply by 10 and every position the
    //  editor can hold lands on an exact tick - there is no rounding here to
    //  disagree with what the sequencer plays.
    //
    //  Writes through a TemporaryFile so a failure part-way cannot leave a
    //  half-written .mid where a whole one used to be.
    // ========================================================================
    // A preset DEMO needs an explicit tempo. Ordinary MIDI exports continue
    // to leave that decision to the receiving host.
    inline bool writePatternMidiStream (const NotePattern& pat, juce::OutputStream& stream, int micros = 0)
    {
        constexpr int tpq = 960;
        static_assert (tpq % NotePattern::kPpq == 0,
                       "the .mid resolution must be a whole multiple of the pattern's");
        constexpr int kMidiPerTick = tpq / NotePattern::kPpq;   // 960 / 96 = 10

        juce::MidiMessageSequence seq;
        if (micros > 0) seq.addEvent (juce::MidiMessage::tempoMetaEvent (micros));
        for (int i = 0; i < pat.count; ++i)
        {
            const Note& n = pat.notes[i];
            seq.addEvent (juce::MidiMessage::noteOn  (1, n.pitch, n.velocity),
                          (double) (pat.noteStartTicks (n) * kMidiPerTick));
            seq.addEvent (juce::MidiMessage::noteOff (1, n.pitch),
                          (double) (pat.noteEndTicks (n) * kMidiPerTick));
        }
        seq.updateMatchedPairs();
        seq.addEvent (juce::MidiMessage::endOfTrack(),
                      (double) (pat.clampedLength() * kMidiPerTick));

        juce::MidiFile mf;
        mf.setTicksPerQuarterNote (tpq);
        mf.addTrack (seq);
        return mf.writeTo (stream);
    }

    inline bool writePatternMidi (const NotePattern& pat, const juce::File& out, juce::String& whyNot)
    {
        if (pat.count <= 0)
        {
            whyNot = "the pattern is empty";
            return false;
        }

        juce::TemporaryFile temp (out);
        if (auto os = std::unique_ptr<juce::FileOutputStream> (temp.getFile().createOutputStream()))
        {
            const bool wrote = writePatternMidiStream (pat, *os);
            os->flush();

            // The stream has to go before the swap. Windows will not rename a
            // file that is still open, so leaving `os` alive here makes
            // overwriteTargetFileWithTemporary() fail - and the failure looks
            // like "the MIDI writer refused", which is not what happened. This
            // is the reset() in JUCE's own example (juce_TemporaryFile.h:59).
            os.reset();

            if (wrote && temp.overwriteTargetFileWithTemporary())
                return true;
        }

        whyNot = "could not write " + out.getFullPathName();
        return false;
    }

    // The name an export gets: timestamped, so an export is never something the
    // user silently loses to a later one. One naming rule, both callers.
    inline juce::File patternMidiFile (const juce::File& dir)
    {
        return dir.getChildFile ("pattern_"
                                 + juce::Time::getCurrentTime().formatted ("%Y%m%d-%H%M%S")
                                 + ".mid");
    }

    class NoteSequencer
    {
    public:
        // Audio thread or suspended engine. Project restore can reuse voices.
        // Retire held roll keys before the next host event, without CC123.
        template <class Release>
        void retireRoll (Release&& release) noexcept
        {
            if (! wasPlaying_ && ! pendingCount_) return;
            for (int i = 0; i < pendingCount_; ++i) release (pending_[i].pitch);
            pendingCount_ = 0;
            wasPlaying_ = false;
            lastPpq_ = -1.;
            allOffRequested_.store (false);
        }

        static constexpr int kPendingMax = 256;   // note-offs in flight at once

        NoteSequencer() = default;

        // ---- message thread -------------------------------------------------
        //  Publishes a new immutable snapshot. The page calls this after every
        //  edit - a click, a drag, a clear, a load - so what the audio thread
        //  plays is always a whole pattern as it was at one instant, never a
        //  half-finished edit.
        void publish (const NotePattern& p) noexcept
        {
            while (gate_.test_and_set (std::memory_order_acquire))
                std::this_thread::yield();

            const int next = 1 - active_.load (std::memory_order_relaxed);
            slots_[next] = p;
            // Playback order only. Sort off the audio thread, including swing.
            auto& playback = slots_[next];
            std::sort (playback.notes, playback.notes + playback.count,
                       [&playback] (const Note& a, const Note& b) {
                           return playback.noteStartTicks (a) < playback.noteStartTicks (b);
                       });
            active_.store (next, std::memory_order_release);
            revision_.fetch_add (1, std::memory_order_release);

            gate_.clear (std::memory_order_release);
        }

        // Asks the audio thread to silence everything on its next block and
        // forget what was ringing. Message thread. Used by "clear" and by the
        // stop button: without it, clearing the pattern while it plays would
        // leave the notes that were already sounding to ring out their own
        // lengths, which reads as "clear did not work".
        void requestAllNotesOff() noexcept
        {
            allOffRequested_.store (true, std::memory_order_release);
        }

        // ---- audio thread ---------------------------------------------------
        //  The whole scheduler. ppq0/ppq1 are the host's song position at the
        //  start and end of this block, in quarter notes; `playing` is the
        //  host transport. Both are read from the values processBlock has
        //  already computed for the engine, so there is one clock in the plugin
        //  and not two (the plan's §2.3).
        void process (juce::MidiBuffer& midi,
                      int numSamples,
                      double ppq0, double ppq1,
                      bool playing) noexcept
        {
            if (numSamples <= 0)
                return;

            // A stop request (or the transport stopping) must beat everything
            // else: it is the only path that guarantees a note cannot outlive
            // the gesture that ended it.
            if (allOffRequested_.exchange (false, std::memory_order_acq_rel)
                || ! playing)
            {
                if (wasPlaying_ || pendingCount_ > 0)
                    allNotesOff (midi, 0);
                pendingCount_ = 0;
                wasPlaying_   = false;
                lastPpq_      = ppq0;
                return;
            }

            const NotePattern* pat = takeSnapshot();
            const double patLen = pat->patternLengthPpq();

            if (patLen <= 0.0 || pat->count <= 0)
            {
                // Nothing to play - but a note may still be ringing from before
                // the pattern was emptied, and the transport is still rolling.
                // One all-notes-off, not one per block: wasPlaying_ is only set
                // by a block that actually scheduled a note (the bottom of this
                // function), so after the first empty block it reads false and
                // the guard stops firing. Setting it *here* - which this branch
                // once did - kept the guard true forever, and a CC123 every
                // block silenced the whole keyboard for as long as the
                // transport rolled over an empty pattern. The keyboard's notes
                // are not this scheduler's to stop.
                if (wasPlaying_ || pendingCount_ > 0)
                    allNotesOff (midi, 0);
                pendingCount_ = 0;
                wasPlaying_   = false;
                lastPpq_      = ppq1;
                return;
            }

            const double blockLen = ppq1 - ppq0;

            // Continuity. The host jumps when the user clicks the timeline,
            // loops a section, or restarts; the first block after a start is a
            // jump by definition. Either way what is sounding belongs to a
            // different position, and the pending note-offs we hold point at
            // times the playhead has already passed - so without this step a
            // note that was on across the loop point simply stays on (the
            // plan's §2.3 step 3, and the "残留 note-on 一直响" row of §7).
            bool jumped = false;
            if (! wasPlaying_ || lastPpq_ < 0.0)
            {
                jumped = true;
            }
            else
            {
                // bpm changes only land on block boundaries, so a block is a
                // straight line in ppq and expecting exactly the previous
                // block's end is right rather than approximate. The half-block
                // tolerance is for rounding in the host's own ppq reporting,
                // not for a real discontinuity.
                const double tol = std::abs (blockLen) * 0.5 + 1e-6;
                if (std::abs (ppq0 - lastPpq_) > tol)
                    jumped = true;
            }

            if (jumped)
            {
                allNotesOff (midi, 0);
                pendingCount_ = 0;
            }

            // Release a prior note before re-triggering its pitch. Overlapping
            // notes retain the latest end through pushPending. Drain the rest
            // after scheduling so notes can start and end in the same block.
            auto release = [&] (int i)
            {
                const int off = offsetFor (pending_[i].endPpq, ppq0, ppq1, numSamples);
                midi.addEvent (juce::MidiMessage::noteOff (1, pending_[i].pitch), off);
                pending_[i] = pending_[--pendingCount_];
            };

            // Note-ons. The pattern repeats for as long as the host rolls,
            //    so every repetition the block overlaps is walked - a block
            //    longer than the pattern catches more than one.
            const long long repFirst = (long long) std::floor (ppq0 / patLen);
            const long long repLast  = (long long) std::floor (ppq1 / patLen);
            for (long long rep = repFirst; rep <= repLast; ++rep)
            {
                const double base = (double) rep * patLen;
                for (int i = 0; i < pat->count; ++i)
                {
                    const Note&  n     = pat->notes[i];
                    const double start = base + pat->noteStartPpq (n);
                    if (start < ppq0 || start >= ppq1)
                        continue;                      // not this block

                    for (int k = 0; k < pendingCount_; ++k)
                        if (pending_[k].pitch == n.pitch && pending_[k].endPpq <= start)
                        {
                            release (k);
                            break;
                        }
                    const int on = offsetFor (start, ppq0, ppq1, numSamples);
                    midi.addEvent (juce::MidiMessage::noteOn (1, n.pitch, n.velocity), on);
                    pushPending (n.pitch, base + pat->noteEndPpq (n));
                }
            }

            for (int k = 0; k < pendingCount_; )
            {
                if (pending_[k].endPpq < ppq1) release (k);
                else ++k;
            }

            wasPlaying_ = true;
            lastPpq_    = ppq1;
        }

        // A copy of the pattern the audio thread is currently scheduling, for a
        // readout that must agree with the sound. Message thread; allocates
        // nothing beyond the return value.
        NotePattern lastPublished() const noexcept
        {
            // A restore can publish on a host thread. Hold the same short
            // gate as publish() so even a second publish cannot reuse our slot.
            while (gate_.test_and_set (std::memory_order_acquire))
                std::this_thread::yield();
            const auto copy = slots_[active_.load (std::memory_order_relaxed)];
            gate_.clear (std::memory_order_release);
            return copy;
        }

    private:
        struct Pending { int pitch = 0; double endPpq = 0.0; };

        // Audio thread. Returns a pattern it owns outright.
        const NotePattern* takeSnapshot() noexcept
        {
            const std::uint32_t rev = revision_.load (std::memory_order_acquire);
            if (rev == localRev_)
                return &local_;                    // unchanged; the copy stands

            // A publish is in progress - keep last block's pattern rather than
            // wait for it. One block of lag on an edit is inaudible; blocking
            // the audio thread is not.
            if (gate_.test_and_set (std::memory_order_acquire))
                return &local_;

            local_    = slots_[active_.load (std::memory_order_relaxed)];
            localRev_ = rev;
            gate_.clear (std::memory_order_release);
            return &local_;
        }

        static int offsetFor (double ppq, double ppq0, double ppq1, int numSamples) noexcept
        {
            const double span = ppq1 - ppq0;
            if (span <= 0.0)
                return 0;
            const double frac = (ppq - ppq0) / span;
            int off = (int) std::lround (frac * (double) (numSamples - 1));
            if (off < 0)            off = 0;
            if (off > numSamples - 1) off = numSamples - 1;
            return off;
        }

        void pushPending (int pitch, double endPpq) noexcept
        {
            // One pending note-off per pitch, carrying the *latest* end among the
            // notes of that pitch sounding at once. The editor lets two notes of
            // the same pitch overlap (a fine snap makes it easy to do by hand),
            // and with one entry each the earlier note-off would sound while the
            // later note was still meant to be held - the note would be cut in
            // half, which reads as a bug in the sequencer rather than as the
            // overlap the user drew. The union's end plays the overlap as the one
            // note the ear hears out of a monophonic voice.
            for (int i = 0; i < pendingCount_; ++i)
            {
                if (pending_[i].pitch != pitch)
                    continue;
                if (endPpq > pending_[i].endPpq)
                    pending_[i].endPpq = endPpq;
                return;
            }

            if (pendingCount_ >= kPendingMax)
                return;                            // full: the note-off is lost, not the note
            pending_[pendingCount_].pitch  = pitch;
            pending_[pendingCount_].endPpq = endPpq;
            ++pendingCount_;
        }

        void allNotesOff (juce::MidiBuffer& midi, int sample) noexcept
        {
            // Explicit note-offs for what we know is on, then the channel-wide
            // all-notes-off as a belt-and-braces: if the two ever disagree, the
            // engine still stops, which is the outcome that matters.
            for (int i = 0; i < pendingCount_; ++i)
                midi.addEvent (juce::MidiMessage::noteOff (1, pending_[i].pitch), sample);
            midi.addEvent (juce::MidiMessage::allNotesOff (1), sample);
        }

        // Shared: the two snapshots and the slot pointer.
        NotePattern         slots_[2];
        std::atomic<int>    active_ { 0 };
        std::atomic<std::uint32_t> revision_ { 0 };
        mutable std::atomic_flag gate_ = ATOMIC_FLAG_INIT;
        std::atomic<bool>   allOffRequested_ { false };

        // Audio thread only - the whole reason two slots are enough.
        NotePattern         local_;
        std::uint32_t       localRev_ = 0;

        Pending             pending_[kPendingMax];
        int                 pendingCount_ = 0;
        double              lastPpq_ = -1.0;
        bool                wasPlaying_ = false;

        JUCE_DECLARE_NON_COPYABLE (NoteSequencer)
    };
}
