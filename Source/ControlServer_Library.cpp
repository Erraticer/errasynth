// // The four on-disk sample libraries the AI can browse: Serum 1,
// Serum 2, Vital, and the synth's own Documents/ErraSynth tree.
// Each has wavetables the tools can list and load into an
// oscillator, and presets they can read as compact summaries. The
// foreign folders come from SETTINGS (settings.json), the env hooks, or
// the standard install locations, re-derived per call so an edit
// takes effect at once. Paths from the outside are resolved step by
// step under the root and ".." is refused, so nothing outside the
// library can be named.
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
#include "WavetableFileFormat.h"     // .errawt envelope: save shape + load unwrap
#include "FxBridge.h"                // the generate command's HTTP worker
#include "ui/AiPage.h"               // withDurationClause: one author for the wording
#include "Serum2Importer.h"          // serum 2's fxp shell
#include "SerumTables.h"

#include "synth_parameters.h"
#include "synth_types.h"
#include "sound_engine.h"
#include "wavetable.h"
#include "sample_source.h"
#include "modulation_connection_processor.h"
#include "Audio/WaveAudition.h"
#include "synth_gui_interface.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include "BridgeWaveEdit.h"
#include "Audio/WaveRecipe.h"
#include "BridgeLfoEdit.h"
#include "line_generator.h"
#include <cstring>
#include <utility>                   // std::move

using namespace errasynth_control;

