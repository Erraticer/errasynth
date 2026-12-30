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

#include "Audio/WaveAudition.h"
#include "usermod/wasm_module_chain.h"
#include "Audio/NoteReport.h"
#include "Audio/AuditionWav.h"
#include "Audio/PhraseRender.h"
#include "Audio/PhraseLevels.h"
#include "Audio/RollPhrase.h"
#include "BridgeParameterEdit.h"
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

   #if ! ERRA_FX_ONLY
    // Build B as sparse changes to a captured instrument. Validate all
    // preconditions before either render. This never visits the live editor.
    struct PhraseTrial
    {
        Json changes = Json::object(), report;

        std::string route (const Json& t, const erra::ControlSnapshot& state, bool single)
        {
            if (! t.is_object() || t.size() != 5 || ! t.count ("slot")
                || ! t.at ("slot").is_number_integer() || t.at ("slot") < 1
                || t.at ("slot") > (int) state.mods.size()
                || ! t.count ("source") || ! t.count ("destination")
                || ! t.count ("fromAmount") || ! t.at ("fromAmount").is_number()
                || ! t.count ("amount") || ! t.at ("amount").is_number()
                || ! wave_design::bounded (t.at ("amount"), -1, 1)
                || ! wave_design::bounded (t.at ("fromAmount"), -1, 1))
                return "expected slot, source, destination, fromAmount and amount (-1..1)";
            const int slot = t.at ("slot").get<int>();
            const auto& link = state.mods.at (slot - 1);
            const auto prefix = "modulation_" + std::to_string (slot);
            const auto key = prefix + "_amount";
            if (link.at ("source") == "" || link.at ("source") != t.at ("source")
                || link.at ("destination") != t.at ("destination") || ! state.controls.count (key)
                || std::abs (state.controls.at (key).get<double>() - t.at ("fromAmount").get<double>()) > 1.e-6)
                return "route changed, read the current modulation slots and amounts";
            if (state.controls.value (prefix + "_bypass", 0.0) > .5)
                return "route is bypassed, choose an active assignment";
            if (changes.count (key)) return "duplicate modulation slot";
            changes[key] = t.at ("amount");
            Json shared = Json::array();
            for (const auto& other : state.mods)
                if (other.at ("source") == t.at ("source") && other.at ("destination") != t.at ("destination"))
                    shared.push_back (other.at ("destination"));
            if (single) report["sharedDestinations"] = shared;
            else report["sharedBySlot"][std::to_string (slot)] = shared;
            return {};
        }

        std::string prepare (const Json& spec, const erra::ControlSnapshot& state, bool single)
        {
            report = spec;
            if (single) return route (spec, state, true);
            if (! spec.is_object() || spec.empty()
                || spec.size() != spec.count ("parameters") + spec.count ("routes"))
                return "patchTrial expects parameters and/or routes";
            if (spec.count ("parameters"))
            {
                const auto& list = spec.at ("parameters");
                if (! list.is_array() || list.empty() || list.size() > 8)
                    return "provide 1..8 parameter changes or omit parameters";
                for (const auto& row : list)
                {
                    if (! row.is_object() || row.size() != 3 || ! row.count ("name") || ! row.at ("name").is_string()
                        || ! row.count ("from") || ! row.at ("from").is_number()
                        || ! row.count ("value") || ! row.at ("value").is_number())
                        return "use canonical name, raw number from and raw number value";
                    const auto name = row.at ("name").get<std::string>();
                    if (! state.controls.count (name)) return "unknown parameter: " + name;
                    if (changes.count (name)) return "duplicate parameter: " + name;
                    const auto* d = detailsFor (name);
                    // Explicitly exclude engine settings, switches, effect order,
                    // the USER rack and direct modulation slot edits.
                    bool allowed = false;
                    for (const char* group : {"osc_", "filter_", "env_", "lfo_", "macro_control_",
                            "chorus_", "compressor_", "delay_", "distortion_", "eq_", "flanger_",
                            "frequency_shifter_", "phaser_", "reverb_"})
                        if (name.rfind (group, 0) == 0) { allowed = true; break; }
                    if (! allowed || ! d || d->value_scale == vital::ValueDetails::kIndexed)
                        return "use continuous instrument or FX controls and edit depths via routes: " + name;
                    const double from = row.at ("from").get<double>();
                    const double to = row.at ("value").get<double>();
                    if (! std::isfinite (from) || ! std::isfinite (to) || to < d->min || to > d->max)
                        return "out of range: " + name;
                    if (std::abs (state.controls.at (name).get<double>() - from) > 1.e-6)
                        return "base value changed, read again: " + name;
                    changes[name] = (float) to;
                }
            }
            if (spec.count ("routes"))
            {
                const auto& routes = spec.at ("routes");
                if (! routes.is_array() || routes.empty() || routes.size() > 4)
                    return "provide 1..4 existing routes or omit routes";
                for (const auto& t : routes)
                    if (auto error = route (t, state, false); ! error.empty()) return error;
            }
            return {};
        }
    };
   #endif
}

