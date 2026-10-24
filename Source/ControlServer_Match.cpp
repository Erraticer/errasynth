// Driving the MATCH page from the control port: load a file, press its button,
// read back what it says.
//
// Why this command exists
// -----------------------
// The page's whole content arrives through a gesture - drop a wav, press BUILD -
// and a page like that cannot be verified by clicking. A synthetic click that
// misses by twenty pixels is indistinguishable from a button that does nothing,
// and this machine's display scaling has already made that mistake once. The
// page was written with a seam for exactly this (setSource, describe); this is
// that command.
//
// What it does not do is decide anything. `build` without `force` is the same
// call the button's onClick makes, confirmation press and all, so a check of
// "does it still ask twice" is a check of the same code the user runs. `force`
// is the verification hook's shortcut and says so in the reply.
//
// What it no longer drives: the GROW tree. `table`, `source`, `align`, `grow`
// and `pickStrand`/`pickNode` all addressed a search that has been removed -
// answering them with "ok" would be worse than the hard error below, because a
// caller would then believe it had grown something.
//
// Threading: the service loop is its own thread and every component here lives
// on the message thread, so both directions - the calls in and the state back
// out - are marshalled through onMessageThread.

#include "ControlServer.h"
#include "ControlServerInternal.h"
#include "PluginProcessor.h"

#include "ui/ErraSynthEditor.h"      // the editor that owns the page
#include "ui/MatchPage.h"            // setSource / buildPreset / describe

using namespace errasynth_control;

