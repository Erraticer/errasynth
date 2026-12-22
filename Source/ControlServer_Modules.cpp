#include "ControlServer.h"
#include "ControlServerInternal.h"
#include "usermod/ModuleEdits.h"
#include "Audio/ModuleMeasure.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>

using namespace errasynth_control;

namespace
{
    namespace edits = errasynth::module_edits;
    using Host = errasynth::UserModuleHost;
    using Catalog = std::map<std::string, juce::File>;

    // Only leaf pairs discovered in the two installed libraries can be loaded.
    // An agent-supplied key is never interpreted as a path. Distinguish overrides.
    void scan (Catalog& catalog, const juce::File& root, const std::string& prefix)
    {
        if (! root.isDirectory()) return;
        for (const auto& dir : root.findChildFiles (juce::File::findDirectories, false))
        {
            if (dir.isSymbolicLink()) continue;
            const auto name = dir.getFileName();
            const auto wasm = dir.getChildFile (name + ".wasm");
            const auto meta = dir.getChildFile (name + ".json");
            if (wasm.existsAsFile() && meta.existsAsFile()
                && ! wasm.isSymbolicLink() && ! meta.isSymbolicLink())
                catalog.emplace (prefix + name.toStdString(), wasm);
        }
    }

    Json describe (ErraSynthAudioProcessor& proc, const Host& host, int position, bool active)
    {
        const bool removing = host.isRemoveRequested();
        Json row {{"moduleId", host.id()}, {"name", host.info().name}, {"slot", host.slot() + 1},
                  {"state", removing ? "removing" : active ? "active" : "pending"},
                  {"parameters", Json::array()}};
        if (removing) return row;
        row["position"] = position;
        const auto& controls = proc.engine().getControls();
        for (int i = 0; i < host.numParameters(); ++i)
        {
            const auto& p = host.parameterInfo (i);
            const auto pending = host.pendingParameter (i);
            Json item {{"address", p.address}, {"label", p.label}, {"min", p.min}, {"max", p.max},
                       {"step", p.step}, {"default", p.init}, {"pending", pending.value},
                       {"base", pending.value}, {"writable", i != host.hostTempoParameter()}};
            if (i < edits::kUserModSlotsPerModule && i != host.hostTempoParameter())
            {
                const auto key = edits::userModSlotName (host.slot(), i);
                auto it = controls.find (key);
                if (it != controls.end() && it->second)
                {
                    item["lane"] = key;
                    item["base"] = p.constrained (p.fromNormalized (it->second->value()));
                }
                else item["writable"] = false;
            }
            row["parameters"].push_back (std::move (item));
        }
        return row;
    }
}

