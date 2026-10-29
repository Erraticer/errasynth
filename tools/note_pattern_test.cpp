// Does a pattern long enough to hold what was just written into it survive a
// save and a reopen?
//
//     powershell -NoProfile -ExecutionPolicy Bypass -File tools\note_pattern_test.ps1
//
// erra, 2026-10-29: transcribing a 12 s clip drew 14 notes on the roll, and
// after `pattern get` -> `pattern load` there were 4. The tail was not lost by
// the transcription and not lost by the serialiser - each half was correct on
// its own, and the two disagreed about how long the pattern was:
//
//     the transcription placed notes at the material's own seconds (up to the
//     end of the clip), and left `length` at whatever it was - four bars on a
//     fresh pattern
//
//     normalise() drops every note starting at or past `length` - which is
//     deliberate, it is how the roll's length handle cuts a tail off - and
//     fromString() calls it on every load
//
// So the fix is one method, NotePattern::growToFitNotes(), called by both
// writers (the page's finishJob and the port's transcribe). What this probe
// pins down is the part that is easy to get wrong in the other direction: the
// round trip, the "only grows" rule, and the fact that the note end depends on
// swing.
//
// This is the cheapest probe in the tree: NotePattern.h has no JUCE in it on
// purpose, so the script compiles one translation unit and runs it. No build
// tree, no engine, no window, no port.
//
// 12 checks, no PASS/FAIL notion beyond "the numbers match".

#include "NotePattern.h"

#include <cstdio>
#include <string>

using errasynth::NotePattern;
using errasynth::Note;

namespace {

int checks = 0;
int failures = 0;

void check (const char* what, bool ok, const std::string& detail)
{
    ++checks;
    if (! ok)
        ++failures;
    std::printf ("%s   %s\n         %s\n", ok ? "PASS" : "FAIL", what, detail.c_str());
    std::fflush (stdout);
}

Note at (int startTicks, int pitch, int lengthTicks)
{
    Note n;
    n.start    = startTicks;
    n.pitch    = pitch;
    n.length   = lengthTicks;
    n.velocity = 0.8f;
    return n;
}

// The shape of a transcription: one note per half second, in ticks, at the
// tempo the engine was given. This is `transcribeInto`'s arithmetic, not the
// test's - seconds in, ticks out, nothing rounded to a grid.
int ticksFor (double seconds, double bpm)
{
    return (int) (seconds * bpm / 60.0 * (double) NotePattern::kPpq);
}

// A pattern holding `count` notes like the above, and - this is the whole
// question - a length that was declared rather than inferred.
NotePattern transcribed (int count, double spacingSeconds, double bpm)
{
    NotePattern p;
    p.clear();

    for (int i = 0; i < count; ++i)
    {
        const int start = ticksFor ((double) i * spacingSeconds, bpm);
        p.place (at (start, 57 + (i % 12), NotePattern::kDefaultNoteTicks));
    }
    return p;
}

std::string str (long v) { return std::to_string (v); }

} // namespace