juce::String ControlServer::handleLibrary (const Json& request, const Json& envelope, LocalAudition* local)
{
    const std::string cmd = request.value ("cmd", std::string());

    if (cmd == "library")
    {
        const std::string action = request.value ("action", std::string());
        const std::string library = request.value ("library", std::string());

        //  One word, one meaning. This handler used to spell its roots in lower
        //  case ("serum") while preset_list spelled them the way the scan names
        //  them ("Serum"), so the same word was answered on one door and refused
        //  with "has no folder" on the other - and a caller that had just been
        //  handed `Serum/Presets/...` by the listing was told the library did
        //  not exist. Case distinguishes nothing here: a root is identified by
        //  which folder it is. The original spelling still goes back in the
        //  error, so a real typo is reported as the caller typed it.
        const juce::String lib (library);

        // Keyframes describe the editable source. Scan range comes from
        // the rendered oscillator, including all groups and modifiers.
        // Call only inside the existing message-thread operation.
        auto renderedFrames = [this] (int slot) {
            const auto* table = processor.engine().getWavetable (slot);
            return table != nullptr ? table->numFrames() : 0;
        };

       #if ERRA_FX_ONLY
        if (action == "wavetable_frame" || action == "wavetable_generate" || action == "wavetable_apply"
            || action == "wavetable_load" || action == "wavetable_save")
            return fail ("ErraSynth FX has no oscillators. Select the instrument port.", "UNSUPPORTED");
       #endif
        if (action == "wavetable_frame")
        {
            using wave_design::integer;
            if (! integer (request.value ("slot", Json()), 0, 2)
                || ! integer (request.value ("position", Json()), 0, vital::kNumOscillatorWaveFrames - 1)
                || ! integer (request.value ("group", Json (1)), 1, 256)
                || ! integer (request.value ("firstBin", Json (1)), 1, 1023)
                || ! integer (request.value ("bins", Json (12)), 1, 128)
                || (request.count ("includeSamples") && ! request.at ("includeSamples").is_boolean())
                || (request.count ("insert") && ! request.at ("insert").is_boolean()))
                return fail ("invalid slot, group, position (0..256), spectrum range or flags");
            const int slot = request.at ("slot").get<int>(), group = request.value ("group", 1);
            const int pos = request.at ("position").get<int>();
            const auto op = request.value ("op", std::string ("get"));
            const bool insert = request.value ("insert", false);
            const bool batch = request.count ("recipe") != 0;
            if (batch && (request.count ("insert") || request.count ("samples") || request.count ("partials")
                || request.count ("morph") || ! request.count ("revision")))
                return fail ("recipe requires a revision and cannot mix with individual edits", "BAD_ARGUMENT");
            const bool change = batch || request.count ("samples") || request.count ("partials") || insert;
            const auto morph = request.value ("morph", std::string());
            if ((op != "get" && op != "preview" && op != "set")
                || ((op == "get") != (! change && ! request.count ("morph")))
                || (request.count ("morph") && morph != "time" && morph != "spectral" && morph != "hold"))
                return fail ("get reads only; preview/set need samples, partials, insert or morph=time|spectral|hold");
            Json result;
            std::string error;
            if (! onMessageThread ([&] {
                auto* creator = processor.engine().getWavetableCreator (slot);
                if (! creator || group > creator->numGroups()) { error = "no such source group"; return; }
                auto* g = creator->getGroup (group-1);
                if (! g->numComponents() || g->getComponent (0)->getType() != WavetableComponentFactory::kWaveSource)
                { error = "group needs a Wave Source; file and line sources are not flattened"; return; }
                auto& source = *static_cast<WaveSource*> (g->getComponent (0));
                if (! source.numFrames()) { error = "empty wave source"; return; }
                auto id = wave_design::revision (source, slot, group);
                if ((op == "set" || request.count ("revision")) && request.value ("revision", Json()) != id)
                { error = "missing or stale revision; get the frame again"; return; }
                int index = -1;
                Json positions = Json::array();
                for (int i = 0; i < source.numFrames(); ++i)
                {
                    int p = source.getKeyframe (i)->position();
                    positions.push_back (p);
                    if (p == pos) index = i;
                }
                if (change && insert != (index < 0))
                { error = insert ? "position already occupied" : "interpolated position requires insert=true"; return; }
                auto style = source.getInterpolationStyle();
                auto mode = source.getInterpolationMode();
                if (! morph.empty())
                {
                    style = morph == "hold" ? WavetableComponent::kNone : WavetableComponent::kLinear;
                    mode = morph == "spectral" ? WaveSource::kFrequency : WaveSource::kTime;
                }
                wave_design::Frame data {};
                if (index >= 0)
                    std::copy_n (source.getWaveFrame (index)->time_domain, data.size(), data.begin());
                else
                {
                    vital::WaveFrame temp;
                    source.render (&temp, (float) pos);
                    std::copy_n (temp.time_domain, data.size(), data.begin());
                }
                result = Json{{"oscillator",slot+1},{"group",group},{"groups",creator->numGroups()},
                              {"position",pos},{"positions",positions},{"isKeyframe",index>=0},
                              {"revision",id},{"applied",false},
                              {"morph",style == WavetableComponent::kNone ? "hold" :
                                  mode == WaveSource::kTime ? "time" : "spectral"},
                              {"cubic",style == WavetableComponent::kCubic}};
                if (index < 0 && ! morph.empty() && ! change)
                { error = "select a keyframe for a morph-only change"; return; }
                std::vector<wave_design::Frame> prepared;
                if (batch)
                {
                    error = wave_design::recipe (source, index, request.at ("recipe"), prepared, result);
                    if (! error.empty()) return;
                    data = prepared.front();
                }
                error = wave_design::spectrum (request, data, result);
                if (op == "get") result["renderedFrames"] = renderedFrames (slot);
                if (! error.empty() || op != "set" || (batch && result.at ("changedKeys") == 0)) return;

                error = editWave (processor, *creator, [&] {
                    if (batch)
                    {
                        for (int i = 0; i < (int) prepared.size(); ++i)
                        {
                            auto* frame = source.getWaveFrame (index+i);
                            std::copy (prepared[i].begin(), prepared[i].end(), frame->time_domain);
                            frame->toFrequencyDomain();
                        }
                    }
                    else if (change)
                    {
                        auto* key = insert ? static_cast<WaveSourceKeyframe*> (source.insertNewKeyframe (pos))
                                           : source.getKeyframe (index);
                        auto* frame = key->wave_frame();
                        std::copy (data.begin(), data.end(), frame->time_domain);
                        frame->toFrequencyDomain();
                    }
                    source.setInterpolationMode (mode);
                    source.setInterpolationStyle (style);
                    creator->render();
                });
                if (! error.empty()) return;
                result["revision"] = wave_design::revision (source, slot, group);
                result["renderedFrames"] = renderedFrames (slot);
                result["applied"] = true;
                if (insert)
                {
                    result["isKeyframe"] = true;
                    result["positions"].push_back (pos);
                    std::sort (result["positions"].begin(), result["positions"].end());
                }
            })) return fail ("wave frame failed or timed out");
            if (! error.empty()) return fail (error);
            return reply (result, envelope);
        }

        const bool apply = action == "wavetable_apply";
        if (action == "wavetable_generate" || apply)
        {
            if (! request.count ("slot") || ! request["slot"].is_number_integer()
                || request["slot"] < 0 || request["slot"] > 2)
                return fail ("slot 0..2 required");
            const int slot = request["slot"].get<int>();
            Json table;
            const bool warp = apply && local && local->warp;
            auto& pending = warp ? local->ticket : pendingAudition;
            const Json* recipe = &request;
            if (apply)
            {
                if (! pending.is_object() || pending.at ("slot") != slot
                    || ! request.count ("auditionId") || request.at ("auditionId") != pending.at ("id"))
                    return fail ("unknown or superseded audition", "STALE_AUDITION");
                const auto& recipes = pending.at ("recipes");
                if (! request.count ("index") || ! request.at ("index").is_number_integer()
                    || request.at ("index") < 1 || request.at ("index") > (int) recipes.size())
                    return fail ("choose a candidate index from the audition", "BAD_ARGUMENT");
                recipe = &recipes.at (request.at ("index").get<int>() - 1);
            }
            if (warp)
                table = erra_analysis::warpedTable (pending.at ("source"), recipe->at ("power").get<double>());
            else if (! wave_design::generate (*recipe, table))
                return fail ("expected 1..128 nonzero spectrum weights in [-1,1]; use frames=1 or endHarmonics with 2..256 frames");
            Json b;
            std::string generationError;
            bool stale = false, busy = false;
            if (! onMessageThread ([&] {
                if (apply)
                {
                    auto& src = processor.engine();
                    const auto sources = erra_analysis::sourceIds (src);
                    erra_analysis::AnalysisSnapshot::Tables buffers;
                    erra_analysis::AnalysisSnapshot current (buffers);
                    const juce::ScopedTryLock guard (processor.getCallbackLock());
                    if (! guard.isLocked() || processor.isSuspended()) { busy = true; return; }
                    current.captureControls (src);
                    const double bpm = current.renderTempo (processor.uiBpm()).bpm;
                    stale = pending.at ("guard") != erra_analysis::auditionGuard (
                        current, sources, src.getPresetName(), juce::roundToInt (processor.getSampleRate()), bpm);
                    if (stale) return;
                }
                auto* creator = processor.engine().getWavetableCreator (slot);
                if (! creator) return;
                generationError = editWave (processor, *creator, [&] {
                    creator->jsonToState (table);
                    b = Json{{"generated", true}, {"oscillator", slot + 1}, {"name", table["name"]},
                             {"keyframes", (int) table["groups"][0]["components"][0]["keyframes"].size()},
                             {"renderedFrames", renderedFrames (slot)}};
                });
            })) return fail ("wavetable generation failed or timed out");
            if (busy) return fail ("instrument busy", "PATCH_BUSY");
            if (apply) pending = nullptr;
            if (stale) return fail ("instrument changed; audition again", "STALE_AUDITION");
            if (! generationError.empty()) return fail (generationError);
            if (apply && ! b.is_null()) b["applied"] = true;
            if (b.is_null()) return fail ("wavetable generation unavailable");
            return reply (b, envelope);
        }

        if (action == "wavetable_status")
        {
            // Hash rendered frames, independent of file names, on the same thread
            // that edits them. This is a local comparison id, not a file digest.
            Json slots = Json::array();
            if (! onMessageThread ([&] {
                for (int i = 0; i < 3; ++i)
                {
                    auto* table = processor.engine().getWavetable (i);
                    if (table == nullptr)
                        continue;
                    juce::uint64 hash = 14695981039346656037ULL;
                    for (int frame = 0; frame < table->numFrames(); ++frame)
                    {
                        const auto* data = table->getBuffer (frame);
                        const auto* bytes = reinterpret_cast<const unsigned char*> (data);
                        for (size_t j = 0; j < sizeof (*data) * vital::Wavetable::kWaveformSize; ++j)
                            hash = (hash ^ bytes[j]) * 1099511628211ULL;
                    }
                    slots.push_back (Json{{"slot", i}, {"oscillator", i + 1},
                                          {"name", table->getName()}, {"frames", table->numFrames()},
                                          {"renderId", juce::String::toHexString ((juce::int64) hash).toStdString()}});
                }
            }))
                return fail ("wavetable status failed or timed out");
            return reply (Json{{"oscillators", slots}}, envelope);
        }

        const juce::File root = lib.equalsIgnoreCase ("serum")     ? ErraSynthAudioProcessor::serumPresetsDir()
                              : lib.equalsIgnoreCase ("serum2")    ? ErraSynthAudioProcessor::serum2PresetsDir()
                              : lib.equalsIgnoreCase ("vital")     ? ErraSynthAudioProcessor::vitalPresetsDir()
                              : lib.equalsIgnoreCase ("errasynth") ? ErraSynthAudioProcessor::erraSynthContentDir()
                              : juce::File();
        if (root.getFullPathName().isEmpty())
            return fail ("library '" + library + "' has no folder (set it in SETTINGS or check the default location)");

        auto resolve = [&] (const std::string& rel) -> juce::File
        {
            juce::File f = root;
            juce::StringArray parts;
            parts.addTokens (juce::String (rel).replaceCharacter ('\\', '/'), "/", "");
            for (const auto& p : parts)
            {
                if (p.isEmpty() || p == ".")
                    continue;
                if (p == "..")
                    return juce::File();
                f = f.getChildFile (p);
            }
            return f;
        };

        if (action == "list")
        {
            juce::File dir = root;
            if (request.count ("path") && request["path"].is_string())
            {
                dir = resolve (request["path"].get<std::string>());
                if (dir.getFullPathName().isEmpty() || ! dir.isDirectory())
                    return fail ("no such folder in library");
            }

            Json dirs = Json::array(), files = Json::array();
            juce::Array<juce::File> found;
            dir.findChildFiles (found, juce::File::findFilesAndDirectories, false);
            for (auto& f : found)
            {
                if (f.isDirectory())
                    dirs.push_back (f.getFileName().toStdString());
                else
                    files.push_back (Json { { "name", f.getFileName().toStdString() },
                                            { "bytes", (int64) f.getSize() } });
            }
            std::sort (dirs.begin(), dirs.end());
            std::sort (files.begin(), files.end(),
                       [] (const Json& a, const Json& b) { return a["name"] < b["name"]; });

            Json b;
            b["library"] = library;
            b["root"] = root.getFullPathName().toStdString();
            b["dirs"] = dirs;
            b["files"] = files;
            return reply (b, envelope);
        }

        if (action == "wavetables")
        {
            // Serum keeps tables under Tables/; vital's are .vitaltable files
            // anywhere in its library. Recursive, capped, reported relative to
            // the library root - the same paths the load action consumes back.
            const int cap = 300;
            juce::File base = root;
            if (request.count ("path") && request["path"].is_string())
            {
                base = resolve (request["path"].get<std::string>());
                if (base.getFullPathName().isEmpty() || ! base.isDirectory())
                    return fail ("no such folder in library");
            }
            // errasynth lists its own tables (.errawt, plus the .vitaltable files
            // from before the envelope existed), the Vital library's, and the
            // .wav one-shots that load like a table - the three things
            // wavetable_load accepts back.
            //
            // Two passes, our own format first.  One pass over the union with a
            // cap sorts .errawt wherever its name falls alphabetically, and an
            // imported Serum/Vital library puts a few hundred .wav tables in
            // Wavetables/Serum1, Serum2, Vital - all of which sort ahead of most
            // user names.  So the tables this build actually writes were the
            // first thing the cap cut, which is the one group that must not go
            // missing.  Ordered rather than merely prioritised: each group keeps
            // its own sort, and the listing as a whole still reads A-Z.
            const bool ours = lib.equalsIgnoreCase ("errasynth");
            juce::Array<juce::File> found;
            if (ours)
            {
                base.findChildFiles (found, juce::File::findFiles, true, "*.errawt");
                juce::Array<juce::File> foreign;
                base.findChildFiles (foreign, juce::File::findFiles, true,
                                     "*.vitaltable;*.wav");
                found.addArray (foreign);
            }
            else
            {
                const char* pattern = lib.equalsIgnoreCase ("vital") ? "*.vitaltable" : "*.wav";
                base.findChildFiles (found, juce::File::findFiles, true, pattern);
            }

            // Sort inside each group, then concatenate: the cap has to be applied
            // after the ordering, otherwise it cuts by whatever order the
            // directory walk happened to produce.
            Json tables = Json::array();
            for (auto& f : found)
                tables.push_back (f.getRelativePathFrom (root)
                                      .replaceCharacter ('\\', '/').toStdString());

            if (ours)
            {
                Json ourTables = Json::array(), others = Json::array();
                for (auto& t : tables)
                {
                    const std::string s = t.get<std::string>();
                    if (juce::String (s).endsWithIgnoreCase (".errawt"))
                        ourTables.push_back (s);
                    else
                        others.push_back (s);
                }
                std::sort (ourTables.begin(), ourTables.end());
                std::sort (others.begin(), others.end());
                tables = Json::array();
                for (auto& t : ourTables)
                    tables.push_back (t);
                for (auto& t : others)
                    tables.push_back (t);
            }
            else
            {
                std::sort (tables.begin(), tables.end());
            }

            for (const auto* key : { "offset", "limit" })
                if (request.count (key) && (! request[key].is_number_integer()
                    || request[key] < 0 || request[key] > 2147483647))
                    return fail ("expected nonnegative integer offset/limit");
            if (request.count ("query") && ! request["query"].is_string())
                return fail ("expected a text query");
            const int offset = request.value ("offset", 0);
            const int limit = request.value ("limit", cap);
            if (limit < 1 || limit > cap)
                return fail ("limit must be 1..300");
            const juce::String query (request.value ("query", std::string()));
            const auto rank = request.value ("rank", std::string());
            if (! rank.empty() && rank != "bright" && rank != "dark" && rank != "moving")
                return fail ("rank must be bright, dark or moving");
            Json metrics = Json::object();
            int skipped = 0;
            if (! rank.empty())
            {
                juce::AudioFormatManager formats;
                formats.registerBasicFormats();
                juce::dsp::FFT fft (11);
                std::vector<std::pair<double, std::string>> ranked;
                for (const auto& t : tables)
                {
                    const auto rel = t.get<std::string>();
                    if (query.isNotEmpty() && ! juce::String (rel).containsIgnoreCase (query)) continue;
                    wave_design::Features f;
                    bool measured = false;
                    try { measured = wave_design::measure (resolve (rel), formats, fft, f); }
                    catch (const std::exception&) {}
                    if (! measured) { ++skipped; continue; }
                    if (rank == "moving" && f.movement < 1e-6) continue;
                    const double score = rank == "moving" ? -f.movement
                                       : rank == "dark" ? f.centroid : -f.centroid;
                    ranked.emplace_back (score, rel);
                    metrics[rel] = Json{{"centroidHarmonic", f.centroid}, {"movement", f.movement},
                                        {"sourceFrames", f.frames}};
                }
                std::sort (ranked.begin(), ranked.end());
                tables = Json::array();
                for (const auto& item : ranked) tables.push_back (item.second);
            }
            Json page = Json::array();
            int total = 0;
            for (const auto& t : tables)
            {
                if (query.isNotEmpty() && ! juce::String (t.get<std::string>()).containsIgnoreCase (query))
                    continue;
                if (total >= offset && (int) page.size() < limit)
                    page.push_back (t);
                ++total;
            }
            const int next = offset + (int) page.size();
            Json b;
            b["library"] = library;
            b["count"] = (int) page.size();
            b["total"] = total;
            b["offset"] = offset;
            b["truncated"] = next < total;
            if (next < total)
                b["nextOffset"] = next;
            if (! rank.empty())
            {
                b["rank"] = rank;
                b["skipped"] = skipped;
                b["features"] = Json::object();
                for (const auto& t : page)
                {
                    const auto key = t.get<std::string>();
                    b["features"][key] = metrics[key];
                }
            }
            b["tables"] = std::move (page);
            return reply (b, envelope);
        }

        if (action == "wavetable_load")
        {
            if (! request.count ("path") || ! request["path"].is_string())
                return fail ("missing 'path'");
            const juce::File file = resolve (request["path"].get<std::string>());
            if (file.getFullPathName().isEmpty() || ! file.existsAsFile())
            {
                const juce::String asked = juce::String (request.value ("path", ""));
                // Suggest from the folder the caller was aiming at, not from
                // the library root: a wavetable sits a level or two down and
                // the root holds nothing that resembles it.
                juce::File dir = file.getParentDirectory();
                if (dir.getFullPathName().isEmpty() || ! dir.isDirectory())
                    dir = root;
                const juce::String near
                    = filesNear (dir, juce::File (asked).getFileNameWithoutExtension());
                juce::String msg = "no such wavetable: " + asked;
                if (near.isNotEmpty())
                    msg << "; did you mean: " << near;
                else
                    msg << "; list the library rather than guessing at paths";
                return fail (msg.toStdString());
            }

            int slot = 0;
            if (request.count ("slot") && request["slot"].is_number())
                slot = std::clamp (request["slot"].get<int>(), 0, 2);

            // The swap happens on the message thread (the same rule as preset
            // load): the oscillators read the creator from the audio thread.
            bool okLoad = false;
            int frames = 0;
            std::string err, name;
            {
                if (! onMessageThread ([this, file, slot, &okLoad, &err, &name, &frames, renderedFrames]
                {
                    json wt;
                    if (errawt::isJsonTableExtension (file))
                    {
                        json doc;
                        try { doc = json::parse (file.loadFileAsString().toStdString()); }
                        catch (const std::exception&) { doc = json(); }
                        if (! errawt::unwrapOnLoad (doc, wt))
                            err = (juce::String ("not a valid wavetable file (")
                                   + file.getFileExtension()
                                   + "): expected a groups array or an "
                                     "errasynth.wavetable envelope").toStdString();
                    }
                    else
                    {
                        if (! fxp2vital::wavetableToJson (file, file.getFileNameWithoutExtension(), wt))
                            err = "could not read the .wav as a wavetable (needs 2048-sample frames)";
                    }
                    if (err.empty())
                    {
                        name = wt.value ("name", std::string());
                        auto* creator = processor.engine().getWavetableCreator (slot);
                        if (creator == nullptr)
                            err = "no wavetable slot " + std::to_string (slot);
                        else
                        {
                            err = editWave (processor, *creator, [&] { creator->jsonToState (wt); });
                            okLoad = err.empty();
                            if (okLoad) frames = renderedFrames (slot);
                        }
                    }
                }, 15000))
                    return fail ("wavetable load failed or timed out");
            }
            if (! okLoad)
                return fail (err);

            Json b;
            b["loaded"] = true;
            b["library"] = library;
            b["renderedFrames"] = frames;
            b["oscillator"] = slot + 1;
            b["rel"] = request["path"];
            b["slot"] = slot;
            b["name"] = name;
            b["file"] = file.getFileName().toStdString();
            return reply (b, envelope);
        }

        if (action == "wavetable_save")
        {
            // The counterpart to wavetable_load, and the only way a headless or
            // scripted session can put a table into the library - the editor's
            // right-click menu was the only writer before this.
            //
            // Writes through the same errawt::writeTable the UI uses, so the
            // no-overwrite rule and the envelope cannot diverge.  'name' wins
            // over whatever the table is currently called, because that is the
            // reason to pass it; omit it and the engine's own name is used.
            int slot = 0;
            if (request.count ("slot") && request["slot"].is_number())
                slot = std::clamp (request["slot"].get<int>(), 0, 2);

            juce::String wanted;
            if (request.count ("name") && request["name"].is_string())
                wanted = juce::String (request["name"].get<std::string>()).trim();

            juce::File written;
            juce::String tableName;
            std::string err;
            {
                if (! onMessageThread ([&]
                {
                    auto* creator = processor.engine().getWavetableCreator (slot);
                    if (creator == nullptr)
                    {
                        err = "no wavetable slot " + std::to_string (slot);
                        return;
                    }

                    json state = creator->stateToJson();
                    tableName = wanted.isNotEmpty()
                                    ? wanted
                                    : juce::String (state.value ("name", std::string()));
                    if (wanted.isNotEmpty())
                        state["name"] = wanted.toStdString();

                    written = errawt::writeTable (
                        ErraSynthAudioProcessor::erraSynthWavetablesDir(),
                        tableName, state);
                }, 15000))
                    return fail ("wavetable save failed or timed out");
            }
            if (! err.empty())
                return fail (err);
            if (written.getFullPathName().isEmpty())
                return fail ("could not write the wavetable");

            Json b;
            b["saved"] = true;
            b["slot"] = slot;
            b["name"] = tableName.toStdString();
            b["file"] = written.getFileName().toStdString();
            b["path"] = written.getFullPathName().toStdString();
            // 'path' is absolute and wavetable_load does not take absolute paths
            // (resolve() walks the pieces under the library root and refuses
            // '..'), so a caller that wants to read back what it just wrote needs
            // the library-relative form - the same strings the 'wavetables'
            // listing hands out.
            b["rel"] = written.getRelativePathFrom (root)
                               .replaceCharacter ('\\', '/').toStdString();
            return reply (b, envelope);
        }

        if (action == "preset_read")
        {
            if (! request.count ("path") || ! request["path"].is_string())
                return fail ("missing 'path'");
            const juce::File file = resolve (request["path"].get<std::string>());
            if (file.getFullPathName().isEmpty() || ! file.existsAsFile())
            {
                const juce::String asked = juce::String (request.value ("path", ""));
                juce::File dir = file.getParentDirectory();
                if (dir.getFullPathName().isEmpty() || ! dir.isDirectory())
                    dir = root;
                const juce::String near
                    = filesNear (dir, juce::File (asked).getFileNameWithoutExtension());
                juce::String msg = "no such preset: " + asked;
                if (near.isNotEmpty())
                    msg << "; did you mean: " << near;
                else
                    msg << "; list the library rather than guessing at paths";
                return fail (msg.toStdString());
            }

            Json b;

            //  Style and tags come from the scan, not from a second copy of the
            //  rules: `preset list` and the browser both read the scan, and a
            //  value derived twice could disagree with the column the user is
            //  looking at, which is worse than having none.  Files outside every
            //  root simply get nothing here.
            auto addScanMeta = [&file] (Json& out)
            {
                for (const auto& e : ErraSynthAudioProcessor::scanPresetLibrary())
                {
                    if (e.file != file)
                        continue;

                    out["style"] = e.style.toStdString();
                    out["styleFrom"] = e.styleFrom == ErraSynthAudioProcessor::PresetEntry::styleInFile ? "file"
                                     : e.styleFrom == ErraSynthAudioProcessor::PresetEntry::styleFromPath ? "path"
                                     : "none";
                    if (! e.tags.isEmpty())
                        out["tags"] = e.tags.joinIntoString (",").toStdString();
                    if (e.descriptionFull.isNotEmpty())
                        out["notes"] = e.descriptionFull.toStdString();
                    return;
                }
            };

            if (file.hasFileExtension (".vital") || file.hasFileExtension (".json")
                || file.hasFileExtension (".errasynth"))
            {
                json state;
                try { state = json::parse (file.loadFileAsString().toStdString()); }
                catch (const std::exception&) { return fail ("could not parse the preset file"); }
                if (! state.is_object())
                    return fail ("not a vital state document");

                b["format"] = file.hasFileExtension (".errasynth") ? "errasynth" : "vital";
                b["name"] = file.getFileNameWithoutExtension().toStdString();
                b["author"] = state.value ("author", "");

                //  ---- what this preset *is*, not everything it contains ------
                //  This used to answer with the whole `settings` object: 850
                //  scalars, 176 KB to 830 KB on disk, which the page then cut at
                //  16000 characters. The cut cannot land anywhere useful -
                //  clipToolResult shortens arrays, and `settings` is an object,
                //  so it fell through to a byte-wise slice and the reply was not
                //  even valid JSON. A model reading our own presets saw 856
                //  default values, an empty wavetable list, no matrix and no
                //  notes.
                //
                //  Three separate faults were stacked there. The dump (fixed by
                //  the difference below). The layer (`modulations` and
                //  `wavetables` live inside `settings`, not beside it - the
                //  `state.count(...)` this replaced asked the top level and was
                //  therefore always empty). And the notes, which sat behind the
                //  dump and so were always the first thing cut.
                //
                //  Key order cannot be used to protect them: control replies are
                //  nlohmann::json, which is a std::map, so `dump()` prints keys
                //  alphabetically no matter what order they were inserted in.
                //  The guarantee has to come from the size instead: a difference
                //  against the table's defaults is 9 to 70 entries on the presets
                //  measured here, which is a couple of KB even with the notes.
                const bool full = request.value ("full", false);

                const json* settings = nullptr;
                if (state.count ("settings") && state["settings"].is_object())
                    settings = &state["settings"];

                if (settings == nullptr)
                {
                    addScanMeta (b);
                    return reply (b, envelope);
                }

                if (full)
                {
                    b["settings"] = *settings;      // already display-domain
                    b["full"] = true;
                }
                else
                {
                    Json nondefault = Json::object();
                    int defaulted = 0;
                    int unlisted = 0;

                    for (auto it = settings->begin(); it != settings->end(); ++it)
                    {
                        const std::string& name = it.key();

                        //  The matrix is reported once, under `modulations`,
                        //  with the source and destination that give its numbers
                        //  a meaning. Its own amount/bipolar/... scalars would be
                        //  the same fact without the two fields that say what it
                        //  does.
                        if (juce::String (name).startsWith ("modulation_"))
                            continue;

                        const Json& v = it.value();
                        if (! v.is_number() && ! v.is_boolean())
                            continue;               // lfos / wavetables / sample

                        const vital::ValueDetails* d = detailsFor (name);
                        if (d == nullptr)
                        {
                            //  No table entry means no default to compare
                            //  against, so this value cannot be classified. It
                            //  is counted rather than guessed at: reporting it as
                            //  "changed" would invent a home it never left.
                            ++unlisted;
                            continue;
                        }

                        const double value = v.is_boolean() ? (v.get<bool>() ? 1.0 : 0.0)
                                                            : v.get<double>();
                        const double home = d->default_value;
                        const double tolerance = std::max (1.0e-6, std::abs (home) * 0.02);
                        if (std::abs (value - home) <= tolerance)
                        {
                            ++defaulted;
                            continue;
                        }

                        //  Four decimals is past what any control reads back and
                        //  turns 0.550000011920929 into 0.55, which is the number
                        //  the panel shows and the number `set` takes.
                        nondefault[name] = std::round (value * 10000.0) / 10000.0;
                    }

                    b["nondefault"] = nondefault;
                    b["defaulted"] = defaulted;
                    if (unlisted > 0)
                        b["unlisted"] = unlisted;
                }

                //  Named tables only: a wavetable in the document is a generator
                //  description with its frames inlined, which is where the 830 KB
                //  comes from. The name is what a caller can look up.
                Json wts = Json::array();
                if (settings->count ("wavetables") && (*settings)["wavetables"].is_array())
                    for (const auto& t : (*settings)["wavetables"])
                        if (t.is_object() && t.count ("name") && t["name"].is_string())
                        {
                            const std::string tableName = t["name"].get<std::string>();
                            if (std::find (wts.begin(), wts.end(), tableName) == wts.end())
                                wts.push_back (tableName);
                        }
                b["wavetables"] = wts;

                //  The matrix, with the numbers that belong to it. `slot` is 1
                //  based like mod_list and mod_curve, and it is the only number
                //  in here: two spellings of the same index is how a caller ends
                //  up editing the connection next door.
                //
                //  An empty slot is the engine's normal state (64 of them always
                //  exist), so only slots holding both a source and a destination
                //  are reported.
                Json mods = Json::array();
                if (settings->count ("modulations") && (*settings)["modulations"].is_array())
                {
                    const auto& slots = (*settings)["modulations"];
                    for (std::size_t i = 0; i < slots.size(); ++i)
                    {
                        const Json& m = slots[i];
                        if (! m.is_object())
                            continue;

                        const std::string src = m.value ("source", std::string());
                        const std::string dst = m.value ("destination", std::string());
                        if (src.empty() || dst.empty())
                            continue;

                        const std::string prefix = "modulation_" + std::to_string (i + 1) + "_";
                        const auto field = [&settings, &prefix] (const char* tail) -> double
                        {
                            auto it = settings->find (prefix + tail);
                            if (it == settings->end() || ! it.value().is_number())
                                return 0.0;
                            return it.value().get<double>();
                        };

                        Json entry;
                        entry["slot"] = (int) i + 1;
                        entry["source"] = src;
                        entry["destination"] = dst;
                        entry["amount"] = std::round (field ("amount") * 10000.0) / 10000.0;
                        //  Only the two that change what the connection means.
                        //  "stereo" and the curve power are shape, not identity.
                        if (field ("bipolar") > 0.5) entry["bipolar"] = true;
                        if (field ("bypass") > 0.5)  entry["bypass"] = true;
                        mods.push_back (entry);
                    }
                }
                b["modulations"] = mods;

                addScanMeta (b);
                return reply (b, envelope);
            }

            // .fxp: both Serum generations wear the CcnK shell, so the order
            // matters. Serum 2's reader checks the XferJson magic and refuses
            // anything else, while the Serum 1 reader happily accepts any
            // well-formed CcnK - so Serum 2 first, Serum 1 as the fallback.
            serum2::Patch p2;
            if (serum2::parse (file, p2) && p2.ok)
            {
                b["format"] = "serum2-fxp";
                b["name"] = file.getFileNameWithoutExtension().toStdString();
                b["meta"] = p2.meta;

                // plainParams is already the difference from the default, so
                // every module's block is exactly the intent of the patch.
                Json modules = Json::object();
                for (auto it = p2.state.begin(); it != p2.state.end(); ++it)
                    if (it.value().is_object())
                    {
                        Json pp = p2.plainParams (it.key());
                        if (! pp.empty())
                            modules[it.key()] = pp;
                    }
                b["modules"] = modules;
                addScanMeta (b);
                return reply (b, envelope);
            }

            serum::Preset sp;
            if (serum::parse (file, sp))
            {
                b["format"] = "serum1-fxp";
                b["name"] = sp.name.toStdString();

                // Only the parameters that left home, in display units: what
                // stayed at its default is not what the preset is about.
                const int nNames = (int) (sizeof (serum_tables::kParamNames) / sizeof (serum_tables::kParamNames[0]));
                const int nRanges = (int) (sizeof (serum_tables::kParamRanges) / sizeof (serum_tables::kParamRanges[0]));
                Json params = Json::object();
                for (const auto& [idx, raw] : sp.p)
                {
                    if (idx >= nNames)
                        continue;
                    double display = raw;
                    double spread = 1.0;
                    if (idx < nRanges)
                    {
                        const auto& r = serum_tables::kParamRanges[idx];
                        display = r.lo + (r.hi - r.lo) * raw;
                        spread = r.hi - r.lo;
                        if (std::abs (display - r.def) < spread * 0.02)
                            continue;
                    }
                    params[serum_tables::kParamNames[idx]] = std::round (display * 100.0) / 100.0;
                }
                b["nondefault"] = params;
                if (sp.wtPathA.isNotEmpty()) b["wavetable_a"] = sp.wtPathA.toStdString();
                if (sp.wtPathB.isNotEmpty()) b["wavetable_b"] = sp.wtPathB.toStdString();
                if (sp.noiseRef.isNotEmpty()) b["noise"] = sp.noiseRef.toStdString();

                Json mods = Json::array();
                for (const auto& m : sp.modSlots)
                    if (m.active())
                        mods.push_back (Json { { "slot", m.slot }, { "source", m.source },
                                               { "dest", m.dest }, { "amount", m.amount } });
                b["modulations"] = mods;
                addScanMeta (b);
                return reply (b, envelope);
            }

            return fail ("could not read " + file.getFileName().toStdString()
                         + " as a serum 1 fxp, serum 2 fxp or vital preset");
        }

        return fail ("unknown library action (list | wavetables | wavetable_status | wavetable_frame | wavetable_generate | wavetable_load | "
                     "wavetable_save | preset_read)");
    }

    return {};
}

