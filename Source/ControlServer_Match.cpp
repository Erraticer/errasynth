// Driving the MATCH page from the control port: load a file, press its button,
// read back what it says.
//
// Why this command exists
// -----------------------
// The page's whole content arrives through a gesture - drop a wav, press BUILD -
// and a page like that cannot be verified by clicking. A synthetic click that
// misses by twenty pixels is indistinguishable from a button that does nothing,
// and this machine's display scaling has already made that mistake once. The
// page was written with a seam for exactly this (setSource, setAnalysis, with
// the comment "called from the control port once `match` exists"); this is that
// command.
//
// What it does not do is decide anything. `build` without `force` is the same
// call the button's onClick makes, confirmation press and all, so a check of
// "does it still ask twice" is a check of the same code the user runs. `force`
// is the verification hook's shortcut and says so in the reply.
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

    if (cmd != "match")
        return {};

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

    Json payload = Json::object();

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

    // ---- wait for the analysis, which runs on a pool thread ----
    //  A request-supplied number rather than a fixed sleep here: a build that
    //  starts before the analysis lands is a build that returns immediately, and
    //  on a slower machine that looks like a random failure. 20 s is the cap
    //  because a ten-minute take is seconds, and anything past that is a file
    //  nobody meant to hand over.
    const double waitSeconds = juce::jlimit (0.0, 20.0, request.value ("wait", 0.0));

    if (waitSeconds > 0.0)
    {
        const auto deadline =
            juce::Time::getMillisecondCounterHiRes() + waitSeconds * 1000.0;

        for (;;)
        {
            bool analysed = false;

            if (! onMessageThread ([&] { analysed = page->describe().value ("analysed", false); }))
                return fail ("the editor did not answer in time");

            if (analysed || juce::Time::getMillisecondCounterHiRes() >= deadline)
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

    // ---- which table the next GROW builds ---------------------------------
    //  `table` is the TABLE card's strip, by name: build | shapes | sample |
    //  splice | synth. It is the five-state plan rather than a bare mode,
    //  because the mode alone is inert on the sample branch (startGrow skips
    //  the table swap there) - so a caller setting only the mode would be
    //  setting nothing at all on the default source.
    //
    //  Ordered before `source` on purpose: the plan moves the source to make
    //  itself effective, so a request that names both means the source it
    //  named last. `table=sample&source=synth` is therefore "the recording's
    //  cycles, with the synth's genome" - which is a run worth being able to
    //  ask for.
    if (request.count ("table"))
    {
        const std::string which = request.value ("table", std::string());
        bool ok = false;

        if (! onMessageThread ([&] { ok = page->setTablePlanByName (juce::String (which)); }))
            return fail ("the editor did not answer in time");

        if (! ok)
            return fail ("table must be \"build\", \"shapes\", \"sample\", \"splice\" or \"synth\"");

        payload["table"] = which;
    }

    // ---- grow the field ---------------------------------------------------
    //  Same footing as `build`: this calls the button's own startGrow(), and the
    //  only difference is that it waits. A tree is 218 renders - half a minute
    //  at 0.14 s each - so a caller that came back immediately would be told
    //  "growing" and could not tell that apart from a search that never
    //  finished. The wait is capped because the caller's own timeout is longer
    //  than the longest tree this has ever grown.
    //
    //  `source` picks the oscillator every candidate is built on: "sample" (the
    //  default) grows inside the table cut from the recording, "shapes" puts the
    //  engine's own wave shapes in slot 0 first and grows against the recording
    //  instead - same thirteen genes, different table, so the pair of bestDb
    //  numbers says what the sample is buying. "synth" keeps the shapes table
    //  and swaps the genome for the synthesizer's own eighteen parameters, which
    //  is not the same experiment at all: that one asks whether a patch made of
    //  unison / phase distortion / a filter model can reach the recording.
    if (request.count ("source"))
    {
        const std::string which = request.value ("source", std::string());

        if (which != "sample" && which != "shapes" && which != "synth")
            return fail ("source must be \"sample\", \"shapes\" or \"synth\"");

        if (! onMessageThread ([&] { page->setGrowSource (juce::String (which)); }))
            return fail ("the editor did not answer in time");

        payload["source"] = which;
    }

    //  `align` is the ruler, in frames: how far a candidate may slide in time
    //  before it is compared. 0 is the strict frame-by-frame distance the search
    //  was built on; anything else is a different measurement of the same patch,
    //  not a better one, which is why `snapshot` reports both growBestDb (the
    //  ruler that ran) and growBestStrictDb (the old ruler on the same render).
    if (request.count ("align"))
    {
        const int frames = juce::jlimit (0, 25, request.value ("align", 0));

        if (! onMessageThread ([&] { page->setGrowAlign (frames); }))
            return fail ("the editor did not answer in time");

        payload["align"] = frames;
    }

    if (request.value ("grow", false))
    {
        if (! onMessageThread ([&] { page->startGrow(); }))
            return fail ("the editor did not answer in time");

        const double waitGrow = juce::jlimit (0.0, 180.0, request.value ("growWait", 120.0));
        const auto deadline = juce::Time::getMillisecondCounterHiRes() + waitGrow * 1000.0;
        bool running = true;

        while (running && juce::Time::getMillisecondCounterHiRes() < deadline)
        {
            if (! onMessageThread ([&] { running = page->describe().value ("growState", std::string())
                                                        == "running"; }))
                return fail ("the editor did not answer in time");

            if (running)
                juce::Thread::sleep (250);
        }

        payload["grew"]     = true;
        payload["timedOut"] = running;
    }

    // ---- audition one node ------------------------------------------------
    //  The click, minus the mouse. `pickStrand` / `pickNode` are the same
    //  handler a click lands in - the node is applied, the patch is re-measured,
    //  the bands and the wav move to it - so a check of "does picking a node
    //  change the sound" is a check of the path the user takes.
    if (request.count ("pickStrand") && request.count ("pickNode"))
    {
        const int strand = request.value ("pickStrand", 0);
        const int node   = request.value ("pickNode", 0);

        if (! onMessageThread ([&] { page->pickNode (strand, node); }))
            return fail ("the editor did not answer in time");

        payload["picked"] = true;
        payload["pick"] = std::to_string (strand) + ":" + std::to_string (node);
    }

    // ---- what the page says now ----
    Json snapshot;

    if (! onMessageThread ([&] { snapshot = page->describe(); }))
        return fail ("the editor did not answer in time");

    payload["match"] = snapshot;
    return reply (payload, envelope);
}