juce::String ControlServer::handleModules (const Json& request)
{
    const auto action = request.value ("action", Json ("list"));
    const bool list = action == "list", load = action == "load", set = action == "set";
    const bool move = action == "move", remove = action == "remove";
    const bool measure = action == "measure";
    if (! (list || load || set || move || remove || measure))
        return fail ("Use modules list, load, set, move, remove or measure", "BAD_ARGUMENT");
    if (! list && ! request.count ("expectedInstanceId"))
        return fail ("Read modules first and pin expectedInstanceId", "BAD_ARGUMENT");
    for (auto it = request.begin(); it != request.end(); ++it)
    {
        const auto& k = it.key();
        if (k == "cmd" || k == "action" || k == "token" || k == "id" || k == "expectedInstanceId"
            || (load && k == "key") || ((set || move || remove || measure) && k == "moduleId")
            || (measure && (k == "input" || k == "note" || k == "velocityMidi" || k == "wavDir"))
            || (move && k == "position") || (set && (k == "address" || k == "value"))) continue;
        return fail ("Unexpected field for this modules action", "BAD_ARGUMENT");
    }
    const auto integer = [&] (const char* key, int minimum, int maximum)
    {
        const auto it = request.find (key);
        return it != request.end() && it->is_number_integer()
            && it->get<double>() >= minimum && it->get<double>() <= maximum;
    };
    if (! list && ! load && ! integer ("moduleId", 0, std::numeric_limits<int>::max()))
        return fail ("Use a current moduleId from list", "BAD_ARGUMENT");
    if (move && ! integer ("position", 1, errasynth::WasmModuleChain::kMaxModules))
        return fail ("Position starts at 1", "BAD_ARGUMENT");
    if (set && (! request.count ("address") || ! request["address"].is_string()
                || ! request.count ("value") || ! request["value"].is_number()))
        return fail ("Use an exact parameter address and a numeric value in native units", "BAD_ARGUMENT");

    erra_analysis::module::Snapshot snapshot;
    std::string input;
    juce::File directory;
    if (measure)
    {
        if (juce::MessageManager::existsAndIsCurrentThread())
            return fail ("Measure on an offline worker", "BAD_ARGUMENT");
        if (request.count ("input") && ! request["input"].is_string())
            return fail ("Expected input=tone, noise or note", "BAD_ARGUMENT");
        input = request.value ("input", std::string ("tone"));
        if ((input != "tone" && input != "noise" && input != "note")
            || (request.count ("note") && (input != "note" || ! integer ("note", 0, 127)))
            || (request.count ("velocityMidi") && (input != "note" || ! integer ("velocityMidi", 1, 127))))
            return fail ("Use tone, noise or note. Only note accepts note=0..127 and velocityMidi=1..127", "BAD_ARGUMENT");
       #if ERRA_FX_ONLY
        if (input == "note") return fail ("Use tone or noise for FX", "UNSUPPORTED");
       #endif
        if (request.count ("wavDir"))
        {
            if (! request["wavDir"].is_string()) return fail ("Expected directory path", "BAD_ARGUMENT");
            const juce::String path (request["wavDir"].get<std::string>());
            if (! juce::File::isAbsolutePath (path) || ! juce::File (path).isDirectory())
                return fail ("wavDir must exist and be absolute", "BAD_ARGUMENT");
            directory = juce::File (path);
            if (auto issue = writePathProblem (directory.getChildFile ("ErraSynth-AB.wav")); issue.isNotEmpty())
                return fail (issue, "PATH_REFUSED");
        }
    }

    // Content location is a mutable editor preference. Snapshot it on the
    // message thread, then do directory and WASM work off that thread.
    juce::File factoryRoot, userRoot;
    if ((list || load) && ! onMessageThread ([&]
    {
        factoryRoot = processor.erraSynthFactoryModulesDir();
        userRoot = processor.erraSynthModulesDir();
    }))
        return fail ("Cannot resolve module libraries", "PATCH_BUSY");
    Catalog catalog;
    std::unique_ptr<Host> incoming;
    if (list || load)
    {
        scan (catalog, factoryRoot, "factory:");
        scan (catalog, userRoot, "user:");
        if (load)
        {
            if (! request.count ("key") || ! request["key"].is_string())
                return fail ("Choose an installed key from available", "BAD_ARGUMENT");
            const auto it = catalog.find (request["key"].get<std::string>());
            if (it == catalog.end()) return fail ("No such installed module pair", "MODULE_NOT_FOUND");
            const auto& file = it->second;
            incoming = std::make_unique<Host>();
            if (! incoming->loadFromFile (file.getFullPathName().toStdString(),
                                           file.withFileExtension ("json").getFullPathName().toStdString()))
                return fail ("Module rejected: " + juce::String (incoming->lastError()), "MODULE_LOAD_FAILED");
        }
    }

    Json result {{"instanceId", instanceId().toStdString()}, {"rack", Json::array()}};
    if (request.count ("id")) result["id"] = request["id"];
    if (list)
    {
        result["available"] = Json::array();
        for (const auto& entry : catalog) result["available"].push_back (entry.first);
    }
    juce::String error;
    if (! onMessageThread ([&]
    {
        auto* chain = processor.getUserModuleChain();
        if (! chain || processor.isSuspended())
        {
            error = fail ("Module rack unavailable until audio is prepared", "RACK_UNAVAILABLE");
            return;
        }
        if ((load || list) && processor.erraSynthModulesDir() != userRoot)
        {
            error = fail ("Module library changed. List again", "PATCH_BUSY");
            return;
        }
        if (! list && processor.moduleEditBusy())
        {
            error = fail ("Finish the current edit first", "PATCH_BUSY");
            return;
        }
        // An open editor owns the card references and collects in its own timer.
        if (! processor.getActiveEditor()) chain->collectGarbage();
        if (load)
        {
            const int id = edits::append (processor, std::move (incoming));
            if (id < 0)
            {
                error = fail (juce::String (chain->lastError()), "MODULE_LOAD_FAILED");
                return;
            }
            result["moduleId"] = id;
        }
        else if (! list)
        {
            const int id = request["moduleId"].get<int>();
            const auto items = chain->modules();
            const auto found = std::find_if (items.begin(), items.end(), [id] (const auto& pair)
                            { return pair.first == id && ! pair.second->isRemoveRequested(); });
            if (found == items.end())
            {
                error = fail ("Module no longer present. List the rack again", "STALE_MODULE");
                return;
            }
            auto& host = *found->second;
            if (measure)
            {
                const juce::ScopedTryLock guard (processor.getCallbackLock());
                if (! guard.isLocked() || ! processor.audioPrepared() || ! host.isPrepared())
                {
                    error = fail ("Module snapshot unavailable. Retry the read", "PATCH_BUSY");
                    return;
                }
                snapshot.program = host.program();
                snapshot.rate = juce::roundToInt (host.info().sample_rate);
                snapshot.bpm = chain->hostTempo();
                if (snapshot.bpm <= 0) snapshot.bpm = (float) processor.uiBpm();
                if (! snapshot.program || snapshot.rate < 8000 || snapshot.rate > 384000)
                {
                    error = fail ("Invalid module or DSP rate outside 8..384 kHz", "UNSUPPORTED");
                    return;
                }
                const auto state = describe (processor, host, 0, false);
                for (const auto& parameter : state["parameters"])
                {
                    const float value = parameter["base"].get<float>();
                    snapshot.values.push_back (value);
                    if (parameter["writable"].get<bool>())
                        result["baseValues"][parameter["address"].get<std::string>()] = value;
                }
                result.erase ("rack");
                result["moduleId"] = id;
                result["name"] = host.info().name;
                return;
            }
            if (set)
            {
                const auto address = request["address"].get<std::string>();
                int index = -1;
                for (int i = 0; i < host.numParameters(); ++i)
                    if (! address.empty() && host.parameterInfo (i).address == address)
                    {
                        if (index >= 0) { error = fail ("Ambiguous address", "BAD_ARGUMENT"); return; }
                        index = i;
                    }
                if (index < 0 || index == host.hostTempoParameter())
                {
                    error = fail ("Missing or host-controlled parameter", "BAD_ARGUMENT");
                    return;
                }
                const auto& p = host.parameterInfo (index);
                const auto value = request["value"].get<double>();
                const float raw = static_cast<float> (value);
                if (! std::isfinite (raw) || raw < p.min || raw > p.max
                    || ((p.is_bool || p.is_int) && p.constrained (raw) != value))
                {
                    error = fail ("Outside range or invalid switch/integer value", "BAD_ARGUMENT");
                    return;
                }
                if (index < edits::kUserModSlotsPerModule
                    && ! processor.engine().getControls().count (edits::userModSlotName (host.slot(), index)))
                {
                    error = fail ("Automation lane unavailable", "RACK_UNAVAILABLE");
                    return;
                }
                processor.beginUndoGesture();
                processor.absorbUndoTop();
                edits::writeModuleParam (processor, host, index, raw);
                processor.endUndoGesture();
            }
            else if (move)
            {
                const auto position = request["position"].get<int>();
                if (std::any_of (items.begin(), items.end(), [] (const auto& m) { return m.second->isRemoveRequested(); }))
                {
                    error = fail ("Wait for removal to finish and list again", "PATCH_BUSY");
                    return;
                }
                if (position > (int) items.size())
                {
                    error = fail ("Position exceeds rack size", "BAD_ARGUMENT");
                    return;
                }
                processor.beginUndoGesture();
                const bool moved = chain->moveModule (id, position - 1);
                processor.endUndoGesture();
                if (! moved) { error = fail (juce::String (chain->lastError()), "MODULE_MOVE_FAILED"); return; }
            }
            else if (! edits::remove (processor, host))
            {
                error = fail ("Unable to remove this module", "MODULE_REMOVE_FAILED");
                return;
            }
            result["moduleId"] = id;
        }

        const auto active = chain->activeModuleIds();
        int position = 0;
        for (const auto& entry : chain->modules())
        {
            if (! entry.second->isRemoveRequested()) ++position;
            const bool live = std::find (active.begin(), active.end(), entry.first) != active.end();
            auto row = describe (processor, *entry.second, position, live);
            if (list || load)
            {
                row["key"] = nullptr;
                const auto& path = entry.second->sourcePath();
                if (! path.empty())
                {
                    const juce::File source { juce::String (path) };
                    const auto name = source.getFileNameWithoutExtension().toStdString();
                    for (const auto* prefix : { "factory:", "user:" })
                    {
                        const auto found = catalog.find (prefix + name);
                        if (found != catalog.end() && found->second == source)
                        {
                            row["key"] = found->first;
                            break;
                        }
                    }
                }
            }
            result["rack"].push_back (std::move (row));
        }
        result["missingCount"] = processor.missingUserModules().size();
    }))
        return fail ("Rack unavailable. Read back before retrying", "PATCH_BUSY");
    if (error.isNotEmpty()) return error;
    if (measure)
    {
        LocalAudition noteAudio;
        if (input == "note")
        {
            // The existing grid renderer isolates the patch, discards warmup
            // and excludes all rack modules. Capture one note exactly once.
            const int pitch = request.value ("note", 60);
            const int velocity = request.value ("velocityMidi", 102);
            const Json args {{"cmd", "analyzeIsolated"}, {"seconds", 2.0},
                             {"grid", Json {{"notes", {pitch}}, {"velocitiesMidi", {velocity}}}}};
            const auto response = handleAnalyze (args, Json::object(), &noteAudio);
            const auto source = Json::parse (response.toStdString());
            if (! source.value ("ok", false)) return response;
            if (noteAudio.clips.size() != 1) return fail ("Isolated note unavailable", "MODULE_MEASURE_FAILED");
            result["note"] = pitch;
            result["velocityMidi"] = velocity;
            result["preset"] = source["preset"];
            result["sourceRate"] = noteAudio.rate;
            snapshot.bpm = source["bpm"].get<float>();
        }
        const auto problem = erra_analysis::module::evaluate (snapshot, input,
            noteAudio.clips.empty() ? nullptr : &noteAudio.clips.front(), noteAudio.rate, directory, result);
        if (problem.isNotEmpty()) return fail (problem, "MODULE_MEASURE_FAILED");
    }
    return ok (result);
}