struct ControlServer::PhraseReference
{
    juce::AudioBuffer<float> audio;
    Json timing;
    std::string id;
    double lufs = 0;
    float peak = 0;
};

struct ControlServer::PendingPatch
{
    PatchReview info;
    Json baseline, changes;
    juce::AudioBuffer<float> a, b;
    int rate = 0;
    double expires = 0;
    bool expired() const { return juce::Time::getMillisecondCounterHiRes() >= expires; }
};

bool ControlServer::readPatchReview (PatchReview& out)
{
    const juce::ScopedTryLock lock (patchCommandLock);
    if (! lock.isLocked()) return false;
    out = pendingPatch && ! pendingPatch->expired() ? pendingPatch->info : PatchReview{};
    return true;
}

std::uint64_t ControlServer::listenPatchReview (const juce::String& id, bool alternative)
{
    const juce::ScopedTryLock lock (patchCommandLock);
    if (! lock.isLocked() || ! pendingPatch || pendingPatch->expired() || pendingPatch->info.id != id)
        return 0;
    return processor.startWavePreview (alternative ? pendingPatch->b : pendingPatch->a, pendingPatch->rate);
}

juce::String ControlServer::resolvePatchReview (const juce::String& id, bool apply)
{
    // This is a native editor action only. Neither socket clients nor an AI
    // tool can supply a confirmation flag or edit the saved set of changes.
    if (! juce::MessageManager::existsAndIsCurrentThread()) return "Use the editor to review this change.";
    const juce::ScopedTryLock lock (patchCommandLock);
    if (! lock.isLocked()) return "Instrument busy. Try again.";
    if (! pendingPatch || pendingPatch->expired() || pendingPatch->info.id != id)
        return "This comparison is no longer available.";
    if (! apply) { pendingPatch.reset(); return {}; }
    if (processor.moduleEditBusy() || ! processor.audioPrepared() || processor.isSuspended())
        return "Finish the current edit before applying.";
    if (processor.hostClockAvailable() && processor.transportPlaying()) return "Stop host playback before applying.";
    auto& engine = processor.engine();
    const auto sources = erra_analysis::sourceIds (engine);
    erra_analysis::AnalysisSnapshot::Tables buffers;
    erra_analysis::AnalysisSnapshot current (buffers);
    std::vector<ParameterChange> changes;
    std::string failure;
    {
        const juce::ScopedTryLock callback (processor.getCallbackLock());
        if (! callback.isLocked() || processor.isSuspended() || (processor.hostClockAvailable() && processor.transportPlaying()))
            return "Instrument busy. Stop playback and try again.";
        current.captureControls (engine);
        if (pendingPatch->baseline != erra_analysis::auditionGuard (current, sources, engine.getPresetName(),
                juce::roundToInt (processor.getSampleRate()), current.renderTempo (processor.uiBpm()).bpm))
        {
            pendingPatch.reset();
            return "Sound changed. Request a fresh comparison.";
        }
        for (auto it = pendingPatch->changes.begin(); it != pendingPatch->changes.end(); ++it)
        {
            const auto before = current.controls.at (it.key()).get<float>();
            const auto target = it.value().get<float>();
            if (before != target) changes.push_back ({it.key(), before, target, 0});
        }
        if (changes.empty()) { pendingPatch.reset(); return "No changes to apply."; }
        // Include host changes made before this comparison in the undo baseline.
        processor.commitUndoPoint();
        failure = editParameters (processor, changes, [&] (const std::string& key, float value, float& out) {
            return writeControl (processor, key, value, out) && out == value;
        });
    }
    pendingPatch.reset();
    if (! failure.empty()) return juce::String (failure);
    // Close the group now, before another click can join the settle timer.
    processor.commitUndoPoint();
    return {};
}

