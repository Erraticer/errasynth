#pragma once

// ============================================================================
//  Facts - the one line the startup card shows under "DID YOU KNOW".
//
//  Why a file and not a string table
//  --------------------------------
//  A fact is editorial: it changes on its own schedule, it is the one piece of
//  copy in this build that is meant to be *read* rather than used, and the person
//  who wants to change it should not need a compiler. So the list is a text file
//  beside settings.json - one fact per line, `#` starts a comment - and the
//  built-in table below is only the fallback for a machine where that file has
//  never been written.
//
//  The file is seeded on first sight rather than left for the user to discover:
//  a feature nobody can find is a feature that does not exist, and "the file that
//  is there" is the difference between "you can edit this" and "there is a file
//  somewhere, apparently". Deleting a line you do not want is the documented way
//  to edit it; deleting the file itself just brings the seeded copy back.
//
//  Nothing here is compiled into the preset or the document: a fact is about the
//  product, not about the patch.
// ============================================================================

#include <juce_core/juce_core.h>

#include "UiSettings.h"

namespace osui
{
namespace facts
{
    inline juce::File file() { return UiSettings::folder().getChildFile ("facts.txt"); }

    /** What a machine with no facts.txt shows.

        Every line here is true of this build as it ships - no roadmap, no
        maybe - because a card that says something untrue is worse than no card
        at all. Keep them to about two lines at the card's width; a longer one is
        clipped rather than shrunk (see StartupCard::paint).
    */
    inline juce::StringArray builtIn()
    {
        return juce::StringArray {
            "852 controls, every one of them addressable by name over the control port "
            "- a whole patch can be built without touching the window.",
            "Serum 1 and Serum 2 presets import because both containers are unencrypted. "
            "The parameter mapping comes from the open-source serum2vital project.",
            "The wavetable format is .errawt: a container of frames. The browser still "
            "reads the .vitaltable and .wav tables it always did.",
            "The window is 1060 x 701 logical pixels, drawn in five steps from 75% to 200%. "
            "The whole layout scales as one picture, so nothing drifts.",
            "There is no series/parallel switch on the filters. Routing is the matrix's "
            "job, and a second way to say where a filter sits would be a second answer.",
            "The keyboard at the bottom plays through the engine, not through the host - "
            "which is why it works in a host that has no keyboard of its own.",
            "The desktop mascot can be Bobo or Pip. Both are pictures on disk, so a third "
            "character is a folder, not a release.",
            "Glide is off by default (portamento time -10). With force off it slides only "
            "while the first key is held down.",
            "The AI page may press the keyboard only if you allow it. The switch is in "
            "SETTINGS, and measure still works with it off - it plays nothing.",
            "This build ships for Windows. macOS is built but not published, and Linux is "
            "untested - so the only claim being made is the one that was measured.",
            "The control port accepts three spellings of every parameter name, and refuses "
            "an unknown one with a 'did you mean' rather than silence.",
            "The wheel steps 1% on a continuous knob and one detent on an integer one - "
            "which is why TRANSPOSE moves instead of being rounded back where it started.",
            "Standalone does not open a MIDI input on its own. Pick one in SETTINGS; a host "
            "that scans the plugin never opens a device either.",
            "MPE bends +/-48 semitones; without it the range is +/-2. The switch is on the "
            "SYSTEM card and the range knob is on TUNING - two cards on purpose.",
            "A failed import briefly lights FAILED or PARTIAL beside the undo arrows. Click "
            "it to see exactly which sample the preset asked for.",
            "The Serum mapping comes from the open-source serum2vital project (GPLv3). No "
            "Xfer code is used, and the container format is documented, not encrypted."
        };
    }

    /** Which line `pick` chose, so the card can number it: "03 / 16" makes a
        single fact read as one of a set rather than as a random sentence, and it
        gives a reader a way to say "number nine is wrong". */
    inline int pickIndex (const juce::StringArray& lines, juce::Random& rng)
    {
        return lines.isEmpty() ? -1 : rng.nextInt (lines.size());
    }

    /** The lines of the file, comments and blanks dropped; the built-in table if
        the file is missing or has nothing left in it.

        Read every time rather than cached: the file is three kilobytes, it is
        read once per editor construction at most, and "I edited it and nothing
        happened until I restarted the host" is the kind of surprise a cache buys.
    */
    inline juce::StringArray load()
    {
        const auto f = file();
        if (! f.existsAsFile())
            return builtIn();

        juce::StringArray out;
        for (const auto& raw : juce::StringArray::fromLines (f.loadFileAsString()))
        {
            const auto line = raw.trim();
            if (line.isEmpty() || line.startsWithChar ('#'))
                continue;
            out.add (line);
        }

        return out.isEmpty() ? builtIn() : out;
    }

    /** Writes the starter file if there is none. Never overwrites.

        A best-effort write, like everything else that touches the profile
        directory: a read-only profile is a real thing, and it costs nothing to
        carry on with the built-in table.
    */
    inline void ensureFile()
    {
        const auto f = file();
        if (f.existsAsFile())
            return;

        juce::String text;
        text << "# One fact per line. The startup card shows one of these, picked at random.\n"
             << "# '#' starts a comment. Delete a line you do not want; add your own.\n"
             << "\n";

        for (const auto& line : builtIn())
            text << line << "\n";

        f.getParentDirectory().createDirectory();
        f.replaceWithText (text);
    }

    /** One line from the list, chosen per call. */
    inline juce::String pick (const juce::StringArray& lines, juce::Random& rng)
    {
        const int i = pickIndex (lines, rng);
        return i < 0 ? juce::String() : lines[i];
    }
}
}