namespace
{
    using State = osai::AssetState;
    using StatePtr = std::shared_ptr<const State>;

    Json sampleControls (ErraSynthAudioProcessor& processor)
    {
        Json values = Json::object();
        auto& controls = controlsOf (processor);
        for (const char* key : osai::TurnAssets::sampleKeys)
        {
            const auto it = controls.find (key);
            if (it == controls.end() || ! it->second) return {};
            values[key] = it->second->value();
        }
        return values;
    }

    // The native preset codec quantises sample audio to 16 bits. Preserve
    // the single-zone PCM verbatim instead. Multi-zone maps are not replaceable
    // from selectedSamples(), so they deliberately get no inverse.
    StatePtr readSample (vital::Sample* s)
    {
        if (! s || s->zoneCount() != 1 || s->selectedZone() != 0) return {};
        const int n = s->zoneSampleLength (0);
        const bool stereo = s->selectedStereo();
        if (n <= 0 || (size_t) n * (stereo ? 2 : 1) * sizeof (float) > osai::TurnAssets::limit)
            return {};
        const auto& z = s->zone (0);
        const auto& e = z.edit;
        auto state = std::make_shared<State>();
        state->revision = s->getBankVersion();
        state->data = Json { { "name", s->getName() }, { "file", s->getLastBrowsedFile() },
            { "zone", z.name }, { "low", z.low_key }, { "high", z.high_key },
            { "root", z.root }, { "gain", z.gain }, { "rate", s->sampleRate() },
            { "fine_tune_cents", z.fine_tune_cents }, { "pan_offset", z.pan_offset },
            { "stereo", stereo }, { "length", n },
            { "edit", Json::array ({ e.in, e.out, e.fade_in, e.fade_out, e.level_db,
                                      e.curve_in, e.curve_out }) } }.dump();
        state->pcm.resize ((size_t) n * (stereo ? 2 : 1));
        std::copy_n (s->selectedSamples (false), n, state->pcm.begin());
        if (stereo) std::copy_n (s->selectedSamples (true), n, state->pcm.begin() + n);
        return state;
    }