juce::String ControlServer::handleMatch (const Json& request, const Json& envelope)
{
    const std::string cmd = request.value ("cmd", std::string());

    // ---- what a shape gene would cost -------------------------------------
    //  Rides with `match` because it exists for one question: if moving a wave
    //  modifier's keyframe and rebuilding slot 0 costs more than the 36 ms a
    //  candidate render costs, then waveform shape cannot be a gene searched the
    //  way the 13 continuous parameters are, and the architecture changes before
    //  the gene list does. Unlike `match` it needs no editor: it times the
    //  creator, not the page.
    if (cmd == "shapetest")
    {
        const int rounds = juce::jlimit (1, 60, request.value ("rounds", 8));
        const juce::String text = processor.probeShapeRebuild (rounds);
        const std::string raw = text.toStdString();

        if (! Json::accept (raw))
            return fail ("the shape probe did not answer with json: " + text);

        Json payload = Json::object();
        payload["timing"] = Json::parse (raw);
        return reply (payload, envelope);
    }

    if (cmd != "match" && cmd != "page")
        return {};

    // ---- bring a page to the front, so it can be photographed --------------
    //  The tab bar is the one part of this editor with no seam: injected clicks
    //  did not reach it (measured - posted messages and a real click, at both
    //  the physical and the logical coordinate interpretation, all landed on the
    //  AI page), and "is the table legible at 2048 points" cannot be answered by
    //  reading a component tree. So the router gets the verb the tab bar uses
    //  internally, and the check becomes a screenshot of the page it is checking.
    if (cmd == "page")
    {
        const std::string name = request.value ("name", std::string());

        if (name.empty())
            return fail ("`page` needs `name`: the label on the tab, e.g. \"SAMPLE\"");

        bool moved = false;

        if (! onMessageThread ([&] {
                if (auto* editor = dynamic_cast<ErraSynthEditor*> (processor.getActiveEditor()))
                {
                    editor->showPage (juce::String (name));
                    moved = true;
                }
            }))
            return fail ("the editor did not answer in time");

        if (! moved)
            return fail ("no editor window: there are no pages without one");

        //  `snapshot` renders the page itself, not the window it sits in.
        //  Needed because this build draws at the desktop scale into a window
        //  that is sized in logical pixels - measured: a 1060x567 page draws at
        //  1590x850 into a 1062x729 window, so a screenshot of the window shows
        //  the left two thirds of every page and the right column is never
        //  drawn at all. That is the whole editor's behaviour and older builds
        //  do the same, so it is not this page's bug - but it does mean the only
        //  way to see whether CONVERT / READOUT / BANDS are laid out sensibly is
        //  to ask the component to draw itself.
        const std::string snapshot = request.value ("snapshot", std::string());

        if (! snapshot.empty())
        {
            juce::String written;
            juce::String why;

            if (! onMessageThread ([&] {
                    if (auto* ed = dynamic_cast<ErraSynthEditor*> (processor.getActiveEditor()))
                    {
                        if (auto* page = ed->matchPage())
                        {
                            const auto image = page->createComponentSnapshot (
                                page->getLocalBounds(), true, 1.0f);

                            const juce::File file { juce::String (snapshot) };
                            file.getParentDirectory().createDirectory();

                            juce::FileOutputStream stream (file);

                            if (stream.openedOk())
                            {
                                juce::PNGImageFormat png;

                                if (png.writeImageToStream (image, stream))
                                    written = file.getFullPathName();
                                else
                                    why = "the png encoder refused the image";
                            }
                            else
                            {
                                why = "cannot write " + file.getFullPathName();
                            }
                        }
                        else
                        {
                            why = "the editor has no match page";
                        }
                    }
                }))
                return fail ("the editor did not answer in time");

            if (written.isEmpty())
                return fail (why.isEmpty() ? juce::String ("the snapshot did not happen") : why);

            Json payload = Json::object();
            payload["page"] = name;
            payload["snapshot"] = written.toStdString();
            return reply (payload, envelope);
        }

        Json payload = Json::object();
        payload["page"] = name;
        return reply (payload, envelope);
    }

    //  The page is the editor's, not the processor's: with no window open there
    //  is nothing to drive. Said plainly rather than answered with an empty
    //  snapshot, because "no editor" and "nothing analysed yet" would otherwise
    //  look the same to the caller.
    auto* editor = dynamic_cast<ErraSynthEditor*> (processor.getActiveEditor());

    if (editor == nullptr)
        return fail ("no editor window: the match page only exists while one is open");

    osui::MatchPage* page = nullptr;

    if (! onMessageThread ([&] { page = editor->matchPage(); }))
        return fail ("the editor did not answer in time");

    if (page == nullptr)
        return fail ("the editor has no match page yet");

    //  The removed search, named rather than ignored. A caller that still sends
    //  one of these is a caller written against the old page, and telling it so
    //  is cheaper than letting it read a snapshot that cannot contain what it
    //  asked for.
    for (const char* retired : { "table", "source", "align", "grow", "pickStrand", "pickNode" })
        if (request.count (retired))
            return fail (std::string ("`") + retired
                         + "` addressed the removed wavetable search; the page now runs the "
                           "Syntheon engine, which has no search to drive. Send `file`, `wait`, "
                           "`build` and `force` instead.");

    Json payload = Json::object();

    // ---- how the input reaches the engine ----
    //  The two repairs (leading-silence trim, tail extension) are off-by-default
    //  in the engine because they are repairs, not ports; this page turns them
    //  on for a person. `raw` is the way back, and the alignment gate needs it:
    //  with the repairs on, the same recording no longer produces the same
    //  envelope the native engine produced, and the gate is measuring exactly
    //  that. Set before `file`, because the conversion starts on load.
    if (request.count ("raw"))
    {
        const bool raw = request.value ("raw", false);

        if (! onMessageThread ([&] { page->setProductInputShaping (! raw); }))
            return fail ("the editor did not answer in time");

        payload["inputShaping"] = ! raw;
    }

    // ---- load a recording ----
    const std::string file = request.value ("file", std::string());

    if (! file.empty())
    {
        //  Braces, not parentheses: `File f (String (file))` parses as a
        //  function declaration taking a String called `file`.
        const juce::File f { juce::String (file) };

        if (! f.existsAsFile())
            return fail ("no such file: " + juce::String (file));

        //  setSource takes a path, not a File: it is the same seam the drop
        //  gesture uses, and a path is what a drop hands over.
        const juce::String path = f.getFullPathName();

        if (! onMessageThread ([&] { page->setSource (path); }))
            return fail ("the editor did not answer in time");

        payload["loaded"] = path.toStdString();
    }

    // ---- wait for the conversion, which runs on a pool thread ----
    //  A request-supplied number rather than a fixed sleep here: a build that
    //  starts before the engine lands is a build that returns immediately, and
    //  on a slower machine that looks like a random failure. 40 s is the cap
    //  because it covers the first inference in a debug build on a cold cache -
    //  CREPE over 400 frames is the slow part - and anything past that is a file
    //  nobody meant to hand over.
    const double waitSeconds = juce::jlimit (0.0, 40.0, request.value ("wait", 0.0));

    if (waitSeconds > 0.0)
    {
        const auto deadline =
            juce::Time::getMillisecondCounterHiRes() + waitSeconds * 1000.0;

        for (;;)
        {
            Json snapshot;

            if (! onMessageThread ([&] { snapshot = page->describe(); }))
                return fail ("the editor did not answer in time");

            //  Stop on either answer: a finished conversion, or a finished
            //  attempt that produced no wavetable. Waiting out the full timeout
            //  on a file the engine refused would make every rejection look like
            //  a hang.
            if (snapshot.value ("analysed", false)
                || snapshot.value ("engineError", std::string()).size() > 0)
                break;

            if (juce::Time::getMillisecondCounterHiRes() >= deadline)
                break;

            juce::Thread::sleep (50);
        }
    }

    // ---- press the button ----
    if (request.value ("build", false))
    {
        //  force skips the "this will replace the loaded patch" press: it is for
        //  a verification that has already decided. Without it this is the same
        //  call the button makes, question and all.
        const bool force = request.value ("force", false);

        if (! onMessageThread ([&] { page->buildPreset (force); }))
            return fail ("the editor did not answer in time");

        payload["built"]  = true;
        payload["forced"] = force;
    }

    // ---- write the set ----
    //  The same three files SAVE writes, without its file chooser: a modal
    //  window is the one step a harness cannot take. `path` is required rather
    //  than defaulted to the library, so a verification run cannot quietly land
    //  a preset in the user's own collection - the failure mode the QUICK
    //  environment variable already exists to prevent.
    const std::string savePath = request.value ("save", std::string());

    if (! savePath.empty())
    {
        const juce::File target { juce::String (savePath) };
        bool written = false;

        if (! onMessageThread ([&] { written = page->saveBundle (target); }))
            return fail ("the editor did not answer in time");

        if (! written)
            return fail ("nothing to save: build first, or the page has no table");

        payload["saved"] = target.getFullPathName().toStdString();
    }

    // ---- what the page says now ----
    Json snapshot;

    if (! onMessageThread ([&] { snapshot = page->describe(); }))
        return fail ("the editor did not answer in time");

    payload["match"] = snapshot;
    return reply (payload, envelope);
}
