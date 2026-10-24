#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <cmath>
#include <vector>

// ============================================================================
//  A mascot pack: a folder of PNG frames the user drew, replacing the character
//  this plugin used to draw as vectors.
//
//  docs/MASCOT_FORMAT.md is the contract; this is one reading of it. The Python
//  validator in tools/mascot/validate.py is the other, and the two are meant to
//  agree - where they disagree, the document is wrong.
//
//  One folder per character, under Documents\ErraSynth\Mascots\ :
//
//      Mascots\Default\mascot.json
//      Mascots\Default\active\00.png  01.png  ...
//      Mascots\Default\idle\00.png    01.png  ...
//
//  A state may also be one sheet image cut into cols x rows cells instead of a
//  folder of numbered frames - see loadClipFrames below and MASCOT_FORMAT.md 5.1.
//
//  Deliberately *not* under Skins\.  A skin is one file of colour data; a
//  mascot is a folder of pictures.  The library in this tree that already has
//  that shape is Modules\ (a folder, a metadata file, assets), and the scan
//  below is written the way UserModulesPage::collectFrom() already scans it.
//
//  Two states, not three.  The built-in drawing also branches on "is the
//  pointer inside the window", and that condition is deliberately not here:
//  it is the window answering the mouse, and the answer is the x it draws in
//  the corner - a UI overlay, not something the character is doing.  A third
//  state would ask every author to animate for a hover.  See MASCOT_FORMAT.md 4.
//
//  Nothing in this file knows about the engine, the editor or the theme: it is
//  files in, images out.  That is what lets the spike compile it on its own.
// ============================================================================

namespace osui
{
namespace mascot
{

//  The two conditions the character can be in.  Not invented for this format:
//  they are the two the built-in vector drawing branches on, and both are read
//  off the host's song position rather than off any playback flag the host may
//  or may not expose (ErraSynthEditor.cpp:67-84).
enum class State { idle = 0, active, numStates };

inline const char* stateName (State s)
{
    switch (s)
    {
        case State::idle:   return "idle";
        case State::active: return "active";
        default:            return "?";
    }
}

//  The name every install has, whether or not the folder is there.  Same role
//  as "Default" in the skin list: always offered, and what an absent or
//  unreadable preference reads as.  With no such folder it means the built-in
//  vector drawing - the caller decides what to do about that (see MascotBody).
inline const char* kDefaultPackName = "Default";

//  One animation: the frames, and how long they take to go round once.
struct Clip
{
    juce::Array<juce::Image> frames;
    bool   beats = true;      // loop unit: true = host beats, false = seconds
    double loop  = 1.0;       // how many of that unit one pass takes

    bool isEmpty() const { return frames.isEmpty(); }
};

struct Pack
{
    juce::String     id;        // the folder name
    juce::String     name;      // "name" from the manifest, falls back to id
    juce::Point<int> canvas;    // the logical stage the frames are drawn into
    int              scale = 1; // png pixels per logical pixel, from the png size
    Clip             clips[(int) State::numStates];
    juce::String     error;

    //  Idle is the one state a pack cannot do without: clipFor() falls back to
    //  it, so a pack with no idle has no picture for any state.
    bool isValid() const { return error.isEmpty() && ! clips[(int) State::idle].isEmpty(); }

    //  Which frame to show at a point inside the loop.  phase is 0..1, taken
    //  from the host's frac(ppq) when the transport is moving and from a
    //  free-running counter when it is not - see MascotBody::timerCallback.
    //
    //  One line, and that is the whole animation engine: no tweening, no
    //  interpolation, no per-frame timing table.  Whatever the artist drew is
    //  what plays, at whatever rate the host is running.  The engine does not
    //  move, scale or deform the picture - the jump is baked into the frames
    //  (MASCOT_FORMAT.md 8).
    int frameIndexFor (State s, double phase01) const
    {
        const auto& clip = clipFor (s);

        if (clip.isEmpty())
            return 0;

        const int n = clip.frames.size();
        return juce::jlimit (0, n - 1, (int) std::floor (phase01 * (double) n));
    }

