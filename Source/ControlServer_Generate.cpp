// // Sound generation, and the editor preferences.
//
// ask the configured sound-generation service for a short clip, then
// put it in the sample slot - the path both the AI page's generate
// tool and a script take, so a test exercises exactly what a user
// gets. The fetch blocks this socket thread, which is the right
// thread to block because the call is seconds long by nature and
// the caller is waiting for the answer anyway; the swap into the
// engine is marshalled to the message thread like every other
// engine mutation.
//
// settings reads (and optionally writes) settings.json - the same
// file the editor writes, so there is one copy and no way for the
// two to disagree. Reading is always allowed; writing only touches
// the keys that were actually sent.
//
// One of the control server's command families. This used to be a section of a
// single dispatch() that held every command in one 1400-line body; it now lives
// in its own translation unit, and the router in ControlServer.cpp decides when
// it is asked. The helpers it calls (resolveControlName, writeControl, ...) are
// shared through ControlServerInternal.h.

#include "ControlServer.h"
#include "ControlServerInternal.h"
#include "PluginProcessor.h"
#include "ui/UiSettings.h"           // the editor preferences (settings command)

#include "FxpImporter.h"             // the library command reads foreign presets
#include "FxpVitalConverter.h"       // .wav -> vital wavetable JSON for loads
#include "FxBridge.h"                // the generate command's HTTP worker
#include "ui/AiPage.h"               // withDurationClause: one author for the wording
#include "Serum2Importer.h"          // serum 2's fxp shell
#include "SerumTables.h"

#include "synth_parameters.h"
#include "synth_types.h"
#include "sound_engine.h"
#include "synth_gui_interface.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

using namespace errasynth_control;

