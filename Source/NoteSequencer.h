#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <thread>

#include "NotePattern.h"
#include "ExportFile.h"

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
    inline bool writePatternMidiStream (const NotePattern& pat, juce::OutputStream& stream, int micros = 0,
                                        juce::String* whyNot = nullptr)
    {
        constexpr int tpq = PatternWheel::ppq;
        auto refuse = [whyNot] (const char* reason)
        {
            if (whyNot) *whyNot = reason;
            return false;
        };
        // PROJECT can sustain across the wrap. A one-pass file cannot do
        // that without changing its length or losing the release. Keep the
        // original performance and let the user choose the edit instead.
        const int end = pat.clampedLength();
        if (! pat.wheel.fits (end * NotePattern::wheelScale))
            return refuse ("Check the PROJECT CC1 points against the loop.");
        if (pat.count < 1 || pat.count > pat.kMaxNotes || ! std::isfinite (pat.swing))
            return refuse ("Check the PROJECT notes and swing.");
        const Note* ordered[NotePattern::kMaxNotes];
        for (int i = 0; i < pat.count; ++i)
        {
            const auto& n = pat.notes[i];
            if (n.start < 0 || n.start >= end || n.length < 1 || n.length > end || pat.noteEndTicks (n) > end)
                return refuse ("Shorten notes or extend the loop (including swing).");
            if (n.pitch < 0 || n.pitch > 127 || ! std::isfinite (n.velocity)
                || n.velocity < 0.f || n.velocity > 1.f || ! juce::MidiMessage::noteOn (1, n.pitch, n.velocity).isNoteOn())
                return refuse ("Check pitches and raise any zero MIDI velocities.");
            ordered[i] = &n;
        }
        // The editor stores insertion order. An earlier note's Off must
        // precede a retrigger at the same tick, including a reverse edit.
        std::stable_sort (ordered, ordered + pat.count, [&pat] (const Note* a, const Note* b) {
            return pat.noteStartTicks (*a) < pat.noteStartTicks (*b);
        });
        int ends[128] {};
        for (int i = 0; i < pat.count; ++i)
        {
            const Note& n = *ordered[i];
            if (pat.noteStartTicks (n) < ends[n.pitch])
                return refuse ("Separate overlapping notes of the same pitch in PROJECT.");
            ends[n.pitch] = pat.noteEndTicks (n);
        }
        static_assert (tpq % NotePattern::kPpq == 0,
                       "the .mid resolution must be a whole multiple of the pattern's");
        constexpr int kMidiPerTick = tpq / NotePattern::kPpq;   // 960 / 96 = 10

        juce::MidiMessageSequence seq;
        if (micros > 0) seq.addEvent (juce::MidiMessage::tempoMetaEvent (micros));
        for (int i = 0; i < pat.wheel.count; ++i)
            seq.addEvent (juce::MidiMessage::controllerEvent (1, 1, pat.wheel.value (i)), pat.wheel.tick (i));
        for (int i = 0; i < pat.count; ++i)
        {
            const Note& n = *ordered[i];
            seq.addEvent (juce::MidiMessage::noteOn  (1, n.pitch, n.velocity),
                          (double) (pat.noteStartTicks (n) * kMidiPerTick));
            seq.addEvent (juce::MidiMessage::noteOff (1, n.pitch),
                          (double) (pat.noteEndTicks (n) * kMidiPerTick));
        }
        // Equal timestamps preserve insertion order. EOT is always last.
        seq.addEvent (juce::MidiMessage::endOfTrack(),
                      (double) (pat.clampedLength() * kMidiPerTick));

        juce::MidiFile mf;
        mf.setTicksPerQuarterNote (tpq);
        mf.addTrack (seq);
        return mf.writeTo (stream);
    }

    inline bool writePatternMidi (const NotePattern& pat, const juce::File& out, juce::String& whyNot,
                                  exportfile::Policy mode = exportfile::Policy::createNew)
    {
        whyNot.clear();
        if (pat.count <= 0)
        {
            whyNot = "the pattern is empty";
            return false;
        }

        juce::MemoryOutputStream bytes;
        if (writePatternMidiStream (pat, bytes, 0, &whyNot)
            && exportfile::writeBytes (out, bytes.getData(), bytes.getDataSize(), mode))
            return true;
        if (whyNot.isEmpty()) whyNot = "could not write " + out.getFullPathName();
        return false;
    }

    inline juce::File patternMidiFile (juce::File dir)
    {
        const auto stem = "pattern_" + juce::Time::getCurrentTime().formatted ("%Y%m%d-%H%M%S");
        return dir.getNonexistentChildFile (stem, ".mid", false);
    }

    // A drag and a Bridge export can both receive the same suggested name.
    // Never replace a previous export. Retry only a genuine name collision.
    inline juce::File exportPatternMidi (const NotePattern& pat, const juce::File& dir, juce::String& whyNot)
    {
        for (int i = 0; i < 8; ++i)
        {
            auto out = patternMidiFile (dir);
            if (writePatternMidi (pat, out, whyNot)) return out;
            if (! out.exists()) break;
        }
        return {};
    }

    inline bool saveSelectedMidi (const NotePattern& pat, juce::File& selected, juce::String& whyNot,
                                  exportfile::Policy mode = exportfile::Policy::createNew)
    {
        const auto dest = exportfile::midiDestination (selected, mode);
        if (dest.file == juce::File{})
        {
            whyNot = "Choose a MIDI filename ending in .mid or .midi.";
            return false;
        }
        selected = dest.file;
        return writePatternMidi (pat, selected, whyNot, dest.mode);
    }

    class NoteSequencer
    {
    public:
        // Audio-thread cursor over the same immutable snapshot as the notes.
        // No CC is inserted in the MIDI stream: doing so would trigger learn,
        // change the physical wheel and post a message for every point.
        struct WheelCursor
        {
            static constexpr double tickSlack = 1.e-8;
            const PatternWheel* lane = nullptr;
            double start = 0, period = 0, perSample = 0;
            unsigned revision = 0;
            bool running = false, yielded = false;

            void reset() noexcept { lane = nullptr; running = yielded = false; }

            void begin (const NotePattern& pat, const juce::MidiBuffer& input,
                        double ppq, double step, unsigned rev, bool touching, bool busy) noexcept
            {
                lane = nullptr;
                // Clearing only CC1 does not release PROJECT notes. Until
                // transport stops keep tracking real takeovers, so undo
                // cannot mistake our own held note for an external one.
                if (! pat.wheel.count && ! running) return;
                if (! running)
                {
                    revision = rev;
                    yielded = busy;
                    running = true;
                }
                if (touching || rev != revision) yielded = true;
                if (yielded) return;
                // Only real input is present here. Give an incoming performance
                // the whole block, including an attack on its last sample.
                for (const auto m : input)
                {
                    if (m.numBytes < 3) continue;
                    const auto status = m.data[0] & 0xf0;
                    if ((status == 0x90 && m.data[2])
                        || (status == 0xb0 && (m.data[1] == 1 || m.data[1] == 121)))
                    {
                        yielded = true;
                        return;
                    }
                }
                if (! pat.wheel.count) return;
                period = pat.clampedLength() * NotePattern::wheelScale;
                perSample = step * PatternWheel::ppq;
                start = std::fmod (ppq, pat.patternLengthPpq()) * PatternWheel::ppq;
                if (std::isfinite (start) && perSample > 0 && std::isfinite (perSample))
                    lane = &pat.wheel;
            }

            // Chase the last point on seek. Before the first point of *each*
            // iteration use the untouched external wheel, never the last loop.
            float span (int offset, int& frames, unsigned rev) noexcept
            {
                if (! lane || revision != rev)
                {
                    if (lane) yielded = true;
                    lane = nullptr;
                    return -1.f;
                }
                double now = std::fmod (start + offset * perSample + tickSlack, period);
                if (now < 0.) now += period;
                int lo = 0, hi = lane->count;
                while (lo < hi)
                {
                    const int mid = (lo + hi) / 2;
                    if (lane->tick (mid) <= now) lo = mid + 1;
                    else hi = mid;
                }
                const double next = lo == lane->count ? period : double (lane->tick (lo));
                const double until = (next - now) / perSample;
                if (until < frames) frames = std::max (1, int (std::ceil (until)));
                return lo ? lane->value (lo - 1) / 127.f : -1.f;
            }
        };
        WheelCursor wheel;

        // Audio thread or suspended engine. Project restore can reuse voices.
        // Retire held roll keys before the next host event, without CC123.
        template <class Release>
        void retireRoll (Release&& release) noexcept
        {
            wheel.reset();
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
        // Called at a new playback boundary, after releasing the old keys.
        // A pending stop for the previous phrase must not eat tick zero.
        void beginProjectPreview() noexcept { allOffRequested_.store (false, std::memory_order_release); }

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
                      bool playing, unsigned wheelRevision = 0,
                      bool touching = false, bool busy = false, bool preview = false) noexcept
        {
            if (numSamples <= 0)
                return;

            // A stop request (or the transport stopping) must beat everything
            // else: it is the only path that guarantees a note cannot outlive
            // the gesture that ended it.
            if (allOffRequested_.exchange (false, std::memory_order_acq_rel)
                || ! playing)
            {
                wheel.reset();
                if (wasPlaying_ || pendingCount_ > 0)
                    allNotesOff (midi, 0, ! preview);
                pendingCount_ = 0;
                wasPlaying_   = false;
                lastPpq_      = ppq0;
                return;
            }

            const NotePattern* pat = takeSnapshot();
            const double patLen = pat->patternLengthPpq();

            if (patLen <= 0.0 || pat->count <= 0)
            {
                wheel.reset();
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
                    allNotesOff (midi, 0, ! preview);
                pendingCount_ = 0;
                wasPlaying_   = false;
                lastPpq_      = ppq1;
                return;
            }

            const double blockLen = ppq1 - ppq0;
            wheel.begin (*pat, midi, ppq0, blockLen / numSamples, wheelRevision, touching, busy);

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
                allNotesOff (midi, 0, ! preview);
                pendingCount_ = 0;
            }

            // A wheel point changes on the first sample at or after its
            // beat. Use that clock for both edges of a note too, even if a
            // manual takeover occurs mid-phrase. Preserve old rolls verbatim.
            const bool aligned = pat->wheel.count && blockLen > 0.;
            const double step = blockLen / numSamples;
            constexpr double slack = WheelCursor::tickSlack / PatternWheel::ppq;
            const double first = aligned && ! jumped && wheelClock_ ? lastWheelSample_ : ppq0 - slack;
            const double last = ppq1 - step + slack;
            lastWheelSample_ = last;
            wheelClock_ = aligned;
            auto sampleAt = [=] (double beat) noexcept
            {
                if (! aligned) return offsetFor (beat, ppq0, ppq1, numSamples);
                const double pos = (beat - ppq0 - slack) / step;
                if (pos <= 0.) return 0;
                if (pos >= numSamples - 1) return numSamples - 1;
                return int (std::ceil (pos));
            };

            // Release a prior note before re-triggering its pitch. Overlapping
            // notes retain the latest end through pushPending. Drain the rest
            // after scheduling so notes can start and end in the same block.
            auto release = [&] (int i)
            {
                const int off = sampleAt (pending_[i].endPpq);
                midi.addEvent (juce::MidiMessage::noteOff (1, pending_[i].pitch), off);
                pending_[i] = pending_[--pendingCount_];
            };

            // Note-ons. The pattern repeats for as long as the host rolls,
            //    so every repetition the block overlaps is walked - a block
            //    longer than the pattern catches more than one.
            const long long repFirst = (long long) std::floor ((aligned && ! jumped ? first : ppq0) / patLen);
            const long long repLast  = (long long) std::floor ((aligned ? last : ppq1) / patLen);
            for (long long rep = repFirst; rep <= repLast; ++rep)
            {
                const double base = (double) rep * patLen;
                auto attack = [&] (const Note& note, double start, double end)
                {
                    for (int k = 0; k < pendingCount_; ++k)
                        if (pending_[k].pitch == note.pitch && pending_[k].endPpq <= start)
                        {
                            release (k);
                            break;
                        }
                    midi.addEvent (juce::MidiMessage::noteOn (1, note.pitch, note.velocity), sampleAt (start));
                    pushPending (note.pitch, end);
                };

                // Locating inside a sustained chord and rolling across a
                // swung, simultaneous group must choose the same notes, in
                // the same order (including with polyphony set to one).
                auto chord = [&] (int from, int to, double at)
                {
                    const Note* chosen[128] {};
                    double ends[128];
                    for (int j = from; j < to; ++j)
                    {
                        const Note& n = pat->notes[j];
                        const double end = base + pat->noteEndPpq (n);
                        if (n.pitch < 0 || n.pitch >= 128 || end <= at) continue;
                        auto& prev = chosen[n.pitch];
                        // Published order includes swing. A later attack wins,
                        // but never shortens an earlier, overlapping sustain.
                        ends[n.pitch] = prev ? std::max (ends[n.pitch], end) : end;
                        if (! prev || pat->noteStartTicks (n) != pat->noteStartTicks (*prev)
                            || n.start > prev->start)
                            prev = &n;
                    }
                    for (int j = from; j < to; ++j)
                    {
                        // Order comes from the first occurrence at the chosen
                        // attack, even if a tied shorter note has ended.
                        const auto& n = pat->notes[j];
                        if (n.pitch < 0 || n.pitch >= 128) continue;
                        auto& voice = chosen[n.pitch];
                        if (voice && pat->noteStartTicks (n) == pat->noteStartTicks (*voice))
                        {
                            attack (*voice, at, ends[n.pitch]);
                            voice = nullptr;
                        }
                    }
                };

                int i = 0;
                if (preview && jumped && rep == repFirst && ppq0 > base)
                {
                    const double boundary = ppq0 + (aligned ? slack : 0.);
                    while (i < pat->count && base + pat->noteStartPpq (pat->notes[i]) <= boundary)
                        ++i;
                    chord (0, i, ppq0);
                }
                while (i < pat->count)
                {
                    const int from = i;
                    const Note& n = pat->notes[i++];
                    const double start = base + pat->noteStartPpq (n);
                    if (aligned ? start > last : start >= ppq1) break;
                    if (aligned ? start <= first : start < ppq0) continue;

                    if (preview && pat->swingTicks() && i < pat->count)
                    {
                        const int tick = pat->noteStartTicks (n);
                        while (i < pat->count && pat->noteStartTicks (pat->notes[i]) == tick) ++i;
                    }
                    if (i > from + 1)
                        chord (from, i, start);
                    else
                        attack (n, start, base + pat->noteEndPpq (n));
                }
            }

            for (int k = 0; k < pendingCount_; )
            {
                if (aligned ? pending_[k].endPpq <= last : pending_[k].endPpq < ppq1) release (k);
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

        void allNotesOff (juce::MidiBuffer& midi, int sample, bool includeChannel) noexcept
        {
            // Preview owns only its own notes. The legacy transport also
            // sends its historic channel-wide cleanup on seeks and stops.
            for (int i = 0; i < pendingCount_; ++i)
                midi.addEvent (juce::MidiMessage::noteOff (1, pending_[i].pitch), sample);
            if (includeChannel) midi.addEvent (juce::MidiMessage::allNotesOff (1), sample);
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
        double              lastWheelSample_ = 0.;
        bool                wheelClock_ = false;
        bool                wasPlaying_ = false;

        JUCE_DECLARE_NON_COPYABLE (NoteSequencer)
    };
}