    bool writeSample (ErraSynthAudioProcessor& p, const State& state)
    {
        const auto d = Json::parse (state.data);
        auto* s = p.engine().getSample();
        vital::Sample::ZoneSpec spec;
        spec.length = d.at ("length").get<int>();
        const bool stereo = d.at ("stereo").get<bool>();
        if (! s || s->zoneCount() != 1 || spec.length <= 0
            || state.pcm.size() != (size_t) spec.length * (stereo ? 2 : 1)) return false;
        spec.left = state.pcm.data();
        if (stereo) spec.right = spec.left + spec.length;
        spec.sample_rate = d.at ("rate").get<int>();
        spec.name = d.at ("zone").get<std::string>();
        spec.low_key = d.at ("low").get<int>();
        spec.high_key = d.at ("high").get<int>();
        spec.root = d.at ("root").get<int>();
        spec.gain = d.at ("gain").get<float>();
        spec.fine_tune_cents = d.at ("fine_tune_cents").get<float>();
        spec.pan_offset = d.at ("pan_offset").get<float>();
        const auto e = d.at ("edit").get<std::vector<float>>();
        if (e.size() != 7) return false;
        spec.edit = { e[0], e[1], e[2], e[3], e[4], e[5], e[6] };
        const auto name = d.at ("name").get<std::string>();
        const auto file = d.at ("file").get<std::string>();
        p.beginSampleGesture();
        const juce::ScopeGuard end { [&] { p.endUndoGesture(); } };
        p.stopSamplePreview();
        if (s->replaceZones ({ spec }) != 1) return false;
        s->setName (name);
        s->setLastBrowsedFile (file);
        p.refreshGui();
        return true;
    }