int main()
{
    try
    {
        // --- P1. What a fresh pattern claims to be --------------------------
        {
            NotePattern p;
            check ("a fresh pattern is four bars and empty",
                   p.length == NotePattern::kDefaultSteps * NotePattern::kTicksPerStep
                       && p.count == 0,
                   "length=" + str (p.length) + " ticks ("
                       + str (NotePattern::kDefaultSteps * NotePattern::kTicksPerStep / NotePattern::kTicksPerBar)
                       + " bars), count=" + str (p.count));
        }

        // --- P2. The failure itself, kept as evidence -----------------------
        //  Not a check of the fix - a check that the probe would have caught
        //  the report. If growToFitNotes() is ever removed, P5 fails; if
        //  normalise() stops dropping, this fails and says why.
        {
            NotePattern p = transcribed (14, 0.86, 120.0);    // ~12 s
            const int lastStart = p.notes[p.count - 1].start;
            const int before = p.count;

            const int declared = p.length;

            p.normalise();                                   // what a load does

            check ("without a declared length, a long transcription is cut on load",
                   p.count < before,
                   "placed " + str (before) + " notes with length=" + str (declared)
                       + " ticks, last note starts at " + str (lastStart)
                       + "; after normalise() " + str (p.count) + " survive");
        }

        // --- P3. The fix, on the same material ------------------------------
        {
            NotePattern p = transcribed (14, 0.86, 120.0);

            int lastEnd = 0;
            for (int i = 0; i < p.count; ++i)
                lastEnd = std::max (lastEnd, p.noteEndTicks (p.notes[i]));

            const bool moved = p.growToFitNotes();
            const int after  = p.count;

            p.normalise();

            check ("growToFitNotes covers the last note's end",
                   p.length >= lastEnd,
                   "last note ends at " + str (lastEnd) + " ticks, length="
                       + str (p.length) + " ticks (moved=" + (moved ? "yes" : "no") + ")");
            check ("so nothing is dropped on load",
                   p.count == after && after == 14,
                   "14 placed, " + str (after) + " before normalise(), "
                       + str (p.count) + " after");
        }

        // --- P4. Rounded up to a step, not to a bar -------------------------
        //  Starts from a deliberately short pattern, because growToFitNotes only
        //  grows - a fresh four bars would already hold a note ending at 1024.
        {
            NotePattern p;
            p.clear();
            p.length = 100;
            p.place (at (1000, 60, 24));           // ends at 1024
            p.growToFitNotes();

            check ("the length lands on the editor's grid, not on a bar",
                   p.length == 1032 && p.length % NotePattern::kTicksPerStep == 0,
                   "1024 -> " + str (p.length) + " ticks = "
                       + str (p.length / NotePattern::kTicksPerStep)
                       + " steps (a bar would be " + str (NotePattern::kTicksPerBar) + ")");
        }

        // --- P5. The round trip, end to end ---------------------------------
        //  toString -> fromString is exactly what getStateInformation and
        //  setStateInformation do between them. This is the check the report
        //  was about: same notes, same count, same length, after a reopen.
        {
            NotePattern p = transcribed (14, 0.86, 120.0);
            p.growToFitNotes();

            const std::string blob = p.toString();
            const NotePattern back = NotePattern::fromString (blob);

            bool samePositions = back.count == p.count;
            for (int i = 0; i < back.count && samePositions; ++i)
                samePositions = back.notes[i].start == p.notes[i].start
                             && back.notes[i].pitch == p.notes[i].pitch;

            check ("14 notes in, 14 notes out",
                   back.count == 14,
                   "serialised " + str ((long) blob.size()) + " bytes, reopened with "
                       + str (back.count) + " notes");
            check ("at the same ticks and pitches",
                   samePositions,
                   "first " + str (back.notes[0].start) + "/" + str (back.notes[0].pitch)
                       + ", last " + str (back.notes[back.count - 1].start) + "/"
                       + str (back.notes[back.count - 1].pitch));
            check ("with the same length",
                   back.length == p.length,
                   "length " + str (p.length) + " -> " + str (back.length));
        }

        // --- P6. Only ever grows --------------------------------------------
        //  Shortening is how the roll's length handle cuts a tail off, on
        //  purpose (PianoRollPage calls normalise() right after). A write must
        //  not undo a user's shorten by quietly growing the pattern back.
        {
            NotePattern p;
            p.clear();
            p.length = NotePattern::kMaxTicks;
            p.place (at (100, 60, 24));

            const bool moved = p.growToFitNotes();

            check ("a pattern that is already long enough keeps its length",
                   ! moved && p.length == NotePattern::kMaxTicks,
                   "length stayed " + str (p.length) + ", moved=" + (moved ? "yes" : "no"));
        }
        {
            NotePattern p;
            p.clear();
            p.length = 600;                        // a user's short loop
            p.place (at (100, 60, 24));            // ends at 124, well inside

            p.growToFitNotes();

            check ("and a short one is not stretched to fit a note that already fits",
                   p.length == 600,
                   "length stayed " + str (p.length));
        }

        // --- P7. Empty means untouched --------------------------------------
        //  count == 0 means no note to fit, so no length to derive. Writing a
        //  length here would be inventing one, and "0 ticks" would be worse.
        {
            NotePattern p;
            p.clear();
            const int before = p.length;
            const bool moved = p.growToFitNotes();

            check ("nothing to fit leaves the length alone",
                   ! moved && p.length == before,
                   "count=0, length stayed " + str (p.length));
        }

        // --- P8. Swing moves the end, so the length follows it --------------
        //  noteEndTicks is start + swing + length. A note that starts on an odd
        //  step and swings half a step late really does sound that late, so a
        //  length that ignored swing would clip it.
        {
            NotePattern p;
            p.clear();
            p.swing = 1.0f;                        // half a step late
            p.place (at (NotePattern::kTicksPerStep, 60, 24));   // odd step: swings

            const int end   = p.noteEndTicks (p.notes[0]);
            const int naive = p.notes[0].start + p.notes[0].length;

            p.growToFitNotes();

            check ("the length accounts for swing",
                   end > naive && p.length >= end,
                   "start+length=" + str (naive) + ", with swing=" + str (end)
                       + ", length=" + str (p.length));
        }

        // --- P9. The ceiling -------------------------------------------------
        //  sanitised() clamps a start to kMaxTicks-1 and a length to kMaxTicks,
        //  so a note can end past the end of the roll. The pattern must stop at
        //  kMaxTicks rather than keep growing.
        {
            NotePattern p;
            p.clear();
            p.place (at (NotePattern::kMaxTicks - 1, 60, NotePattern::kMaxTicks));
            p.growToFitNotes();

            check ("and stops at the roll's own ceiling",
                   p.length == NotePattern::kMaxTicks,
                   "length=" + str (p.length) + " (ceiling "
                       + str (NotePattern::kMaxTicks) + ")");
        }

        // --- P10. The report's own numbers, reproduced ----------------------
        //  The whole incident in one comparison: the same fourteen notes, with
        //  and without the length being declared, through the same round trip.
        //  This is what the user saw - notes on screen, fewer notes after a
        //  reopen - and P5 is the same round trip after the fix.
        //
        //  The count that comes out here is pinned by NotePattern::kDefaultSteps
        //  (four bars on a fresh pattern), so it is deliberately computed from
        //  the constant rather than written down: the first measurement of this
        //  was made against a build whose default was two bars, and "14 in, 4
        //  out" is a number that belonged to that build, not to this one.
        {
            NotePattern p = transcribed (14, 0.86, 120.0);
            const int fresh = NotePattern::kDefaultSteps * NotePattern::kTicksPerStep;

            int past = 0;
            for (int i = 0; i < p.count; ++i)
                if (p.notes[i].start >= fresh)
                    ++past;

            const NotePattern reopened = NotePattern::fromString (p.toString());

            check ("without the fix, a reopen returns only the notes inside the old length",
                   reopened.count == 14 - past && past > 0,
                   "14 placed, " + str (past) + " start at or past the fresh "
                       + str (fresh) + " ticks (" + str (fresh / NotePattern::kTicksPerBar)
                       + " bars); reopened with " + str (reopened.count));
        }
    }
    catch (const std::exception& e)
    {
        std::printf ("\nFAIL   threw: %s\n", e.what());
        ++failures;
        ++checks;
    }

    std::printf ("\n%d checks, %d failed\n", checks, failures);
    std::printf ("RESULT: %s\n", failures == 0 ? "PASS" : "FAIL");
    return failures == 0 ? 0 : 1;
}
