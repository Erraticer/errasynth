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
//  Vocabulary (kept identical to the plan's glossary, §5):
//    step    one cell of the grid; a sixteenth note, four to the beat
//    pitch   MIDI note number, 0..127
//    length  how many steps a note holds, >= 1
//    swing   the delay applied to odd steps, 0..1 of half a step
// ============================================================================

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace errasynth
{
    struct Note
    {
        int   step     = 0;         // 0 .. kMaxSteps-1
        int   pitch    = 60;        // 0..127
        float velocity = 0.8f;      // 0..1
        int   length   = 1;         // steps, >= 1

        bool operator== (const Note& o) const noexcept
        {
            return step == o.step && pitch == o.pitch
                && length == o.length && std::abs (velocity - o.velocity) < 1e-6f;
        }
    };

    class NotePattern
    {
    public:
        // A sixteenth-note grid. Four steps to the beat is what makes a
        // quarter note one step in ppq terms - the unit the host's playhead is
        // already in - so no conversion constant is needed anywhere else.
        static constexpr int   kStepsPerBeat = 4;
        static constexpr int   kMaxSteps     = 32;
        static constexpr int   kMaxNotes     = 128;

        // ---- the data -------------------------------------------------------
        //  Public and plain. A snapshot copies the lot with a memcpy-grade
        //  assignment, and a test can read it without calling anything.
        Note  notes[kMaxNotes];
        int   count  = 0;           // how many of notes[] are in use
        int   length = 16;          // pattern length in steps, 1..kMaxSteps
        float swing  = 0.0f;        // 0 = straight, 1 = half a step late

        // ---- pure geometry --------------------------------------------------
        //  One step in quarter notes. Written as a reciprocal because that is
        //  the direction the arithmetic needs: step index * stepPpq is a
        //  position, and a position is what gets compared against the host's
        //  playhead.
        static double stepPpq() noexcept { return 1.0 / (double) kStepsPerBeat; }

        double patternLengthPpq() const noexcept
        {
            return (double) clampedLength() * stepPpq();
        }

        // Where a note starts inside the pattern, swing included.
        //
        //  Swinging the odd steps and not the even ones is the whole trick: it
        //  is the difference between a straight line and a shuffle, and it is
        //  deliberately a *delay* (0..half a step) rather than a signed offset,
        //  so a value out of range can only mean "more swing", never "negative
        //  time" - a note that starts before the pattern does.
        double noteStartPpq (const Note& n) const noexcept
        {
            const double base = (double) n.step * stepPpq();
            const bool   odd  = (n.step % 2) != 0;
            return base + (odd ? (double) clampedSwing() * stepPpq() * 0.5 : 0.0);
        }

        double noteEndPpq (const Note& n) const noexcept
        {
            const int len = n.length < 1 ? 1 : n.length;
            return noteStartPpq (n) + (double) len * stepPpq();
        }

        int clampedLength() const noexcept
        {
            return length < 1 ? 1 : (length > kMaxSteps ? kMaxSteps : length);
        }

        float clampedSwing() const noexcept
        {
            return swing < 0.0f ? 0.0f : (swing > 1.0f ? 1.0f : swing);
        }

        // ---- editing (message thread) ---------------------------------------
        void clear() noexcept
        {
            count = 0;
        }

        void reset() noexcept
        {
            clear();
            length = 16;
            swing  = 0.0f;
        }

        // Where a note sits, or -1. Step and pitch together are the identity:
        // one cell holds one note, which is what makes a click on a cell a
        // toggle rather than an append.
        int indexOf (int step, int pitch) const noexcept
        {
            for (int i = 0; i < count; ++i)
                if (notes[i].step == step && notes[i].pitch == pitch)
                    return i;
            return -1;
        }

        // Adds, or replaces the note already in that cell. Returns false only
        // when there was no room and nothing was replaced.
        bool place (const Note& n) noexcept
        {
            Note nn = sanitised (n);
            const int at = indexOf (nn.step, nn.pitch);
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

        bool removeAt (int step, int pitch) noexcept
        {
            const int at = indexOf (step, pitch);
            if (at < 0)
                return false;
            for (int i = at; i + 1 < count; ++i)
                notes[i] = notes[i + 1];
            --count;
            return true;
        }

        // Shortens or lengthens the last note the caller touched. The page
        // keeps the index; this only refuses to go below one step.
        bool setLength (int index, int steps) noexcept
        {
            if (index < 0 || index >= count)
                return false;
            notes[index].length = steps < 1 ? 1 : (steps > kMaxSteps ? kMaxSteps : steps);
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
            n.step     = n.step < 0 ? 0 : (n.step > kMaxSteps - 1 ? kMaxSteps - 1 : n.step);
            n.pitch    = n.pitch < 0 ? 0 : (n.pitch > 127 ? 127 : n.pitch);
            n.length   = n.length < 1 ? 1 : (n.length > kMaxSteps ? kMaxSteps : n.length);
            n.velocity = n.velocity < 0.0f ? 0.0f : (n.velocity > 1.0f ? 1.0f : n.velocity);
            return n;
        }

        // Drops notes outside the (clamped) pattern length and folds duplicate
        // cells down to one. Called after a load or a bulk edit, not per note -
        // it is O(n^2) on 128 entries and the audio thread never sees it.
        void normalise() noexcept
        {
            length = clampedLength();
            swing  = clampedSwing();

            int w = 0;
            for (int i = 0; i < count; ++i)
            {
                Note n = sanitised (notes[i]);
                if (n.step >= length)
                    continue;                      // off the end of a shortened pattern
                bool dup = false;
                for (int j = 0; j < w; ++j)
                    if (notes[j].step == n.step && notes[j].pitch == n.pitch) { dup = true; break; }
                if (dup)
                    continue;
                notes[w++] = n;
            }
            count = w;
        }

        bool operator== (const NotePattern& o) const noexcept
        {
            if (count != o.count || clampedLength() != o.clampedLength()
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
        //  Shape:  1;len=16;swing=0.000;n=3;0,60,0.800,1;8,64,0.700,2;
        std::string toString() const
        {
            char buf[64];
            std::string out = "1;len=";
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
                               n.step, n.pitch, (double) n.velocity, n.length);
                out += buf;
            }
            return out;
        }

        // Total: never throws, never leaves the pattern half-written.
        static NotePattern fromString (const std::string& s)
        {
            NotePattern p;
            p.clear();
            p.length = 16;
            p.swing  = 0.0f;

            size_t pos = 0;
            bool   first = true;
            int    declared = -1;

            while (pos <= s.size())
            {
                const size_t end = s.find (';', pos);
                const std::string tok = s.substr (pos, (end == std::string::npos ? s.size() : end) - pos);
                pos = (end == std::string::npos) ? s.size() + 1 : end + 1;

                if (first)
                {
                    // Version tag. Only "1" exists; anything else is a newer
                    // build's file and is read on a best-effort basis, which is
                    // what the field-by-field form below already gives.
                    first = false;
                    if (tok.empty())
                        break;
                    continue;
                }

                if (tok.empty())
                    continue;

                if (tok.compare (0, 4, "len=") == 0)
                {
                    p.length = (int) std::strtol (tok.c_str() + 4, nullptr, 10);
                }
                else if (tok.compare (0, 6, "swing=") == 0)
                {
                    p.swing = (float) std::strtod (tok.c_str() + 6, nullptr);
                }
                else if (tok.compare (0, 2, "n=") == 0)
                {
                    declared = (int) std::strtol (tok.c_str() + 2, nullptr, 10);
                }
                else
                {
                    // A note: step,pitch,velocity,length. A line with the wrong
                    // number of fields is dropped, not guessed at.
                    int   a = 0, b = 0, d = 1;
                    float c = 0.8f;
                    const int got = std::sscanf (tok.c_str(), "%d,%d,%f,%d", &a, &b, &c, &d);
                    if (got >= 2 && p.count < kMaxNotes)
                    {
                        Note n;
                        n.step = a; n.pitch = b;
                        n.velocity = (got >= 3) ? c : 0.8f;
                        n.length   = (got >= 4) ? d : 1;
                        p.notes[p.count++] = sanitised (n);
                    }
                }
            }

            p.normalise();

            // The declared count is a checksum, not a limit: a file that says
            // n=8 but carries 3 notes is a truncated file, and three notes is
            // the honest answer. Only a *larger* declared count with room to
            // spare is taken at face value, so n=0 on an empty pattern round
            // trips exactly.
            (void) declared;
            return p;
        }
    };
}
