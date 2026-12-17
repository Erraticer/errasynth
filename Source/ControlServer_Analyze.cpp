// // The analysis render.
//
//   analyze/render answer with measurements of the patch as it sounds right now:
//   level, crest, zero crossings, attack, spectrum and a short fingerprint, all
//   from one offline render of a single note.
//
//   They were refused for a while. The refusal existed because the render loop
//   ran on the message thread, so the UI froze for as long as the render lasted,
//   and the buffer had to come from somewhere that did not depend on the editor.
//   The fix is not a worker thread of its own: this handler already runs off the
//   message thread - the socket thread for an external client, the AI page's own
//   worker thread for a tool call, because dispatchLocal() dispatches on the
//   caller's thread. So the render simply runs here, on whatever thread asked.
//
//   What is left of the old hazard is the pause: analyseLoadedPreset() suspends
//   processing and takes the callback lock for the length of the render, so the
//   host's audio thread blocks and the user hears a gap. Rendering 1.5 s of audio
//   offline costs tens of milliseconds rather than 1.5 s, which is why this is
//   usable - but it is not free, and the guidance in the agent documents says to
//   measure once per idea rather than once per set.
//
//   `analyze/render wav=<path>` also writes the rendered audio.  Same render,
//   kept: the numbers describe a sound, and a sound is what a converter change
//   has to be judged on once the eight bands say "close enough".
//
//   `export` is that idea as a product output rather than a debugging channel:
//   one render, three files - the wav, the preset the render came from, and a
//   sidecar naming both plus the genome that found them.  It is the only command
//   in this family that writes files the user is meant to keep, which is why it
//   is also the only one that refuses to overwrite without being told.
//
//   `preset action=scan` is NOT here: it is handlePreset's, and it does not
//   render - it imports patches and diffs their parameters. Its position in the
//   router is unrelated to this file.
//
// One of the control server's command families; see ControlServer.cpp for the
// router and for why this one has to sit where it does.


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

#include "Audio/AnalysisSnapshot.h"
#include "usermod/wasm_module_chain.h"
#include "Audio/NoteReport.h"
#include <mutex>

using namespace errasynth_control;

namespace
{
    // One bounded cache per loaded plugin binary. Never share mutable synth
    // state across instance identities. No audio callback takes this mutex.
    struct OfflineCache
    {
        std::mutex mutex;
        std::unique_ptr<erra_analysis::OfflineEngine> engine;
        juce::String owner;
        erra_analysis::AnalysisSnapshot::Tables tables;
        void clear()
        {
            engine.reset();
            tables = {};
            bankVersion = -1;
            owner.clear();
        }
        int rate = 0, bankVersion = -1;
        double lastUse = 0;
    };
    OfflineCache cache;
}

void ControlServer::expireOfflineEngine (bool closing)
{
    std::unique_lock<std::mutex> lease (cache.mutex, std::try_to_lock);
    if (! lease || cache.owner.isEmpty()) return;
    if (closing ? cache.owner == instanceId()
                : juce::Time::getMillisecondCounterHiRes() - cache.lastUse >= 15000)
        cache.clear();
}