    //  A state with no clip of its own falls back to idle.  A pack that only
    //  bothers with one animation is still a working pack: the bar for
    //  authoring should be "can you draw one picture", not "can you draw two
    //  animations".
    const Clip& clipFor (State s) const
    {
        const auto& own = clips[(int) s];
        return own.isEmpty() ? clips[(int) State::idle] : own;
    }

    //  How many seconds one pass of the idle loop takes, for the free-running
    //  phase the window uses while the transport is stopped.  An idle clip that
    //  declares beats has no length of its own - the host would have to be
    //  running for there to be a beat - so it gets the built-in 2.6 s, which is
    //  the period today's vector breath runs at (ErraSynthEditor.cpp:83).
    double idleLoopSeconds() const
    {
        const auto& c = clips[(int) State::idle];
        return c.beats ? 2.6 : juce::jmax (0.05, c.loop);
    }
};

//  All the PNGs in a folder, in frame order.
//
//  The name before the extension has to be all digits - 00.png, 1.png and
//  007.png all work, and zero padding is a convention rather than a requirement,
//  because sorting is done on the number and not on the text ("10.png" sorts
//  before "2.png" as text, and that would have played the loop out of order).
//
//  Anything else in the folder is ignored rather than fatal: a folder with a
//  reference.png or a .DS_Store in it is a normal folder, not a broken pack.
inline juce::Array<juce::File> framesInFolder (const juce::File& dir)
{
    juce::Array<juce::File> out;

    if (! dir.isDirectory())
        return out;

    struct Keyed { int key; juce::File file; };
    std::vector<Keyed> keyed;

    for (const auto& entry : juce::RangedDirectoryIterator (
                                 dir, false, "*.png", juce::File::findFiles))
    {
        const auto f    = entry.getFile();
        const auto stem = f.getFileNameWithoutExtension();

        if (stem.isEmpty() || ! stem.containsOnly ("0123456789"))
            continue;                     // ignored, not an error

        keyed.push_back ({ stem.getIntValue(), f });
    }

    std::sort (keyed.begin(), keyed.end(),
               [] (const Keyed& a, const Keyed& b) { return a.key < b.key; });

    for (const auto& k : keyed)
        out.add (k.file);

    return out;
}

//  One state's frames, from whichever of the two layouts the manifest asked
//  for.  They are the same thing once read:
//
//      "active": { "dir": "active" }                        -> frames/
//      "active": { "source": "sheet", "file": "active.png",
//                  "cols": 8, "rows": 1 }                   -> one sheet
//
//  A sheet is cut in reading order - left to right, then top to bottom - and
//  every cell has to be the same size and a whole multiple of the canvas, which
//  is the same rule the frame folders are held to.  That is what makes the two
//  layouts interchangeable rather than merely similar.
//
//  No "source" means "frames", so every pack written before sheets existed
//  keeps loading unchanged and the manifest version does not move.
inline bool loadClipFrames (const juce::File& folder, const juce::var& spec,
                            State s, Pack& out)
{
    auto& clip = out.clips[(int) s];
    const auto source = spec.getProperty ("source", "frames").toString();

    if (source == "frames")
    {
        const auto dirName = spec.getProperty ("dir", stateName (s)).toString();
        const auto files   = framesInFolder (folder.getChildFile (dirName));

        if (files.isEmpty())
        {
            //  A state folder that exists but holds nothing usable is worth
            //  saying out loud even though it is survivable: it is the shape of
            //  "I named my frames frame_01.png" and it looks like the feature
            //  being broken rather than the naming.
            out.error = juce::String ("state ") + stateName (s) + ": no usable frames in " + dirName;
            return false;
        }

        juce::Point<int> pixelSize;

        for (const auto& f : files)
        {
            const auto img = juce::ImageFileFormat::loadFrom (f);

            if (! img.isValid())
            {
                out.error = "cannot decode " + f.getFileName();
                return false;
            }

            if (clip.isEmpty())
            {
                pixelSize = { img.getWidth(), img.getHeight() };

                if (pixelSize.x % out.canvas.x != 0 || pixelSize.y % out.canvas.y != 0)
                {
                    out.error = f.getFileName() + " is " + juce::String (pixelSize.x)
                                    + "x" + juce::String (pixelSize.y)
                                    + ", not a whole multiple of the canvas";
                    return false;
                }

                const int sx = pixelSize.x / out.canvas.x;
                const int sy = pixelSize.y / out.canvas.y;

                if (sx != sy)
                {
                    out.error = "frame scale is not square";
                    return false;
                }

                out.scale = sx;
            }
            else if (img.getWidth() != pixelSize.x || img.getHeight() != pixelSize.y)
            {
                out.error = "frames differ in size at " + f.getFileName();
                return false;
            }

            clip.frames.add (img);
        }

        return true;
    }

    if (source != "sheet")
    {
        //  Not silently treated as frames: a typo in "source" would otherwise
        //  read the default folder and look like the sheet was ignored.
        out.error = juce::String ("state ") + stateName (s)
                      + ": source is not \"frames\" or \"sheet\": " + source;
        return false;
    }

    const auto fileName = spec.getProperty ("file", {}).toString();
    const auto colsVar  = spec.getProperty ("cols", {});
    const auto rowsVar  = spec.getProperty ("rows", {});

    if (fileName.isEmpty())
    {
        out.error = juce::String ("state ") + stateName (s) + ": a sheet needs a file";
        return false;
    }

    //  isInt() rather than a plain (int) cast, in both directions: a JSON `true`
    //  casts to 1 as happily as a real 1 does, so "cols": true would read as a
    //  1-wide sheet and only fail later with a confusing geometry error; and a
    //  double (8.0) is not the positive integer the format asks for either.
    //  validate.py rejects both, and the two readings are meant to agree -
    //  MASCOT_FORMAT.md 5.1 is the referee.
    if (! colsVar.isInt() || ! rowsVar.isInt()
        || (int) colsVar <= 0 || (int) rowsVar <= 0)
    {
        out.error = juce::String ("state ") + stateName (s)
                      + ": cols and rows must both be positive integers, got "
                      + juce::JSON::toString (colsVar) + " and "
                      + juce::JSON::toString (rowsVar);
        return false;
    }

    const int cols = (int) colsVar;
    const int rows = (int) rowsVar;

    const auto file = folder.getChildFile (fileName);
    const auto sheet = juce::ImageFileFormat::loadFrom (file);

    if (! sheet.isValid())
    {
        //  Covers both "the file is not there" and "it is not a PNG" - the fix
        //  is the same one either way, and the name is what the author needs.
        out.error = "cannot decode " + fileName;
        return false;
    }

    const int sw = sheet.getWidth();
    const int sh = sheet.getHeight();

    if (sw % cols != 0 || sh % rows != 0)
    {
        out.error = fileName + " is " + juce::String (sw) + "x" + juce::String (sh)
                      + ", which does not split into " + juce::String (cols)
                      + "x" + juce::String (rows) + " equal cells";
        return false;
    }

    const int cw = sw / cols;
    const int ch = sh / rows;

    if (cw % out.canvas.x != 0 || ch % out.canvas.y != 0)
    {
        out.error = fileName + " is " + juce::String (sw) + "x" + juce::String (sh)
                      + ", so a cell is " + juce::String (cw) + "x" + juce::String (ch)
                      + ", not a whole multiple of the canvas";
        return false;
    }

    const int sx = cw / out.canvas.x;
    const int sy = ch / out.canvas.y;

    if (sx != sy)
    {
        out.error = fileName + ": a cell of " + juce::String (cw) + "x" + juce::String (ch)
                      + " is " + juce::String (sx) + "x by " + juce::String (sy)
                      + "y on the canvas, which is not square";
        return false;
    }

    out.scale = sx;

    for (int r = 0; r < rows; ++r)
        for (int c = 0; c < cols; ++c)
            clip.frames.add (sheet.getClippedImage ({ c * cw, r * ch, cw, ch }));

    return true;
}

//  Loads one pack folder.  Returns false and fills Pack::error on the first
//  thing that would make the pack not work; a pack with no usable frames at all
//  is a failure, a pack missing the optional state is not.
//
//  The failures are reported rather than swallowed because each one has a
//  distinct fix the author can act on ("no mascot.json" vs "frames differ in
//  size"), and a pack that silently does not appear is the one outcome that
//  teaches nobody anything.
inline bool loadPack (const juce::File& folder, Pack& out)
{
    out = Pack();
    out.id = folder.getFileName();
    out.error.clear();

    if (! folder.isDirectory())
    {
        out.error = "not a folder";
        return false;
    }

    const auto manifest = folder.getChildFile ("mascot.json");

    if (! manifest.existsAsFile())
    {
        out.error = "no mascot.json";
        return false;
    }

    const auto root = juce::JSON::parse (manifest);

    if (! root.isObject())
    {
        out.error = "mascot.json is not an object";
        return false;
    }

    if (root.getProperty ("format", {}).toString() != "erramascot")
    {
        out.error = "format is not \"erramascot\"";
        return false;
    }

    if ((int) root.getProperty ("version", 0) != 1)
    {
        out.error = "version is not 1";
        return false;
    }

    const auto canvasVar = root.getProperty ("canvas", {});

    if (! canvasVar.isArray() || canvasVar.size() != 2)
    {
        out.error = "canvas is not [w, h]";
        return false;
    }

    out.canvas = { (int) canvasVar[0], (int) canvasVar[1] };

    if (out.canvas.x <= 0 || out.canvas.y <= 0)
    {
        out.error = "canvas has a non-positive side";
        return false;
    }

    out.name = root.getProperty ("name", out.id).toString();

    const auto statesVar = root.getProperty ("states", {});

    if (! statesVar.isObject())
    {
        out.error = "states is missing";
        return false;
    }

    for (int i = 0; i < (int) State::numStates; ++i)
    {
        const auto s = (State) i;
        const auto spec = statesVar.getProperty (stateName (s), {});

        if (! spec.isObject())
        {
            //  Only idle is required, and that is checked by isValid() at the
            //  end rather than here: an absent active is a legal pack.
            continue;
        }

        if (! loadClipFrames (folder, spec, s, out))
            return false;

        auto& clip = out.clips[i];

        if (const auto loopVar = spec.getProperty ("loop", {}); loopVar.isObject())
        {
            const auto unit = loopVar.getProperty ("unit", "beats").toString();
            clip.beats = (unit == "beats");
            clip.loop  = (double) loopVar.getProperty ("value", 1.0);
        }
    }

    if (! out.isValid())
    {
        if (out.error.isEmpty())
            out.error = "no usable idle frames";
        return false;
    }

    return true;
}

//  Every folder under the Mascots root, sorted by name.
inline juce::Array<juce::File> listPackFolders (const juce::File& root)
{
    juce::Array<juce::File> out;

    if (! root.isDirectory())
        return out;

    for (const auto& entry : juce::RangedDirectoryIterator (
                                 root, false, "*", juce::File::findDirectories))
        out.add (entry.getFile());

    std::sort (out.begin(), out.end(),
               [] (const juce::File& a, const juce::File& b)
               { return a.getFileName().compareIgnoreCase (b.getFileName()) < 0; });

    return out;
}

//  What the Character menu lists: the default first, then whatever is on disk,
//  alphabetically, each name once.
//
//  The default is listed even when its folder is not there, because it always
//  applies - as the built-in vector drawing.  That is the same rule
//  ostheme::listSkins() uses for its "Default", and for the same reason: the
//  menu should not lose an entry because a folder was deleted.  A folder
//  actually called Default just *is* the default, so it does not appear twice.
inline juce::StringArray packNames (const juce::File& root)
{
    juce::StringArray out;
    out.add (kDefaultPackName);

    juce::StringArray found;

    for (const auto& f : listPackFolders (root))
        found.add (f.getFileName());

    found.sort (true);

    for (const auto& f : found)
        if (! f.equalsIgnoreCase (kDefaultPackName))
            out.add (f);

    return out;
}

} // namespace mascot
} // namespace osui