juce::String ControlServer::handleGenerate (const Json& request, const Json& envelope)
{
    const std::string cmd = request.value ("cmd", std::string());

    if (cmd == "generate")
    {
        auto& prefs = osui::UiSettings::get();

        // The caller may override the connection, which is what lets a test
        // point at a stub service without writing to the user's settings file.
        // Anything not sent comes from the page's own fields.
        const bool endpointGiven = request.count ("endpoint") && request["endpoint"].is_string();
        const bool keyGiven      = request.count ("key") && request["key"].is_string();

        const juce::String endpoint = endpointGiven
                                          ? juce::String (request["endpoint"].get<std::string>())
                                          : prefs.genEndpoint();
        const juce::String model = request.count ("model") && request["model"].is_string()
                                       ? juce::String (request["model"].get<std::string>())
                                       : prefs.genModel();
        const juce::String key = keyGiven
                                     ? juce::String (request["key"].get<std::string>())
                                     : prefs.genKey();
        const juce::String prompt = juce::String (request.value ("prompt", std::string()));

        if (endpoint.trim().isEmpty())
            return fail ("no sound-generation endpoint is set (fill it in on the AI page, "
                         "or send 'endpoint' with this request)");
        if (prompt.trim().isEmpty())
            return fail ("missing 'prompt'");

        //  Where it would go, before anything is prepared. A name that came in
        //  with the request is not the user's decision, and a scheme that is not
        //  http/https is not a network request at all - see endpointProblem.
        //  This runs before the key check below, so a refused address is never
        //  told what key would have gone to it.
        if (auto why = endpointProblem (endpoint, endpointGiven); why.isNotEmpty())
            return fail (why, "ENDPOINT_REFUSED");

        //  A stored credential only ever travels to the address it was stored
        //  for. Without this, one request that names both a prompt and an
        //  endpoint posts the key from SETTINGS to a host of the caller's
        //  choosing - the caller does not even have to be able to read the key
        //  to spend it that way. Overriding both is fine: it is then the
        //  caller's own key. Same endpoint spelled out is fine too.
        if (endpointGiven && ! keyGiven && prefs.genKey().isNotEmpty()
            && endpoint != prefs.genEndpoint())
            return fail ("refusing to send the key from SETTINGS to '" + endpoint
                         + "': a stored key only goes to the endpoint configured with it. "
                           "Send key= as well, or leave endpoint out to use the configured one",
                         "BAD_ARGUMENT");

        // The ceiling. Clamped rather than refused: a model that asks for a
        // minute gets the ceiling, and the answer says the ceiling applied so
        // it can tell the user why the clip is shorter than they wanted.
        const int cap = prefs.genMaxSeconds();
        double seconds = cap;
        bool clamped = false;
        if (request.count ("seconds") && request["seconds"].is_number())
        {
            seconds = juce::jlimit (0.5, (double) cap, request["seconds"].get<double>());
            clamped = seconds < request["seconds"].get<double>();
        }

        // Where it lands. The generated-material folder inside the user's
        // content tree, so it sits beside presets and wavetables and is
        // something a backup already covers; the name is derived from the
        // prompt so a folder full of takes is still readable.
        juce::String stem = juce::File::createLegalFileName (juce::String (request.value ("name", std::string())));
        if (stem.isEmpty())
            stem = juce::File::createLegalFileName (prompt);
        if (stem.length() > 40)
            stem = stem.substring (0, 40).trim();
        if (stem.isEmpty())
            stem = "generated";
        stem += "_" + juce::String (juce::Time::currentTimeMillis() % 1000000);

        juce::File out = ErraSynthAudioProcessor::generatedAudioDir().getChildFile (stem + ".wav");
        if (request.count ("path") && request["path"].is_string())
        {
            const juce::File asked (juce::String (request["path"].get<std::string>()));
            if (asked.getFullPathName().isNotEmpty())
                out = asked.withFileExtension ("wav");
        }

        //  The default above is inside the content tree and always passes; a
        //  path from the caller has to earn it like every other write. Checked
        //  before the service is called, so a refusal costs nothing - the
        //  generation itself may be the thing being paid for.
        if (auto why = writePathProblem (out); why.isNotEmpty())
            return fail (why, "PATH_REFUSED");

        // Which dialect the endpoint speaks, from the same rule the AI page
        // uses - a URL naming Seed-Audio's host says which one it is, and a
        // second field for the same fact would be a second place to be wrong
        // about it. A caller may override it for a service whose address does
        // not give it away.
        FxBridge::Protocol protocol = FxBridge::Protocol::OpenAiAudio;
        {
            const juce::String e = endpoint;
            if (e.containsIgnoreCase ("bytedance") || e.containsIgnoreCase ("bytepluses")
                || e.containsIgnoreCase ("/api/v3/tts"))
                protocol = FxBridge::Protocol::SeedAudio;
        }
        if (request.count ("protocol") && request["protocol"].is_string())
        {
            const juce::String p = juce::String (request["protocol"].get<std::string>());
            if (p.equalsIgnoreCase ("seed-audio") || p.equalsIgnoreCase ("seedaudio"))
                protocol = FxBridge::Protocol::SeedAudio;
            else if (p.equalsIgnoreCase ("openai") || p.equalsIgnoreCase ("openai-audio"))
                protocol = FxBridge::Protocol::OpenAiAudio;
        }

        // Seed-Audio takes its length in prose, so the request carries the
        // same clause the AI page would append - literally the same function,
        // so the two paths cannot drift apart by a word. The ceil is applied
        // after the clamp above, so a script asking for 600 gets the cap in
        // the sentence as well as in the answer.
        juce::String toSend = prompt;
        if (protocol == FxBridge::Protocol::SeedAudio)
            toSend = osui::AiPage::withDurationClause (prompt, seconds);

        // The same request the AI page makes, issued the same way, so the two
        // paths cannot drift. A local bridge, held by shared_ptr because the
        // class requires it: it keeps itself alive while a request runs, which
        // is what makes abandoning it here (the 5-minute cap below) a matter of
        // letting go rather than of waiting for a socket.
        auto bridge = std::make_shared<FxBridge>();
        juce::String whyNot;
        if (! bridge->start (endpoint, model, key, toSend, seconds, out, whyNot, protocol))
            return fail (whyNot);

        // Wait for it, with the service's own generous timeout plus slack.
        const double began = juce::Time::getMillisecondCounterHiRes();
        while (! threadShouldExit() && bridge->isRunning()
               && juce::Time::getMillisecondCounterHiRes() - began < 320000.0)
            juce::Thread::sleep (50);

        if (threadShouldExit()) { bridge->cancel(); return fail ("instance closing"); }
        if (bridge->isRunning())
        {
            // Cutting the socket first is what the caller would expect from the
            // word "gave up": without it the request carries on in the
            // background until the service answers or the socket times out.
            bridge->cancel();
            return fail ("the sound-generation service did not answer within 5 minutes");
        }

        const FxBridge::Result r = bridge->takeResult();
        if (! r.ok)
        {
            // The extra fields are the point of this failure, so it goes out
            // through reply() with ok:false rather than as a collapsed error
            // string: a generation that reached the service and was refused is
            // not the same as a request that never left, and the caller can
            // only tell them apart if this says so.
            Json e;
            e["ok"] = false;
            e["error"] = r.error.toStdString();
            e["httpStatus"] = r.httpStatus;
            e["seconds"] = r.seconds;
            if (r.note.isNotEmpty())
                e["note"] = r.note.toStdString();
            return reply (e, envelope);
        }

        // Into the slot, on the message thread.
        juce::String swapError;
        {
            if (! onMessageThread ([this, &r, &stem, &swapError]
            {
                swapError = processor.loadSampleFile (r.file, stem);
            }, 30000))
                return fail ("loading the generated audio into the sample slot failed or timed out");
        }
        if (swapError.isNotEmpty())
            return fail (swapError);

        Json b;
        b["ok"] = true;
        b["generated"] = true;
        b["seconds_requested"] = seconds;
        b["seconds_clamped"] = clamped;
        b["seconds_cap"] = cap;
        b["took_seconds"] = r.seconds;
        // What the service says it made, when it says. A prose-asked duration
        // is a request and not a guarantee, so this is the field that answers
        // "did it really come back the length I asked for".
        if (r.madeSeconds > 0.0)
            b["seconds_made"] = r.madeSeconds;
        b["protocol"] = (protocol == FxBridge::Protocol::SeedAudio) ? "seed-audio" : "openai-audio";
        b["file"] = r.file.getFullPathName().toStdString();
        b["name"] = stem.toStdString();
        if (r.note.isNotEmpty())
            b["detail"] = r.note.toStdString();
        b["landed_in"] = "sample";
        b["note"] = "loaded into the sample oscillator; sample_on, sample_level and "
                    "sample_destination were set so it is audible (Filter 1 is left "
                    "as the patch had it - a closed filter folds the sample into "
                    "the raw output rather than muting it)";
        return reply (b, envelope);
    }

    if (cmd == "settings")
    {
        auto& prefs = osui::UiSettings::get();

        if (request.count ("flagImportGaps"))
        {
            const Json& v = request["flagImportGaps"];
            const bool on = v.is_boolean() ? v.get<bool>() : (v.is_number() && v.get<float>() != 0.0f);
            prefs.setFlagImportGaps (on);
        }

        // The library folders. Empty means "find it the usual way"; the tools
        // re-derive their roots per call, so a change here lands at once.
        if (request.count ("serumDir") && request["serumDir"].is_string())
            prefs.setSerumDir (juce::String (request["serumDir"].get<std::string>()));
        if (request.count ("serum2Dir") && request["serum2Dir"].is_string())
            prefs.setSerum2Dir (juce::String (request["serum2Dir"].get<std::string>()));
        if (request.count ("vitalDir") && request["vitalDir"].is_string())
            prefs.setVitalDir (juce::String (request["vitalDir"].get<std::string>()));
        // The synth's own tree, as opposed to the three libraries above. Same
        // reason it is in this file: a test can point the wavetable browser at
        // a scratch folder without typing into a text box.
        if (request.count ("contentDir") && request["contentDir"].is_string())
        {
            const juce::String want (request["contentDir"].get<std::string>());

            //  Both of these end up as write roots - `generate` lands in the
            //  content tree, everything that bakes a take lands in the generated
            //  folder - so letting the port move them would be a way around the
            //  path rule: point the root at C:\Windows and the next write is
            //  "inside a root" again. The user may still move them, from the
            //  SETTINGS page or by editing the file; this door may not.
            if (want.isNotEmpty()
                && writePathProblem (juce::File (want).getChildFile ("probe.wav")).isNotEmpty())
                return fail ("refusing to move the content folder to " + want
                             + ": it is where this server writes, and its own path rule "
                               "does not allow that location", "PATH_REFUSED");

            prefs.setContentDir (want);
        }

        // Where generated clips and baked takes land. Empty is the content
        // tree's Generated\, which is what every build before the SETTINGS row
        // existed used, so a caller that never sends this key keeps the old
        // behaviour. It is here for the same reason the row above is: a test can
        // redirect the writers without clicking into a text box.
        if (request.count ("generatedDir") && request["generatedDir"].is_string())
        {
            const juce::String want (request["generatedDir"].get<std::string>());

            // Same rule, same reason as contentDir above: this one is a write
            // root for generated clips and baked takes.
            if (want.isNotEmpty()
                && writePathProblem (juce::File (want).getChildFile ("probe.wav")).isNotEmpty())
                return fail ("refusing to move the generated folder to " + want
                             + ": it is where this server writes, and its own path rule "
                               "does not allow that location", "PATH_REFUSED");

            prefs.setGeneratedDir (want);
        }

        // The sound-generation connection. Written here as well as from the AI
        // page so a test can point the synth at a stub service without typing
        // into a text box - the same reason the library folders are settable
        // from here. The key is only ever echoed back as a length, never in
        // clear: a settings dump is a thing that gets pasted into a bug report.
        if (request.count ("genEndpoint") && request["genEndpoint"].is_string())
            prefs.setGenEndpoint (juce::String (request["genEndpoint"].get<std::string>()));
        if (request.count ("genModel") && request["genModel"].is_string())
            prefs.setGenModel (juce::String (request["genModel"].get<std::string>()));
        if (request.count ("genKey") && request["genKey"].is_string())
            prefs.setGenKey (juce::String (request["genKey"].get<std::string>()));
        if (request.count ("genMaxSeconds") && request["genMaxSeconds"].is_number())
            prefs.setGenMaxSeconds (request["genMaxSeconds"].get<int>());

        // Whether the AI page shows its two connection rows. It is a display
        // choice rather than a connection, but it lives in the same file, and
        // exposing it here is what lets the fold be tested without a click.
        if (request.count ("aiSettingsOpen"))
        {
            const Json& v = request["aiSettingsOpen"];
            const bool on = v.is_boolean() ? v.get<bool>() : (v.is_number() && v.get<float>() != 0.0f);
            prefs.setAiSettingsOpen (on);
        }

        // The skin. It is a preference like the rest of them rather than an
        // engine control, which is why it is here and not on a page of its own:
        // the whole of its effect is visible at once, and until now nothing but
        // the skin designer could reach it.
        if (request.count ("themeName") && request["themeName"].is_string())
            prefs.setThemeName (juce::String (request["themeName"].get<std::string>()));

        Json b;
        b["flagImportGaps"] = prefs.flagImportGaps();
        b["serumDir"] = prefs.serumDir().toStdString();
        b["serum2Dir"] = prefs.serum2Dir().toStdString();
        b["vitalDir"] = prefs.vitalDir().toStdString();
        b["contentDir"] = prefs.contentDir().toStdString();
        //  Two answers, not one: what was typed, and where a take would actually
        //  land. The second is the resolver's opinion, which can differ from the
        //  first - a path that cannot be created falls back - and a caller that
        //  ASSERTS this command set a directory needs the "in force" one, since
        //  the typed value echoes back even when it was ignored.
        b["generatedDir"] = prefs.generatedDir().toStdString();
        b["generatedDirInUse"] = ErraSynthAudioProcessor::generatedAudioDir().getFullPathName().toStdString();
        b["genEndpoint"] = prefs.genEndpoint().toStdString();
        b["genModel"] = prefs.genModel().toStdString();
        b["genKeyLength"] = prefs.genKey().length();
        b["genConfigured"] = prefs.genEndpoint().isNotEmpty();
        b["genMaxSeconds"] = prefs.genMaxSeconds();
        b["aiSettingsOpen"] = prefs.aiSettingsOpen();
        b["themeName"] = prefs.themeName().toStdString();
        b["file"] = osui::UiSettings::file().getFullPathName().toStdString();
        return reply (b, envelope);
    }

    return {};
}