juce::String ControlServer::handleAnalyze (const Json& request, const Json& envelope)
{
    const std::string cmd = request.value ("cmd", std::string());

    if (cmd != "analyzeIsolated" && cmd != "analyze" && cmd != "render" && cmd != "export")
        return {};

    // A `path` used to import a preset first, on the message thread. It is gone
    // on purpose: `preset load` already does that, one command per idea, and the
    // import is the only part of this that ever needed the message thread.
    if (request.count ("path"))
        return fail ("analyze measures the loaded patch; use preset_load first, "
                     "then analyze without a path");

    // Read as numbers, not as int/float: nlohmann's value<>() throws when the
    // stored type differs from the default's, and a model writing "60.0" for a
    // note should cost nothing.
    // 2 s rather than 1: measured on this machine, four identical 1 s renders
    // spread 5.8 dB of level, four identical 2 s renders spread 2.3 dB. The
    // variance is a start-of-note effect that a longer window dilutes, and a
    // measurement nobody can repeat is not a measurement.
    const double seconds  = juce::jlimit (0.05, 30.0, request.value ("seconds", 2.0));
    const int    note     = juce::jlimit (0, 127, (int) std::lround (request.value ("note", 60.0)));
    const float  velocity = (float) juce::jlimit (0.0, 1.0, request.value ("velocity", 0.8));

    if (cmd == "analyzeIsolated")
    {
       #if ERRA_FX_ONLY
        return fail ("isolated notes require the instrument");
       #else
        if (request.count ("wav") || request.count ("warpH") || request.count ("warpV")
            || request.count ("fold") || request.count ("smooth"))
            return fail ("isolated analysis measures the current instrument only");
        std::unique_lock<std::mutex> lease (cache.mutex, std::try_to_lock);
        if (! lease) return fail ("offline renderer busy", "PATCH_BUSY");

        // Retain scratch capacity only for this instance and lease.
        if (cache.owner != instanceId()) cache.clear();
        cache.owner = instanceId();
        cache.lastUse = juce::Time::getMillisecondCounterHiRes();
        erra_analysis::AnalysisSnapshot state (cache.tables);
        int excludedModules = 0;
        juce::String name;
        int rate = 0, channels = 0;
        double bpm = 0, captureMs = 0;
        if (! onMessageThread ([&] {
            const juce::ScopedTryLock guard (processor.getCallbackLock());
            if (! guard.isLocked() || processor.isSuspended()) return;
            const auto began = juce::Time::getMillisecondCounterHiRes();
            rate = juce::roundToInt (processor.getSampleRate());
            channels = processor.getTotalNumOutputChannels();
            bpm = processor.uiBpm();
            if (bpm <= 0) bpm = processor.internalBpm();
            auto& engine = processor.engine();
            name = engine.getPresetName();
            if (auto* chain = processor.getUserModuleChain()) excludedModules = chain->activeModuleCount();
            const bool same = cache.engine && cache.owner == instanceId() && cache.rate == rate;
            state.capture (engine, same ? cache.bankVersion : -1);
            captureMs = juce::Time::getMillisecondCounterHiRes() - began;
        })) return fail ("offline snapshot cancelled");
        if (! state.ready || rate <= 0 || channels < 1)
            return fail ("instrument unavailable for snapshot", "PATCH_BUSY");

        const bool reused = cache.engine && cache.owner == instanceId() && cache.rate == rate;
        try
        {
            if (! reused)
            {
                cache.engine.reset();
                cache.owner = instanceId();
                cache.rate = rate;
                cache.engine = std::make_unique<erra_analysis::OfflineEngine>();
                cache.engine->getEngine()->setSampleRate (rate);
                cache.engine->initEngine();
            }
            const bool sampleReused = ! state.sample;
            state.apply (*cache.engine);
            cache.bankVersion = state.bankVersion;
            cache.engine->getEngine()->setBpm ((float) bpm);
            juce::AudioBuffer<float> scratch;
            double clock = 0;
            if (! erra_analysis::renderNote (cache.engine.get(), rate, juce::roundToInt (seconds * rate),
                                            channels, note, velocity, clock, scratch))
            {
                cache.clear();
                return fail ("offline render cancelled");
            }
            auto result = erra_analysis::noteReport (scratch, rate, seconds, note, velocity);
            result["preset"] = name.toStdString();
            result["renderer"] = "isolated";
            result["engineReused"] = reused;
            result["bpm"] = bpm;
            result["captureMs"] = captureMs;
            result["includesUserRack"] = false;
            result["excludedUserModules"] = excludedModules;
            result["sampleReused"] = sampleReused;
            cache.lastUse = juce::Time::getMillisecondCounterHiRes();
            return reply (result, envelope);
        }
        catch (...)
        {
            cache.clear();
            return fail ("isolated analysis failed");
        }
       #endif
    }

    //  `wav=<path>` keeps the render that produced the measurements.  A `path`
    //  argument cannot carry this: that one means "import this preset first" and
    //  is refused above, so the dump needs a name of its own.
    //  `export` is the product end of this family, not a second render path.
    //  It writes the three files that make one match result portable - the
    //  audio, the patch, and a sidecar naming both - out of a single render.
    //  The `wav=` dump below already makes that argument for the audio; this
    //  extends it to the patch, because a wav and a preset produced by two
    //  separate calls are two chances to differ, and then the delivered pair is
    //  not the pair that was measured.
    //
    //  The patch goes out through the same message-thread marshalling as `save`,
    //  for the same reason: a save reads engine state the editor also reads.
    //  The three files are not atomic - a failure after the render leaves a wav
    //  behind - so the reply names each path and clears `ok` unless all three
    //  landed.
    if (cmd == "export")
    {
        auto pathArg = [&request] (const char* key)
        {
            if (! request.count (key) || ! request[key].is_string())
                return juce::File();

            return juce::File (juce::String (request[key].get<std::string>()).unquoted());
        };

        juce::File wavFile = pathArg ("wav");
        if (wavFile == juce::File())
            return fail ("export needs 'wav': it is the anchor the other two files are named after");

        if (wavFile.getFileExtension().isEmpty())
            wavFile = wavFile.withFileExtension ("wav");

        //  The other two default to the wav's own name: a caller that only wants
        //  the result on disk should not have to invent three paths.
        juce::File presetFile = pathArg ("preset");
        if (presetFile == juce::File())
            presetFile = wavFile.withFileExtension ("vital");

        juce::File jsonFile = pathArg ("json");
        if (jsonFile == juce::File())
            jsonFile = wavFile.getSiblingFile (wavFile.getFileNameWithoutExtension()
                                                 + ".match.json");

        //  All three before anything is rendered: a refusal here leaves no
        //  half-written set behind, and the caller learns about the path while
        //  it is still only a string.
        for (auto* f : { &wavFile, &presetFile, &jsonFile })
            if (auto why = writePathProblem (*f); why.isNotEmpty())
                return fail (why, "PATH_REFUSED");

        bool overwrite = false;
        if (request.count ("overwrite"))
        {
            const Json& v = request["overwrite"];
            overwrite = v.is_boolean() ? v.get<bool>()
                                       : (v.is_number() && v.get<float>() != 0.0f);
        }

        //  Refuse before rendering, not after: the render is the expensive half,
        //  and discovering the collision at the end throws it away.
        for (auto* f : { &wavFile, &presetFile, &jsonFile })
            if (f->existsAsFile() && ! overwrite)
                return fail ("'" + f->getFullPathName()
                             + "' already exists; pass overwrite:true to replace it");

        wavFile.getParentDirectory().createDirectory();

        const juce::String payload = processor.analyseLoadedPreset (seconds, note, velocity, wavFile);

        Json analysis;
        try
        {
            analysis = Json::parse (payload.toStdString());
        }
        catch (const std::exception& e)
        {
            return fail (juce::String ("export rendered but the analysis failed: ") + e.what());
        }

        if (! analysis.is_object() || ! analysis.value ("ok", false)) return fail ("export render or WAV write failed");
        if (! wavFile.existsAsFile())
            return fail ("export rendered but the wav was not written: "
                         + wavFile.getFullPathName());

        bool okSave = false;
        {
            if (! onMessageThread ([this, &presetFile, &okSave]
            {
                okSave = processor.savePreset (presetFile);
            }, 30000))
                return fail ("export wrote the wav but the preset save timed out: "
                             + presetFile.getFullPathName());
        }

        Json sidecar;
        sidecar["wav"]      = wavFile.getFullPathName().toStdString();
        sidecar["preset"]   = okSave ? presetFile.getFullPathName().toStdString()
                                     : std::string();
        sidecar["json"]     = jsonFile.getFullPathName().toStdString();
        sidecar["seconds"]  = seconds;
        sidecar["note"]     = note;
        sidecar["velocity"] = velocity;
        sidecar["saved"]    = okSave;

        if (processor.lastImportMessage.isNotEmpty())
            sidecar["preset_message"] = processor.lastImportMessage.toStdString();

        //  The genome travels with the result when the caller has one: it is the
        //  only part of a match that cannot be recovered from the other two
        //  files, since the preset stores parameters but not which search found
        //  them.
        if (request.count ("genome") && request["genome"].is_object())
            sidecar["genome"] = request["genome"];

        analysis["export"] = sidecar;

        //  The sidecar is written last and is the only file whose failure is
        //  reported after the other two landed - hence the explicit path in the
        //  message. Losing the sidecar is not losing the result; losing the
        //  knowledge that it exists is what this reply prevents.
        if (! jsonFile.replaceWithText (juce::String (analysis.dump (2))))
            return fail ("export wrote the wav and the preset, but the sidecar failed: "
                         + jsonFile.getFullPathName());

        if (! okSave)
            analysis["ok"] = false;

        return reply (analysis, envelope);
    }

    juce::File dump;
    if (request.count ("wav") && request["wav"].is_string())
    {
        dump = juce::File (juce::String (request["wav"].get<std::string>()).unquoted());

        if (dump.getFileExtension().isEmpty())
            dump = dump.withFileExtension ("wav");

        if (auto why = writePathProblem (dump); why.isNotEmpty())
            return fail (why, "PATH_REFUSED");
    }

    //  `warpH` / `warpV` / `fold` rebuild slot 0 out of the engine's own shapes
    //  before this render, so the measurement is of a waveform that is built
    //  from harmonics rather than played back from a recording. Absent, the
    //  table is left alone and this is the plain render it always was.
    //
    //  Rebuilt inside the render's own pause window rather than by a second
    //  command: a `table` command followed by a `render` command leaves the
    //  audio thread live in between, and a rebuild there is a table swap under
    //  a playing oscillator.
    const bool wantsShaped = request.count ("warpH") || request.count ("warpV")
                          || request.count ("fold") || request.count ("smooth");

    std::function<bool ()> prepare;

    if (wantsShaped)
    {
        const float warpH = (float) juce::jlimit (-1.0, 1.0, request.value ("warpH", 0.0));
        const float warpV = (float) juce::jlimit (-1.0, 1.0, request.value ("warpV", 0.0));
        const float fold  = (float) juce::jlimit (0.0, 3.0, request.value ("fold", 0.0));
        const bool  smooth = request.value ("smooth", 0.0) != 0.0;

        ErraSynthAudioProcessor* const target = &processor;

        prepare = [target, warpH, warpV, fold, smooth]
        {
            juce::String ignored;
            return target->installShapedTable (warpH, warpV, fold, smooth, ignored);
        };
    }

    const juce::String payload = processor.analyseLoadedPreset (seconds, note, velocity, dump,
                                                                prepare);

    Json analysis;
    try
    {
        analysis = Json::parse (payload.toStdString());
    }
    catch (const std::exception& e)
    {
        return fail (juce::String ("analysis failed: ") + e.what());
    }

    if (! analysis.is_object() || ! analysis.value ("ok", false))
        return fail ("analysis failed: the render returned no measurements");

    //  Report the dump only if it is really there.  A caller that asked for audio
    //  and got numbers back must not go on to compare against a stale file from
    //  the previous call.
    if (dump != juce::File())
    {
        if (! dump.existsAsFile())
            return fail ("analysis ran but the wav was not written: " + dump.getFullPathName());

        analysis["wav"] = dump.getFullPathName().toStdString();
    }

    return reply (analysis, envelope);
}
