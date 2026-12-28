#pragma once
// ============================================================================
//  NotePattern.h — the piano roll's data, and nothing else.
//
//  This is the file with no JUCE in it on purpose. The pattern is what the
//  page writes, what the port reads, and what the audio thread schedules - so
//  it is the one piece of the feature that can be reasoned about by hand and
//  exercised without an engine, a host or a window. Keeping it free of audio
//  headers is what makes that true; the moment a juce type appears here the
//  offline test stops being possible.
//
//  Fixed capacity, fixed layout, trivially copyable. That is not a style
//  choice: the audio thread takes the whole pattern by value (see
//  NoteSequencer.h), and a std::vector member would make that a heap
//  allocation on the audio thread - the one thing the three rules in
//  TakeRecorder.h forbid outright. kMaxNotes is a ceiling on one pattern, not
//  on how many notes a song can have; the pattern repeats.
//
//  ---------------------------------------------------------------------------
//  TICKS, NOT STEPS  (2026-10-15, the second model)
//
//  A note's position and length are *ticks*, and a tick is 1/96 of a quarter
//  note. The first cut of this file counted whole sixteenth-note steps, which
//  is the resolution a 16-step grid draws - and it was fine until the editor
//  grew the gestures that need finer than that: a note dragged off the grid,
//  a nudge, a triplet, a chord voiced a hair early. None of those can be
//  expressed in whole steps, and "round to the nearest step" is not the same
//  feature with more precision, it is a different editor.
//
//  96 is the number because it divides everything the editor offers without a
//  remainder: a step (16th) is 24, an eighth 48, a quarter 96, a bar 384, a
//  32nd 12, a 16th triplet 8, a 64th 6, a 64th triplet 4. Every snap the UI
//  exposes lands on a tick boundary, so nothing downstream ever has to round.
//  It is also 10x 960, the MIDI file resolution, so an export scales by an
//  integer (see writePatternMidi).
//
//  Vocabulary:
//    step    a grid cell the editor draws and snaps to; kTicksPerStep ticks.
//            Still the unit the toolbar and the grid lines speak.
//    tick    the data's unit. 96 to the quarter note.
//    pitch   MIDI note number, 0..127
//    length  a note's hold, in ticks, >= 1
//    swing   the delay applied to odd steps, 0..1 of half a step
//
//  Projects saved before this change carry version 1 and are in steps; the
//  parser scales them on the way in (see fromString). Nothing else has to know
//  the old model existed.
// ============================================================================

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace errasynth
{
    struct Note
    {
        int   start    = 0;         // ticks from the pattern start, 0..kMaxTicks-1
        int   pitch    = 60;        // 0..127
        float velocity = 0.8f;      // 0..1
        int   length   = 24;        // ticks, >= 1   (24 = one sixteenth)

        bool operator== (const Note& o) const noexcept
        {
            return start == o.start && pitch == o.pitch
                && length == o.length && std::abs (velocity - o.velocity) < 1e-6f;
        }
    };

    // A note's identity: where it starts and what pitch it is. The editor keeps
    // a selection as these rather than as indices into notes[], because every
    // edit re-packs that array and an index taken before an edit points at a
    // different note after it. Two notes may share a start (a chord) and two may
    // share a pitch, but not both - place() enforces that much.
    struct NoteId
    {
        int start = 0;
        int pitch = 60;

        bool operator== (const NoteId& o) const noexcept
        {
            return start == o.start && pitch == o.pitch;
        }
    };

    inline bool matches (const Note& n, const NoteId& id) noexcept
    {
        return n.start == id.start && n.pitch == id.pitch;
    }

    inline NoteId idOf (const Note& n) noexcept
    {
        NoteId id;
        id.start = n.start;
        id.pitch = n.pitch;
        return id;
    }

    // One fixed, ordered, channel-1 expression lane. Store points on the
    // export clock so intervening notes can be edited without requantising CC1.
    struct PatternWheel
    {
        static constexpr int ppq = 960, capacity = 1024;
        int count = 0;
        std::uint32_t points[capacity] {}; // high bits: tick, low seven: value

        int tick (int i) const noexcept { return int (points[i] >> 7); }
        int value (int i) const noexcept { return int (points[i] & 127u); }
        bool operator== (const PatternWheel& other) const noexcept
        {
            return count == other.count && std::equal (points, points + count, other.points);
        }
        bool add (int t, int v) noexcept
        {
            if (count >= capacity || t < 0 || t > 256 * ppq || v < 0 || v > 127
                || (count && t < tick (count - 1))) return false;
            points[count++] = (std::uint32_t (t) << 7) | std::uint32_t (v);
            return true;
        }
        bool closes (int end) const noexcept
        {
            if (! count || tick (count - 1) < end) return true;
            if (tick (count - 1) != end || tick (0) != 0) return false;
            // The end marker survives save/export. Rendering is [0,end):
            // only a matching value at tick zero can stand in for the marker.
            int first = 0;
            while (first + 1 < count && tick (first + 1) == 0) ++first;
            for (int i = count - 1; i >= 0 && tick (i) == end; --i)
                if (value (i) != value (first)) return false;
            return true;
        }
        // Bound control work even across a very short repeated loop. Equal
        // timestamps stay in source order. The last value at a sample wins.
        bool fits (int end) const noexcept
        {
            if (! count) return true;
            if (count < 0 || count > capacity || end <= 0 || ! closes (end)) return false;
            constexpr int limit = 16;
            for (int i = 0; i < count; ++i)
                if (tick ((i + limit) % count) + ((i + limit) / count) * end - tick (i) < 96)
                    return false;
            return true;
        }
        void append (std::string& out) const
        {
            if (! count) return;
            out += "cc1=" + std::to_string (count);
            for (int i = 0; i < count; ++i)
                out += "," + std::to_string (tick (i)) + ":" + std::to_string (value (i));
            out += ';';
        }
        bool read (const std::string& field)
        {
            size_t pos = 4;
            auto number = [&]() -> int
            {
                int x = 0;
                const size_t start = pos;
                while (pos < field.size() && field[pos] >= '0' && field[pos] <= '9')
                {
                    if (pos - start >= 6) return -1;
                    x = x * 10 + field[pos++] - '0';
                }
                return pos == start ? -1 : x;
            };
            const int n = number();
            if (count || n <= 0 || n > capacity) return false;
            for (int i = 0; i < n; ++i)
            {
                if (pos >= field.size() || field[pos++] != ',') return false;
                const int t = number();
                if (pos >= field.size() || field[pos++] != ':' || ! add (t, number())) return false;
            }
            return pos == field.size();
        }
    };

    class NotePattern
    {
    public:
        static constexpr int   kPpq          = 96;                    // ticks per quarter note
        static constexpr int   kBeatsPerBar  = 4;
        static constexpr int   kStepsPerBeat = 4;                     // the editor's nominal 16th grid
        static constexpr int   kTicksPerStep = kPpq / kStepsPerBeat;  // 24
        static constexpr int   kTicksPerBeat = kPpq;                  // one beat == kPpq ticks
        static constexpr int   kTicksPerBar  = kPpq * kBeatsPerBar;   // 384
        static constexpr int   kMaxSteps     = 1024;                  // nominal ceiling, in steps (64 bars)
        static constexpr int   kMaxTicks     = kMaxSteps * kTicksPerStep;  // 24576 = sixty-four bars
        static constexpr int   kMaxNotes     = 2048;                  // a chord eats several

        // What a click with no drag produces: one sixteenth.
        static constexpr int   kDefaultNoteTicks = kTicksPerStep;

        // How long a fresh pattern is: four bars. It was one bar, in four separate
        // places (the member, reset(), fromString(), and the control server's
        // default) - so one constant, and a test that every one of them reads it.
        static constexpr int   kDefaultSteps = 64;

        // ---- the data -------------------------------------------------------
        //  Public and plain. A snapshot copies the lot with a memcpy-grade
        //  assignment, and a test can read it without calling anything.
        Note  notes[kMaxNotes];
        int   count  = 0;                          // how many of notes[] are in use
        int   length = kDefaultSteps * kTicksPerStep;   // pattern length in ticks, 1..kMaxTicks
        float swing  = 0.0f;                        // 0 = straight, 1 = half a step late

        PatternWheel wheel;
        static constexpr int wheelScale = PatternWheel::ppq / kPpq;

        // ---- pure geometry --------------------------------------------------
        static double ticksToPpq (int t) noexcept
        {
            return (double) t / (double) kPpq;
        }

        static double ticksToSteps (int t) noexcept
        {
            return (double) t / (double) kTicksPerStep;
        }

        // The round trip back. Only ever fed a position the sequencer already
        // held, so the rounding here is the playhead's, not the model's.
        static int ppqToTicks (double q) noexcept
        {
            return (int) std::lround (q * (double) kPpq);
        }

        int clampedLength() const noexcept
        {
            return length < 1 ? 1 : (length > kMaxTicks ? kMaxTicks : length);
        }

        double patternLengthPpq() const noexcept
        {
            return ticksToPpq (clampedLength());
        }

        // The same length in steps, which is what the readout and the ruler
        // count in. A double because a length that is not a whole number of
        // steps is a legal pattern.
        double lengthSteps() const noexcept
        {
            return ticksToSteps (clampedLength());
        }

        int clampedBeats() const noexcept
        {
            return (clampedLength() + kPpq - 1) / kPpq;
        }

        float clampedSwing() const noexcept
        {
            return swing < 0.0f ? 0.0f : (swing > 1.0f ? 1.0f : swing);
        }

        // Swing in *ticks*, rounded once, here. Doing it in ppq doubles instead
        // would make the schedule a float and put a rounding decision in the
        // audio thread and in the .mid writer, which are the two places that
        // must not disagree. swing=1 is exactly half a step late.
        int swingTicks() const noexcept
        {
            return (int) std::lround ((double) clampedSwing() * 0.5 * (double) kTicksPerStep);
        }

        // Where a note starts inside the pattern, swing included.
        //
        //  Swinging the odd steps and not the even ones is the whole trick: it
        //  is the difference between a straight line and a shuffle, and it is
        //  deliberately a *delay* (0..half a step) rather than a signed offset,
        //  so a value out of range can only mean "more swing", never "negative
        //  time" - a note that starts before the pattern does.
        int noteStartTicks (const Note& n) const noexcept
        {
            const bool oddStep = ((n.start / kTicksPerStep) % 2) != 0;
            return n.start + (oddStep ? swingTicks() : 0);
        }

        int noteEndTicks (const Note& n) const noexcept
        {
            const int len = n.length < 1 ? 1 : n.length;
            return noteStartTicks (n) + len;
        }

        double noteStartPpq (const Note& n) const noexcept { return ticksToPpq (noteStartTicks (n)); }
        double noteEndPpq   (const Note& n) const noexcept { return ticksToPpq (noteEndTicks   (n)); }

        // ---- editing (message thread) ---------------------------------------
        void clear() noexcept
        {
            count = 0;
            wheel.count = 0;
        }

        void reset() noexcept
        {
            clear();
            length = kDefaultSteps * kTicksPerStep;
            swing  = 0.0f;
        }

        // Where a note sits, or -1. Start and pitch together are the identity:
        // one position holds one note at a given pitch, which is what makes a
        // click on a note a selection rather than an append.
        int indexOf (int startTicks, int pitch) const noexcept
        {
            for (int i = 0; i < count; ++i)
                if (notes[i].start == startTicks && notes[i].pitch == pitch)
                    return i;
            return -1;
        }

        int indexOf (const NoteId& id) const noexcept
        {
            return indexOf (id.start, id.pitch);
        }

        bool contains (const NoteId& id) const noexcept
        {
            return indexOf (id) >= 0;
        }

        // Adds, or replaces the note already at that exact spot. Returns false
        // only when there was no room and nothing was replaced.
        bool place (const Note& n) noexcept
        {
            const Note nn = sanitised (n);
            const int at = indexOf (nn.start, nn.pitch);
            if (at >= 0)
            {
                notes[at] = nn;
                return true;
            }
            if (count >= kMaxNotes)
                return false;
            notes[count++] = nn;
            return true;
        }

        bool removeAt (int startTicks, int pitch) noexcept
        {
            const int at = indexOf (startTicks, pitch);
            if (at < 0)
                return false;
            for (int i = at; i + 1 < count; ++i)
                notes[i] = notes[i + 1];
            --count;
            return true;
        }

        bool removeId (const NoteId& id) noexcept
        {
            return removeAt (id.start, id.pitch);
        }

        // Shortens or lengthens the note at `index`. Clamps, never fails on a
        // legal index: a length is not allowed to reach zero, because a note of
        // no ticks is a note nobody can see or hear and every reader downstream
        // would then have to treat it as a special case.
        bool setLength (int index, int ticks) noexcept
        {
            if (index < 0 || index >= count)
                return false;
            notes[index].length = ticks < 1 ? 1 : (ticks > kMaxTicks ? kMaxTicks : ticks);
            return true;
        }

        // Lengthens the pattern so the last note fits inside it. Returns whether
        // it moved.
        //
        //  This exists because "writing notes" and "declaring how long the pattern
        //  is" were two separate claims, and only one of them was ever made.
        //  Anything that fills the roll from outside - the transcribe page, the
        //  port's `transcribe`, a future file import - places notes at the source
        //  material's own seconds, while `length` stays at whatever it was (four
        //  bars on a fresh pattern). normalise() then drops every note starting at
        //  or past `length`, so a twelve-second transcription was drawn on screen
        //  and came back as its first four seconds after a save and a reopen. The
        //  loss happened in a different place from the write, which is why it read
        //  as a drawing bug and survived as long as it did.
        //
        //  Only ever grows. Shortening is a deliberate act (the roll's own length
        //  handle calls normalise() on purpose, to cut the tail off), so a
        //  transcription must not silently undo one.
        //
        //  Rounded up to a step rather than to a bar: a bar is a musical unit and
        //  the material is selected in seconds, so rounding to bars would invent
        //  up to three-quarters of a bar of silence that nobody asked for. A step
        //  is the editor's finest grid and the unit the length readout is in.
        bool growToFitNotes() noexcept
        {
            //  noteEndTicks, not start+length: it is the one that includes swing,
            //  and a swung note really does sound that late.
            int end = 0;
            for (int i = 0; i < count; ++i)
                end = std::max (end, noteEndTicks (notes[i]));

            const int steps = (end + kTicksPerStep - 1) / kTicksPerStep;
            const int want  = steps * kTicksPerStep < kMaxTicks ? steps * kTicksPerStep
                                                                : kMaxTicks;

            if (want <= length)
                return false;

            length = want;
            return true;
        }

        // ---- hygiene --------------------------------------------------------
        //  Everything that arrives from outside - a port command, a saved blob,
        //  a dropped file - goes through here, so a malformed value cannot park
        //  in the pattern and reappear as a stuck note later. Out-of-range
        //  pitches are clamped rather than dropped: a user who typed 128 meant
        //  the top of the keyboard, not "nothing".
        static Note sanitised (Note n) noexcept
        {
            n.start    = n.start < 0 ? 0 : (n.start > kMaxTicks - 1 ? kMaxTicks - 1 : n.start);
            n.pitch    = n.pitch < 0 ? 0 : (n.pitch > 127 ? 127 : n.pitch);
            n.length   = n.length < 1 ? 1 : (n.length > kMaxTicks ? kMaxTicks : n.length);
            n.velocity = n.velocity < 0.0f ? 0.0f : (n.velocity > 1.0f ? 1.0f : n.velocity);
            return n;
        }

        // Drops notes that start at or past the (clamped) pattern end and folds
        // duplicate positions down to one. Called after a load or a bulk edit,
        // not per note - it is O(n^2) on 256 entries and the audio thread never
        // sees it.
        void normalise() noexcept
        {
            length = clampedLength();
            swing  = clampedSwing();

            int w = 0;
            for (int i = 0; i < count; ++i)
            {
                const Note n = sanitised (notes[i]);
                if (n.start >= length)
                    continue;                      // off the end of a shortened pattern
                bool dup = false;
                for (int j = 0; j < w; ++j)
                    if (notes[j].start == n.start && notes[j].pitch == n.pitch) { dup = true; break; }
                if (dup)
                    continue;
                notes[w++] = n;
            }
            count = w;
        }

        bool operator== (const NotePattern& o) const noexcept
        {
            if (count != o.count || ! (wheel == o.wheel) || clampedLength() != o.clampedLength()
                || std::abs (clampedSwing() - o.clampedSwing()) > 1e-6f)
                return false;
            for (int i = 0; i < count; ++i)
                if (! (notes[i] == o.notes[i]))
                    return false;
            return true;
        }

        // ---- text, for the host's state blob --------------------------------
        //  One line, semicolon-separated, version-tagged. Hand-rolled rather
        //  than JSON because this is the one string the plugin writes into a
        //  project file on every save, and the parser below is small enough to
        //  be obviously total: every field has a default, an unknown field is
        //  skipped, and a truncated string yields whatever was read before it
        //  ran out. A project that fails to parse must never take the host
        //  down with it (same rule as getStateInformation).
        //
        //  Shape:  2;len=384;swing=0.000;n=3;0,60,0.800,24;96,64,0.700,48;
        //
        //  Version 1 held steps and had no `start` (its first note field was the
        //  step index). fromString() scales a v1 file up on the way in, so the
        //  only place the old model is still visible is that one conversion.
        static constexpr int kFormatVersion = 2;

        std::string toString() const
        {
            char buf[64];
            std::string out = "2;len=";
            std::snprintf (buf, sizeof buf, "%d", clampedLength());            out += buf;
            out += ";swing=";
            std::snprintf (buf, sizeof buf, "%.3f", (double) clampedSwing());  out += buf;
            out += ";n=";
            std::snprintf (buf, sizeof buf, "%d", count);                      out += buf;
            out += ';';

            for (int i = 0; i < count; ++i)
            {
                const Note n = sanitised (notes[i]);
                std::snprintf (buf, sizeof buf, "%d,%d,%.3f,%d;",
                               n.start, n.pitch, (double) n.velocity, n.length);
                out += buf;
            }
            wheel.append (out);
            return out;
        }

        // Total: never throws, never leaves the pattern half-written.
        static NotePattern fromString (const std::string& s, bool* wheelOk = nullptr)
        {
            bool ok = true;
            NotePattern p;
            p.clear();
            p.length = kDefaultSteps * kTicksPerStep;
            p.swing  = 0.0f;

            size_t pos = 0;
            bool   first = true;
            int    declared = -1;

            // Version 1 counted steps. Everything it wrote - the pattern length
            // and both of a note's positional fields - is scaled here, once, so
            // the rest of the parser only ever speaks ticks.
            int    unit = kTicksPerStep;

            while (pos <= s.size())
            {
                const size_t end = s.find (';', pos);
                const std::string tok = s.substr (pos, (end == std::string::npos ? s.size() : end) - pos);
                pos = (end == std::string::npos) ? s.size() + 1 : end + 1;

                if (first)
                {
                    // Version tag. A newer build's file is read on a best-effort
                    // basis, which is what the field-by-field form below already
                    // gives: unknown fields are skipped, missing ones default.
                    first = false;
                    if (tok.empty())
                        break;
                    const long v = std::strtol (tok.c_str(), nullptr, 10);
                    unit = (v >= 2) ? 1 : kTicksPerStep;
                    continue;
                }

                if (tok.empty())
                    continue;

                if (tok.compare (0, 4, "len=") == 0)
                {
                    p.length = (int) std::strtol (tok.c_str() + 4, nullptr, 10) * unit;
                }
                else if (tok.compare (0, 6, "swing=") == 0)
                {
                    p.swing = (float) std::strtod (tok.c_str() + 6, nullptr);
                }
                else if (tok.compare (0, 4, "cc1=") == 0)
                {
                    ok = ok && end != std::string::npos && p.wheel.read (tok);
                }
                else if (tok.compare (0, 2, "n=") == 0)
                {
                    declared = (int) std::strtol (tok.c_str() + 2, nullptr, 10);
                }
                else
                {
                    // A note: start,pitch,velocity,length (all ticks). A line with
                    // the wrong number of fields is dropped, not guessed at.
                    int   a = 0, b = 0, d = 1;
                    float c = 0.8f;
                    const int got = std::sscanf (tok.c_str(), "%d,%d,%f,%d", &a, &b, &c, &d);
                    if (got >= 2 && p.count < kMaxNotes)
                    {
                        Note n;
                        n.start    = a * unit;
                        n.pitch    = b;
                        n.velocity = (got >= 3) ? c : 0.8f;
                        n.length   = ((got >= 4) ? d : 1) * unit;
                        p.notes[p.count++] = sanitised (n);
                    }
                }
            }

            p.normalise();
            ok = ok && p.wheel.fits (p.length * wheelScale);
            if (! ok) p.wheel.count = 0;
            if (wheelOk) *wheelOk = ok;

            // The declared count is a checksum, not a limit: a file that says
            // n=8 but carries 3 notes is a truncated file, and three notes is
            // the honest answer.
            (void) declared;
            return p;
        }
    };
}