    // Called only on the message thread under patchCommandLock.
    StatePtr readAsset (ErraSynthAudioProcessor& p, const std::string& key) try
    {
        if (key == "sample") return readSample (p.engine().getSample());
        auto state = std::make_shared<State>();
        if (key.size() == 5 && key.compare (0, 4, "LFO ") == 0 && key[4] >= '1' && key[4] <= '8')
        {
            auto* line = p.engine().getLfoSource (key[4] - '1');
            if (! line) return {};
            state->revision = line->getRenderCount();
            state->data = line->stateToJson().dump();
            return state;
        }
        if (key.find ("curve ") == 0)
        {
            const int slot = std::stoi (key.substr (6));
            auto& bank = p.engine().getModulationBank();
            if (slot < 1 || (size_t) slot > bank.numConnections()) return {};
            auto* link = bank.atIndex (slot - 1);
            const auto curve = p.modulationCurve (slot);
            if (! link || ! curve.slot || link->source_name.empty() || link->destination_name.empty())
                return {};
            Json points = Json::array();
            for (const auto& pt : curve.points)
                points.push_back (Json::array ({ pt.x, pt.y, pt.power }));
            state->revision = curve.revision;
            state->data = Json { { "slot", slot }, { "generation", p.routeGeneration (slot) },
                { "source", link->source_name },
                { "destination", link->destination_name }, { "smooth", curve.smooth },
                { "linear", curve.linear }, { "points", points } }.dump();
            return state;
        }
        if (key.size() != 5 || key.compare (0, 4, "OSC ") != 0
            || key.back() < '1' || key.back() > '3') return {};
        const int slot = key.back() - '1';
        auto* table = p.engine().getWavetable (slot);
        auto* creator = p.engine().getWavetableCreator (slot);
        if (! table || ! creator) return {};
        state->revision = table->getVersion();
        auto data = creator->stateToJson();
        if (! data.at ("groups").is_array() || data.at ("groups").empty()) return {};
        state->data = data.dump();
        if (state->bytes() > osai::TurnAssets::limit) return {};
        return state;
    }
    catch (...) { return {}; }
}