void ControlServer::expireOfflineEngine (bool closing)
{
    {
        const juce::ScopedTryLock lock (patchCommandLock);
        if (lock.isLocked() && pendingPatch && (closing || pendingPatch->expired())) pendingPatch.reset();
    }
    std::unique_lock<std::mutex> lease (cache.mutex, std::try_to_lock);
    if (! lease || cache.owner.isEmpty()) return;
    if (closing ? cache.owner == instanceId()
                : juce::Time::getMillisecondCounterHiRes() - cache.lastUse >= 15000)
        cache.clear();
}

juce::String ControlServer::handleAnalyze (const Json& request, const Json& envelope, LocalAudition* captureAudio)
{
    const std::string cmd = request.value ("cmd", std::string());

    if (cmd != "analyzeIsolated" && cmd != "analyze" && cmd != "render" && cmd != "export")
        return {};

    const bool phrase = request.count ("phrase") != 0;
    if (request.count ("offerPatch") && (! request.at ("offerPatch").is_boolean()
        || ! request.count ("patchTrial") || ! phrase))
        return fail ("offerPatch requires phrase and patchTrial", "BAD_ARGUMENT");
    const bool offer = request.value ("offerPatch", false);
    if (offer && pendingPatch && ! pendingPatch->expired())
        return fail ("Review or discard the pending comparison on the AI page first", "PATCH_BUSY");
    if ((phrase && cmd != "analyzeIsolated") || (! phrase && (request.count ("keepReference") || request.count ("comparePhrase") || request.count ("routeTrial") || request.count ("patchTrial"))))
        return fail ("use analyzeIsolated with phrase", "BAD_ARGUMENT");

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
        const bool audition = request.count ("candidates") != 0;
        const bool grid = request.count ("grid") != 0;
        if (phrase && (grid || audition || request.count ("slot") || request.count ("seconds")
            || request.count ("note") || request.count ("velocity")
            || (request.count ("keepReference") && ! request.at ("keepReference").is_boolean())
            || (request.count ("comparePhrase") && (! request.at ("comparePhrase").is_string()
                || request.value ("keepReference", false)))))
            return fail ("use phrase with optional wavDir and either keepReference or comparePhrase", "BAD_ARGUMENT");
        std::vector<std::pair<int, int>> playing;
        if (grid)
        {
            const auto& axes = request.at ("grid");
            auto validAxis = [&axes] (const char* key, size_t limit, int low)
            {
                if (! axes.count (key)) return false;
                const auto& values = axes.at (key);
                if (! values.is_array() || values.empty() || values.size() > limit) return false;
                int previous = low - 1;
                for (const auto& x : values)
                {
                    if (! x.is_number_integer() || x <= previous || x > 127) return false;
                    previous = x.get<int>();
                }
                return true;
            };
            if (audition || request.count ("slot") || request.count ("note") || request.count ("velocity")
                || ! axes.is_object() || axes.size() != 2 || ! validAxis ("notes", 5, 0)
                || ! validAxis ("velocitiesMidi", 3, 1)
                || seconds > 5 || seconds != request.value ("seconds", 2.0))
                return fail ("grid requires ascending notes (1..5) and velocitiesMidi (1..3), 0.05..5 seconds", "BAD_ARGUMENT");
            for (const auto& n : axes.at ("notes"))
                for (const auto& v : axes.at ("velocitiesMidi"))
                    playing.emplace_back (n.get<int>(), v.get<int>());
        }
        const bool warp = audition && captureAudio && captureAudio->warp;
        Json warpSource;
        int slot = -1;
        juce::File directory;
        if (audition)
        {
            const auto& list = request.at ("candidates");
            if (! list.is_array() || list.empty() || list.size() > 3
                || ! request.count ("slot") || ! request.at ("slot").is_number_integer()
                || request.at ("slot") < 0 || request.at ("slot") > 2
                || seconds > 5 || seconds != request.value ("seconds", 2.0)
                || note != request.value ("note", 60.0)
                || request.value ("velocity", 0.8) < 0 || request.value ("velocity", 0.8) > 1)
                return fail ("expected slot 0..2, 1..3 candidates and a 0.05..5 second note", "BAD_ARGUMENT");
            slot = request.at ("slot").get<int>();
            if (warp && (slot != 0 || list.size() != 3)) return fail ("invalid local comparison");
            for (const auto& recipe : list)
            {
                if (warp)
                {
                    if (! recipe.is_object() || ! recipe.count ("power")
                        || ! wave_design::bounded (recipe.at ("power"), 0., 20.))
                        return fail ("invalid local warp");
                    continue;
                }
                Json table;
                if (! recipe.is_object() || ! wave_design::generate (recipe, table))
                    return fail ("invalid candidate harmonics or morph", "BAD_ARGUMENT");
                for (auto it = recipe.begin(); it != recipe.end(); ++it)
                    if (it.key() != "harmonics" && it.key() != "endHarmonics"
                        && it.key() != "frames" && it.key() != "name")
                        return fail ("unexpected candidate property", "BAD_ARGUMENT");
            }
        }
        if (audition || grid || phrase)
        {
            if (request.count ("wavDir"))
            {
                const juce::String path (request.value ("wavDir", std::string()));
                if (! juce::File::isAbsolutePath (path) || ! juce::File (path).isDirectory())
                    return fail ("wavDir must be an existing absolute directory", "BAD_ARGUMENT");
                directory = juce::File (path);
            }
        }
        else if (request.count ("slot") || request.count ("wavDir"))
            return fail ("audition requires candidates", "BAD_ARGUMENT");

        std::unique_lock<std::mutex> lease (cache.mutex, std::defer_lock);
        erra_analysis::AnalysisSnapshot state (cache.tables);
        Json sources;
        int excludedModules = 0;
        juce::String name;
        int rate = 0, channels = 0;
        erra_analysis::AnalysisSnapshot::RenderTempo tempo;
        double captureMs = 0;
        bool suspended = false, unavailable = false, missedCallback = false;
        const bool useRoll = phrase && request.at ("phrase").count ("source");
        std::unique_ptr<errasynth::NotePattern> project;
        std::shared_ptr<const errasynth::PresetDemo> demo;
        double projectBpm = 0;
        auto capture = [&] {
            if (useRoll)
            {
                const auto& source = request.at ("phrase").at ("source");
                if (source == "project")
                {
                    project = std::make_unique<errasynth::NotePattern> (processor.notePattern());
                    const auto host = processor.uiBpm();
                    projectBpm = host > 0. ? host : processor.internalBpm();
                }
                else if (source == "demo") demo = processor.presetDemo();
            }
            if (audition || offer) sources = erra_analysis::sourceIds (processor.engine());
            if (warp) warpSource = processor.engine().getWavetableCreator (slot)->stateToJson();
            const juce::ScopedTryLock guard (processor.getCallbackLock());
            if (! guard.isLocked()) { missedCallback = true; return; }
            if (processor.isSuspended()) { suspended = true; return; }
            if (! processor.audioPrepared()) { unavailable = true; return; }
            const auto began = juce::Time::getMillisecondCounterHiRes();
            rate = juce::roundToInt (processor.getSampleRate());
            channels = processor.getTotalNumOutputChannels();
            if (rate <= 0 || channels < 1) { unavailable = true; return; }
            auto& engine = processor.engine();
            name = engine.getPresetName();
            if (auto* chain = processor.getUserModuleChain()) excludedModules = chain->activeModuleCount();
            const bool same = cache.engine && cache.owner == instanceId() && cache.rate == rate;
            state.capture (engine, same ? cache.bankVersion : -1);
            tempo = state.renderTempo (processor.uiBpm());
            captureMs = juce::Time::getMillisecondCounterHiRes() - began;
        };

        // An editor can expose the server before the first prepareToPlay.
        // Retry only the snapshot, never a command or a render. Allow the first
        // message dispatch to queue behind editor construction, then give a
        // transient miss at most 600 ms within the same acquisition deadline.
        auto now = [] { return juce::Time::getMillisecondCounterHiRes(); };
        auto deadline = now() + 5000.0;
        auto closing = [&] { return threadShouldExit() || juce::Thread::currentThreadShouldExit(); };
        for (;;)
        {
            if (closing()) return fail ("instance closing", "INSTANCE_CLOSING");
            unavailable = ! processor.audioPrepared();
            if (unavailable) missedCallback = false;
            if (! unavailable)
            {
                if (! lease.try_lock()) return fail ("offline renderer busy", "PATCH_BUSY");
                if (audition || grid || phrase || cache.owner != instanceId()) cache.clear();
                cache.owner = instanceId();
                cache.lastUse = now();
                if (! onMessageThread (capture, juce::jmax (1, (int) (deadline - now()))))
                {
                    if (closing()) return fail ("instance closing", "INSTANCE_CLOSING");
                    if (missedCallback && now() >= deadline - 1.0)
                        return fail ("audio callback busy", "CALLBACK_BUSY");
                    return fail ("offline snapshot dispatch failed", "SNAPSHOT_UNAVAILABLE");
                }
                if (state.ready) break;
                if (suspended) return fail ("instrument suspended", "PATCH_BUSY");
                lease.unlock();
            }
            deadline = juce::jmin (deadline, now() + 600.0);
            const int left = (int) (deadline - now());
            if (audition || grid || left <= 10)
                return unavailable ? fail ("host audio is not prepared", "AUDIO_NOT_READY")
                                   : fail ("audio callback busy", "CALLBACK_BUSY");
            // Connection worker only. Other instances can use the offline cache.
            juce::Thread::sleep (10);
        }

        const double bpm = tempo.bpm;
        const bool reused = cache.engine && cache.owner == instanceId() && cache.rate == rate;
        try
        {
            if (phrase)
            {
                erra_analysis::PhrasePlan plan;
                erra_analysis::RollPhrase roll;
                const auto reason = useRoll
                    ? roll.prepare (plan, request.at ("phrase"), rate, channels, project.get(), projectBpm, demo.get())
                    : plan.prepare (request.at ("phrase"), rate, channels, bpm);
                if (! reason.empty()) return fail (reason, "BAD_ARGUMENT");
                const bool patch = request.count ("patchTrial") != 0;
                const bool trial = patch || request.count ("routeTrial");
                const auto* trialKey = patch ? "patchTrial" : "routeTrial";
                const bool comparing = trial || request.count ("comparePhrase") != 0;
                const bool keep = request.value ("keepReference", false);
                auto ref = comparing ? phraseReference : nullptr;
                if (! trial && comparing && (! ref || ref->id != request.at ("comparePhrase").get<std::string>()
                    || ref->timing != plan.timing))
                    return fail ("stale phrase reference or different notes, timing, tempo or sample format", "BAD_ARGUMENT");

                auto render = [&] (juce::AudioBuffer<float>& buffer) {
                    auto engine = std::make_unique<erra_analysis::OfflineEngine>();
                    engine->getEngine()->setSampleRate (rate);
                    engine->initEngine();
                    state.apply (*engine);
                    engine->getEngine()->setBpm ((float) plan.bpm);
                    double clock = 0;
                    const auto velocityMidi = plan.firstVelocity / 127.0f;
                    size_t next = 0;
                    std::function<int (int, int)> advance;
                    if (useRoll)
                        advance = [&] (int pos, int end) { return roll.advance (*engine->getEngine(), next, pos, end); };
                    if (! erra_analysis::renderNote (engine.get(), rate, juce::roundToInt (.5 * rate),
                            channels, plan.firstNote, velocityMidi, clock, buffer)
                        || ! erra_analysis::renderNote (engine.get(), rate, plan.frames, channels,
                            plan.firstNote, velocityMidi, clock, buffer, &plan.events, advance))
                        return false;
                    for (int ch = 0; ch < channels; ++ch)
                        if (! std::all_of (buffer.getReadPointer (ch), buffer.getReadPointer (ch) + plan.frames,
                                          [] (float s) { return std::isfinite (s); }))
                            return false;
                    return true;
                };

                // The reference and alternative share one immutable capture.
                // No live set/restore cycle, no interaction with a retained A.
                std::shared_ptr<PendingPatch> proposal;
                Json trialReport;
                if (trial)
                {
                    if (keep || request.count ("comparePhrase")
                        || (patch && request.count ("routeTrial")))
                        return fail ("choose one trial and omit reference options", "BAD_ARGUMENT");
                    PhraseTrial candidate;
                    if (auto error = candidate.prepare (request.at (trialKey), state, ! patch); ! error.empty())
                        return fail (error, "BAD_ARGUMENT");
                    if (offer)
                    {
                        if (plan.frames > 1440000)
                            return fail ("use a shorter phrase for review (maximum 1440000 frames)", "BAD_ARGUMENT");
                        proposal = std::make_shared<PendingPatch>();
                        proposal->baseline = erra_analysis::auditionGuard (state, sources, name, rate, bpm);
                        proposal->changes = candidate.changes;
                        proposal->rate = rate;
                        juce::StringArray rows;
                        for (auto it = candidate.changes.begin(); it != candidate.changes.end(); ++it)
                        {
                            const auto before = state.controls.at (it.key()).get<float>();
                            const auto after = it.value().get<float>();
                            if (before == after) continue;
                            auto label = juce::String (it.key());
                            if (request.at ("patchTrial").count ("routes"))
                                for (const auto& r : request.at ("patchTrial").at ("routes"))
                                    if (it.key() == "modulation_" + std::to_string (r.at ("slot").get<int>()) + "_amount")
                                        label = juce::String (r.at ("source").get<std::string>()) + " > "
                                              + juce::String (r.at ("destination").get<std::string>());
                            rows.add (label + "     " + juce::String (before, 6).trimCharactersAtEnd ("0").trimCharactersAtEnd (".")
                                + "  >  " + juce::String (after, 6).trimCharactersAtEnd ("0").trimCharactersAtEnd ("."));
                        }
                        if (rows.isEmpty()) return fail ("no changed controls to review", "BAD_ARGUMENT");
                        proposal->info.summary = (name.isEmpty() ? juce::String ("Current sound") : name)
                            + "   /   " + juce::String (rows.size()) + (rows.size() == 1 ? " change" : " changes");
                        proposal->info.details = rows.joinIntoString ("\n");
                    }
                    if (! state.sample) return fail ("sample snapshot unavailable");
                    auto bank = std::make_unique<vital::Sample::Bank> (*state.sample);
                    ref = std::make_shared<PhraseReference>();
                    if (! render (ref->audio)) return fail ("reference cancelled or non-finite");
                    ref->lufs = erra_analysis::phraseLoudness (ref->audio, rate);
                    ref->peak = ref->audio.getMagnitude (0, plan.frames);
                    trialReport = std::move (candidate.report);
                    trialReport["applied"] = false;
                    trialReport["referencePeak"] = ref->peak;
                    state.sample = std::move (bank);
                    for (auto it = candidate.changes.begin(); it != candidate.changes.end(); ++it)
                        state.controls[it.key()] = it.value();
                }
                juce::AudioBuffer<float> audio;
                if (! render (audio)) return fail ("phrase render cancelled or non-finite");
                const auto peak = audio.getMagnitude (0, plan.frames);
                const auto lufs = erra_analysis::phraseLoudness (audio, rate);
                const auto ticket = juce::Uuid().toString();
                const int tail = plan.frames - plan.lastOff;
                const int endWindow = std::min (plan.frames, rate / 20);
                Json result {{"renderer", "isolated"}, {"includesUserRack", false},
                    {"excludedUserModules", excludedModules}, {"warmupDiscarded", true},
                    {"preset", name.toStdString()}, {"instanceId", instanceId().toStdString()},
                    {"phrase", request.at ("phrase")}, {"sampleRate", rate}, {"bpm", plan.bpm},
                    {"frames", plan.frames}, {"tailFrames", tail}, {"fullPeak", peak},
                    {"tailPeak", tail ? audio.getMagnitude (plan.lastOff, tail) : 0.0f},
                    {"endPeak", audio.getMagnitude (plan.frames - endWindow, endWindow)},
                    {"lufs", std::isfinite (lufs) ? Json (lufs) : Json (nullptr)}};
                auto& levels = result["rawLevels"];
                levels["targetPeakDbFS"] = -erra_analysis::phraseHeadroomDb;
                if (comparing) levels["reference"] = erra_analysis::rawPhraseLevel (ref->peak);
                levels[comparing ? "candidate" : keep ? "reference" : "render"] = erra_analysis::rawPhraseLevel (peak);
                if (useRoll) result["performanceSource"] = roll.report;
                // Full-mix windows, including concurrent voices and effect tails.
                // Do not attribute a peak to a particular oscillator or note.
                auto sections = [&] (const juce::AudioBuffer<float>& mix) {
                    Json rows = Json::array();
                    for (int pos = 0; pos < plan.frames; pos += rate)
                    {
                        const int count = std::min (rate, plan.frames - pos);
                        double sum = 0;
                        for (int ch = 0; ch < channels; ++ch)
                        {
                            const double rms = mix.getRMSLevel (ch, pos, count);
                            sum += rms * rms;
                        }
                        rows.push_back (Json {{"startFrame", pos}, {"frames", count},
                            {"peak", mix.getMagnitude (pos, count)}, {"rms", std::sqrt (sum / channels)}});
                    }
                    return rows;
                };
                result["sections"] = sections (audio);
                if (patch)
                {
                    trialReport["referenceSections"] = sections (ref->audio);
                    trialReport["referenceTailPeak"] = tail ? ref->audio.getMagnitude (plan.lastOff, tail) : 0.0f;
                    trialReport["referenceEndPeak"] = ref->audio.getMagnitude (plan.frames - endWindow, endWindow);
                }
                if (! std::isfinite (lufs))
                    result["matchUnavailable"] = "below loudness gate or shorter than 400 ms";
                if (comparing && ! std::isfinite (ref->lufs))
                    result["matchUnavailable"] = "reference below loudness gate or shorter than 400 ms";

                auto save = [&] (const char* key, const juce::AudioBuffer<float>& data) {
                    const auto suffix = std::string (key) == "wav" ? "raw" : key;
                    const auto file = directory.getChildFile ("ErraSynth-" + ticket + "-" + suffix + ".wav");
                    if (! erra_analysis::writeAudition (file, data, rate)) return false;
                    result[key] = file.getFullPathName().toStdString();
                    return true;
                };
                const bool files = directory != juce::File();
                if (trial)
                {
                    result[trialKey] = trialReport;
                    if (files && ! save ("referenceWav", ref->audio)) return fail ("phrase reference WAV write failed");
                }
                if (files && ! save ("wav", audio)) return fail ("phrase WAV write failed");
                if (comparing && ! result.count ("matchUnavailable"))
                {
                    // Only attenuate. Match to the quieter render, with at
                    // least 2 dB sample-peak headroom. No limiting or resampling.
                    const double target = std::min ({ref->lufs, lufs, -21.0,
                        ref->lufs - 20.0 * std::log10 ((double) ref->peak) - erra_analysis::phraseHeadroomDb,
                        lufs - 20.0 * std::log10 ((double) peak) - erra_analysis::phraseHeadroomDb});
                    result["comparison"] = {{"referenceLufs", ref->lufs}, {"deltaLU", lufs - ref->lufs},
                        {"targetLufs", target}, {"gainDbA", target - ref->lufs}, {"gainDbB", target - lufs}};
                    if (files || proposal)
                    {
                        juce::AudioBuffer<float> a;
                        if (proposal) a = std::move (ref->audio);
                        else a.makeCopyOf (ref->audio);
                        a.applyGain ((float) std::pow (10., (target-ref->lufs)/20.));
                        audio.applyGain ((float) std::pow (10., (target-lufs)/20.));
                        // Attenuation can move quiet blocks across the absolute
                        // loudness gate. Verify the actual exported pair.
                        const double measuredA = erra_analysis::phraseLoudness (a, rate);
                        const double measuredB = erra_analysis::phraseLoudness (audio, rate);
                        if (! std::isfinite (measuredA) || ! std::isfinite (measuredB)
                            || std::abs (measuredA - measuredB) > .2)
                            result["matchUnavailable"] = "post-gain loudness gate changed, raw WAV only";
                        else
                        {
                            result["comparison"]["matchedDeltaLU"] = measuredB - measuredA;
                            if (files && (! save ("matchedA", a) || ! save ("matchedB", audio)))
                                return fail ("matched WAV write failed, earlier files may remain");
                            if (proposal)
                            {
                                proposal->a = std::move (a);
                                proposal->b = std::move (audio);
                                proposal->expires = now() + 300000.;
                                proposal->info.id = ticket;
                                result["review"] = {{"id", ticket.toStdString()}, {"expiresSeconds", 300},
                                    {"state", "pending"}, {"next", "Open AI and compare A and B. Only the user can apply B or discard."}};
                                pendingPatch = std::move (proposal);
                            }
                        }
                    }
                }
                if (offer && ! result.count ("review"))
                    result["review"] = {{"state", "unavailable"}, {"reason", result.at ("matchUnavailable")}};
                if (keep)
                {
                    auto stored = std::make_shared<PhraseReference>();
                    stored->audio = std::move (audio);
                    stored->timing = std::move (plan.timing);
                    stored->id = ticket.toStdString();
                    stored->lufs = lufs;
                    stored->peak = peak;
                    result["referenceId"] = stored->id;
                    phraseReference = std::move (stored);
                }
                return reply (result, envelope);
            }
            if (audition || grid)
            {
                if (warp)
                {
                    if (state.controls.value ("osc_1_on", 0.0) < 0.5)
                        return fail ("OSC 1 is off", "OSC_OFF");
                    if (state.controls.value ("osc_1_level", 0.0) <= 0.00001)
                        return fail ("OSC 1 level is zero", "OSC_MUTED");
                    if (warpSource.at ("groups").empty() || warpSource.dump().size() > 4000000)
                        return fail ("source too large for safe undo", "WARP_SOURCE");
                }
                const auto& list = request.at (grid ? "grid" : "candidates");
                const int count = grid ? (int) playing.size() : 1 + (int) list.size();
                const auto ticket = juce::Uuid().toString().toStdString();
                Json reports = Json::array();
                // Independent voices, effects and tails. Reuse the captured
                // immutable sample payload, not a prior candidate's engine.
                const auto bank = std::move (state.sample);
                if (! bank) return fail ("sample snapshot unavailable");
                for (int index = 0; index < count; ++index)
                {
                    auto engine = std::make_unique<erra_analysis::OfflineEngine>();
                    engine->getEngine()->setSampleRate (rate);
                    engine->initEngine();
                    state.sample = std::make_unique<vital::Sample::Bank> (*bank);
                    state.apply (*engine);
                    if (! tempo.useCapturedControl) engine->getEngine()->setBpm ((float) bpm);
                    if (audition && index)
                    {
                        Json table;
                        if (warp)
                            table = erra_analysis::warpedTable (warpSource, list.at (index - 1).at ("power").get<double>());
                        else if (! wave_design::generate (list.at (index - 1), table))
                            return fail ("candidate unavailable");
                        engine->getWavetableCreator (slot)->jsonToState (table);
                    }
                    if (warp)
                    {
                        const auto* data = engine->getWavetable (slot)->getBuffer (0);
                        if (! data) return fail ("missing first frame");
                        auto& frame = captureAudio->frames[(size_t) index];
                        for (size_t j = 0; j < frame.size(); ++j)
                            frame[j] = data[j * (vital::Wavetable::kWaveformSize - 1) / (frame.size() - 1)];
                    }
                    const int pitch = grid ? playing[index].first : note;
                    const float strength = grid ? playing[index].second / 127.0f : velocity;
                    juce::AudioBuffer<float> scratch;
                    double clock = 0;
                    // A fresh voice interpolates from engine defaults. Without
                    // this discarded pass even a muted oscillator has a loud
                    // first block. renderNote clears voices and FX before each
                    // pass. Only the second pass is measured or written.
                    if (! erra_analysis::renderNote (engine.get(), rate, juce::roundToInt (0.5 * rate),
                                                    channels, pitch, strength, clock, scratch))
                        return fail ("isolated warmup cancelled");
                    if (! erra_analysis::renderNote (engine.get(), rate, juce::roundToInt (seconds * rate),
                                                    channels, pitch, strength, clock, scratch))
                        return fail ("isolated batch cancelled");
                    auto stats = erra_analysis::noteReport (scratch, rate, seconds, pitch, strength);
                    if (grid) stats["velocityMidi"] = playing[index].second;
                    stats["index"] = index;
                    if (directory != juce::File())
                    {
                        const auto file = directory.getChildFile ("ErraSynth-" + juce::String (ticket)
                                                                  + "-" + juce::String (index) + ".wav");
                        if (! erra_analysis::writeAudition (file, scratch, rate))
                            return fail ("WAV write failed; earlier files may remain");
                        stats["wav"] = file.getFullPathName().toStdString();
                    }
                    if (captureAudio != nullptr)
                    {
                        captureAudio->rate = rate;
                        captureAudio->clips.push_back (std::move (scratch));
                    }
                    reports.push_back (std::move (stats));
                }
                // A read-only grid never consumes or supersedes a wave audition.
                if (grid)
                    return reply (Json {{"grid", list}, {"warmupDiscarded", true}, {"renders", reports}, {"sampleRate", rate},
                                        {"renderer", "isolated"}, {"includesUserRack", false},
                                        {"excludedUserModules", excludedModules}, {"bpm", bpm},
                                        {"preset", name.toStdString()}, {"instanceId", instanceId().toStdString()}}, envelope);
                auto& pending = warp ? captureAudio->ticket : pendingAudition;
                pending = Json {{"id", ticket}, {"slot", slot}, {"recipes", list},
                    {"guard", erra_analysis::auditionGuard (state, sources, name, rate, bpm)}};
                if (warp) pending["source"] = std::move (warpSource);
                return reply (Json {{"auditionId", ticket}, {"warmupDiscarded", true}, {"oscillator", slot + 1}, {"renders", reports},
                                    {"renderer", "isolated"}, {"includesUserRack", false},
                                    {"excludedUserModules", excludedModules}, {"bpm", bpm},
                                    {"preset", name.toStdString()}, {"applied", false}}, envelope);
            }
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
            if (! tempo.useCapturedControl) cache.engine->getEngine()->setBpm ((float) bpm);
            juce::AudioBuffer<float> scratch;
            double clock = 0;
            // The cold single-note path has the same default-to-patch ramp.
            // Repeated analysis still discards its own first trial after edits.
            if (! reused && ! erra_analysis::renderNote (cache.engine.get(), rate, juce::roundToInt (0.5 * rate),
                                                         channels, note, velocity, clock, scratch))
            {
                cache.clear();
                return fail ("offline warmup cancelled");
            }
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
