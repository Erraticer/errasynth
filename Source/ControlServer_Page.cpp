// Two commands that are about the editor rather than about the instrument:
// bringing a tab to the front so it can be photographed, and timing what a wave
// shape rebuild costs.
//
// Why they live together, and why here
// ------------------------------------
// Both used to sit in ControlServer_Match.cpp, next to the MATCH page's own
// command, because that was the file that happened to need them. MATCH is gone
// (tag `match-final-20261024`) and neither command was ever about it: `page`
// drives the tab bar, `shapetest` times the processor. Deleting the file would
// have taken both with it - and `page` is what every screenshot check on this
// project goes through, so losing it quietly breaks a whole verification path.
// Hence a file of their own rather than a funeral.
//
// `page` still exists for the reason it did before: the tab bar is the one part
// of this editor with no seam. Injected clicks do not reach it (measured -
// posted messages and a real click, at both the physical and the logical
// coordinate interpretation, all landed on the AI page), and "is this page
// legible" cannot be answered by reading a component tree. So the router gets
// the verb the tab bar uses internally, and the check becomes a screenshot.
//
// Threading: the service loop is its own thread and every component here lives
// on the message thread, so both directions - the calls in and the state back
// out - are marshalled through onMessageThread.

#include "ControlServer.h"
#include "ControlServerInternal.h"
#include "PluginProcessor.h"

#include "ui/ErraSynthEditor.h"      // the editor that owns the pages
#include "ui/TranscribePage.h"       // `page file=` hands a file to this one

using namespace errasynth_control;


juce::String ControlServer::handlePage (const Json& request, const Json& envelope)
{
    const std::string cmd = request.value ("cmd", std::string());

    // ---- what a wave shape rebuild costs -----------------------------------
    //  Rides here because it exists for one question: if moving a wave
    //  modifier's keyframe and rebuilding slot 0 costs more than the 36 ms a
    //  candidate render costs, then waveform shape cannot be a gene searched the
    //  way the 13 continuous parameters are, and the architecture changes before
    //  the gene list does. It needs no editor: it times the creator, not a page.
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

    if (cmd != "page")
        return {};

    // ---- bring a page to the front, so it can be photographed ---------------
    const std::string name = request.value ("name", std::string());

    if (name.empty())
        return fail ("`page` needs `name`: the label on the tab, e.g. \"SAMPLE\"");

    bool moved = false;
    juce::String inFront;
    juce::StringArray known;

    //  Optional: hand a file to the page that just came forward. Only TRANSCRIBE
    //  takes one today, and it is here rather than in a command of its own
    //  because it is the same question `snapshot` asks - "what does this page
    //  look like" - for a page whose empty state is the least interesting thing
    //  about it. Without it the loaded state has no testable entry point at all:
    //  injected clicks do not reach this editor (measured, see the banner above)
    //  and a native file dialog cannot be driven from a check.
    const std::string loadPath = request.value ("file", std::string());
    bool fileHanded = false;

    if (! onMessageThread ([&] {
            if (auto* editor = dynamic_cast<ErraSynthEditor*> (processor.getActiveEditor()))
            {
                editor->showPage (juce::String (name));

                //  What the strip actually did, not what was asked for. showPage
                //  is a silent no-op on a name that does not exist, so a caller
                //  that trusted its own request would photograph the page it was
                //  already on and report a pass. Measured: "page MATCH" answered
                //  ok and returned an image of TRANSCRIBE - the old tab's name,
                //  still in a harness, would have been taken as proof it exists.
                inFront = editor->currentPageName();
                known   = editor->pageNames();
                moved   = true;

                if (! loadPath.empty())
                    if (auto* page = dynamic_cast<osui::TranscribePage*> (editor->currentPage()))
                    {
                        fileHanded = page->loadFile (juce::File (juce::String (loadPath)));
                    }
            }
        }))
        return fail ("the editor did not answer in time");

    if (! moved)
        return fail ("no editor window: there are no pages without one");

    if (! inFront.equalsIgnoreCase (juce::String (name)))
        return fail ("no page named '" + juce::String (name) + "'; the strip holds: "
                     + known.joinIntoString (", ") + " (in front now: " + inFront + ")");

    //  `snapshot` renders the *current* page component, whatever it is. It used
    //  to name the match page, which made the command only half general: the
    //  thing being photographed is "the page the router just brought forward",
    //  and that is exactly what the tab bar holds.
    //
    //  Rendering the component rather than the window is not a preference. This
    //  build draws at the desktop scale into a window sized in logical pixels -
    //  measured: a 1060x567 page draws at 1590x850 into a 1062x729 window - so a
    //  screenshot of the window shows the left two thirds of every page and the
    //  right column is never drawn at all. That is the whole editor's behaviour,
    //  so the only way to see whether a page is laid out sensibly is to ask the
    //  component to draw itself.
    const std::string snapshot = request.value ("snapshot", std::string());

    if (! snapshot.empty())
    {
        juce::String written;
        juce::String why;

        //  Checked before the editor is asked to draw: a snapshot of a page the
        //  caller may not save is wasted work, and the refusal names the path it
        //  refused rather than a renderer that "could not write". A name with no
        //  extension gets one, as `export` does with its wav.
        juce::File shot = juce::File (juce::String (snapshot));
        if (shot.getFileExtension().isEmpty())
            shot = shot.withFileExtension ("png");

        if (auto problem = writePathProblem (shot); problem.isNotEmpty())
            return fail (problem, "PATH_REFUSED");

        if (! onMessageThread ([&] {
                if (auto* ed = dynamic_cast<ErraSynthEditor*> (processor.getActiveEditor()))
                {
                    if (auto* page = ed->currentPage())
                    {
                        const auto image = page->createComponentSnapshot (
                            page->getLocalBounds(), true, 1.0f);

                        const juce::File file (shot);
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
                        why = "the editor has no page in front";
                    }
                }
            }))
            return fail ("the editor did not answer in time");

        if (written.isEmpty())
            return fail (why.isEmpty() ? juce::String ("the snapshot did not happen") : why);

        Json payload = Json::object();
        payload["page"] = inFront.toStdString();     // the tab, not the request
        payload["snapshot"] = written.toStdString();
        payload["fileHanded"] = fileHanded;
        return reply (payload, envelope);
    }

    Json payload = Json::object();
    payload["page"] = inFront.toStdString();
    payload["fileHanded"] = fileHanded;
    return reply (payload, envelope);
}