juce::String ControlServer::editAiAsset (osai::TurnAssets& assets, const nlohmann::json& request, LocalAudition* local)
{
    juce::String result;
    const bool ran = onMessageThread ([&]
    {
        const juce::ScopedTryLock lock (patchCommandLock);
        if (! lock.isLocked() || processor.isSuspended())
        {
            result = fail ("instrument busy", "PATCH_BUSY");
            return;
        }
        std::string key;
        if (request.value ("cmd", "") == std::string ("mod"))
        {
            // Resolve the original pair through the same name normaliser as
            // the writer. Invalid requests must not mutate another slot.
            auto query = request;
            query["op"] = "get";
            const auto reply = Json::parse (dispatchLocal (query.dump()).toStdString());
            if (! reply.value ("ok", false)) { result = reply.dump(); return; }
            if (request.value ("action", "") == std::string ("lfo_shape"))
                key = "LFO " + std::to_string (reply.at ("lfo").get<int>());
            else
                key = "curve " + std::to_string (reply.at ("slot").get<int>());
        }
        else key = "OSC " + std::to_string (1 + std::clamp (request.value ("slot", 0), 0, 2));
        const auto before = readAsset (processor, key);
        result = local && local->warp ? handleLibrary (request, Json::object(), local)
                                      : dispatchLocal (request.dump());
        const auto after = readAsset (processor, key);
        if (before && after && before->revision == after->revision && before->same (*after)) return;
        if ((before && after) || Json::parse (result.toStdString()).value ("ok", false))
            assets.record (instanceId().toStdString(), key, before, after);
    });
    if (! ran || result.isEmpty()) return R"({"ok":false,"error":"AI edit unavailable or busy"})";
    return result;
}

// Capture only a lightweight guard before asking for consent. Never retain
// audio while awaiting a provider. Reject a stale result before touching PCM.
nlohmann::json ControlServer::aiSampleStamp()
{
    Json stamp;
    if (! onMessageThread ([&]
    {
        const juce::ScopedTryLock lock (patchCommandLock);
        if (! lock.isLocked() || processor.isSuspended()) return;
        auto* s = processor.engine().getSample();
        const auto controls = sampleControls (processor);
        if (s && ! controls.empty())
            stamp = Json { { "bank", s->getBankVersion() }, { "zone", s->selectedZone() },
                { "session", processor.aiSession().generation() },
                { "name", s->getName() }, { "path", s->getLastBrowsedFile() },
                { "controls", controls }, { "instance", instanceId().toStdString() } };
    })) return {};
    return stamp;
}

// Snapshot at the actual landing, never across a consent dialog or network
// wait. onMessageThread cancels an unclaimed callback and joins a claimed one.
bool ControlServer::landAiSample (osai::TurnAssets& assets, const juce::File& file,
                                  const juce::String& name, const std::function<void (bool)>& snapshot,
                                  const nlohmann::json& expected)
{
    bool loaded = false;
    return onMessageThread ([&]
    {
        const juce::ScopedTryLock lock (patchCommandLock);
        if (! lock.isLocked() || processor.isSuspended()) return;
        if (! expected.is_null() && expected != aiSampleStamp()) return;
        snapshot (true);
        const auto before = readAsset (processor, "sample");
        const auto controls = sampleControls (processor);
        loaded = processor.loadSampleFile (file, name).isEmpty();
        if (loaded)
            assets.record (instanceId().toStdString(), "sample", before, readAsset (processor, "sample"), controls);
        snapshot (false);
    }, 30000) && loaded;
}

osai::AssetResult ControlServer::restoreAiAsset (const osai::AssetEdit& edit, int& revision) try
{
    using Result = osai::AssetResult;
    const juce::ScopedTryLock lock (patchCommandLock);
    if (! lock.isLocked() || ! juce::MessageManager::existsAndIsCurrentThread()
        || processor.isSuspended() || ! edit.before || ! edit.after) return Result::failed;
    if (edit.instance != instanceId().toStdString()) return Result::conflict;
    const auto current = readAsset (processor, edit.key);
    if (! current)
        return edit.key == "sample" || edit.key.find ("curve ") == 0
            ? Result::conflict : Result::failed;
    const bool sample = edit.key == "sample";
    if (current->same (*edit.before)
        && (! sample || sampleControls (processor) == edit.controlsBefore)) return Result::already;
    if (current->revision != edit.expected || ! current->same (*edit.after)) return Result::conflict;

    if (sample)
    {
        if (edit.controlsBefore.size() != 3 || edit.controlsAfter.size() != 3) return Result::failed;
        if (sampleControls (processor) != edit.controlsAfter) return Result::conflict;
        if (! writeSample (processor, *edit.before)) return Result::failed;
        // replaceZones publishes exactly once. Only compensate our own
        // publication, never a subsequent edit (even one with identical PCM).
        auto matchesSwap = [&] (const State& want, unsigned offset)
        {
            const auto live = readAsset (processor, "sample");
            return live && unsigned (live->revision) == unsigned (current->revision) + offset
                && live->same (want);
        };
        auto applyControls = [&] () -> bool
        {
            if (! matchesSwap (*edit.before, 1) || sampleControls (processor) != edit.controlsAfter)
                return false;
            if (edit.controlsAfter == edit.controlsBefore) return true;
            const Json batch { { "cmd", "setManyStrict" }, { "values", edit.controlsBefore } };
            const auto reply = Json::parse (dispatchLocal (batch.dump()).toStdString());
            return reply.value ("ok", false) && (! reply.count ("errors") || reply.at ("errors").empty())
                && sampleControls (processor) == edit.controlsBefore;
        };
        bool applied = false;
        try { applied = applyControls(); } catch (...) {}
        if (! applied)
        {
            // Leave automation alone. Allow retry only after reading back
            // both our second publication and the unchanged loader controls.
            if (matchesSwap (*edit.before, 1) && writeSample (processor, *current)
                && matchesSwap (*current, 2) && sampleControls (processor) == edit.controlsAfter)
                revision = processor.engine().getSample()->getBankVersion();
            return Result::failed;
        }
    }
    else if (edit.key.find ("LFO ") == 0)
    {
        // Restore native point data including the original name and any vertical
        // segments, which cannot be expressed by the strictly increasing writer.
        auto* line = processor.engine().getLfoSource (edit.key.back() - '1');
        if (! line) return Result::failed;
        const auto prior = Json::parse (edit.before->data);
        const auto error = editLfo (processor, *line, [&]
        {
            line->jsonToState (prior);
            if (line->stateToJson() != prior) throw std::runtime_error ("LFO did not round trip");
        });
        if (! error.empty()) return Result::failed;
    }
    else if (edit.key.find ("curve ") == 0)
    {
        auto prior = Json::parse (edit.before->data);
        auto live = Json::parse (current->data);
        for (const auto* field : { "slot", "generation", "source", "destination" })
            if (prior.at (field) != live.at (field)) return Result::conflict;
        prior["cmd"] = "mod";
        prior["action"] = "curve";
        prior["op"] = "set";
        if (! Json::parse (dispatchLocal (prior.dump()).toStdString()).value ("ok", false))
            return Result::failed;
    }
    else
    {
        auto* creator = processor.engine().getWavetableCreator (edit.key.back() - '1');
        const auto prior = Json::parse (edit.before->data);
        if (! creator || ! prior.at ("groups").is_array() || prior.at ("groups").empty())
            return Result::failed;
        const auto error = editWave (processor, *creator, [&]
        {
            creator->jsonToState (prior);
            if (creator->stateToJson() != prior) throw std::runtime_error ("wavetable did not round trip");
        });
        if (! error.empty()) return Result::failed;
    }

    const auto check = readAsset (processor, edit.key);
    if (! check || ! check->same (*edit.before)) return Result::failed;
    revision = check->revision;
    return Result::restored;
}
catch (...) { return osai::AssetResult::failed; }
