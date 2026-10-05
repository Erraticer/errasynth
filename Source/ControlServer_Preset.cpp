// // Loading and saving: import (.fxp / .SerumPreset / .vital), save
// (the live state out as .vital / .errasynth / Serum 1 .fxp), and
// the current preset name.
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

juce::String ControlServer::handlePreset (const Json& request, const Json& envelope)
{
    const std::string cmd = request.value ("cmd", std::string());

    // ---- preset ----
    if (cmd == "import")
    {
        const juce::String path (request.value ("path", std::string()));
        if (path.isEmpty())
            return fail ("missing 'path'");

        const juce::File file (path);
        if (! file.existsAsFile())
            return fail ("no such file: " + path);

        // Swap the engine's tables on the message thread. Doing it here on the
        // socket thread meant a preset load could replace - and free - a
        // wavetable while the editor's 20 Hz poll was reading the old one, which
        // is a use-after-free and takes the whole plugin down. The editor polls
        // from the message thread, so running the load there serialises them.
        bool okImport = false;
        {
            juce::WaitableEvent done;
            juce::MessageManager::callAsync ([this, &file, &okImport, &done]
            {
                okImport = processor.importPreset (file);
                done.signal();
            });
            if (! done.wait (30000))
                return fail ("preset import timed out");
        }

        Json b;
        b["imported"] = okImport;
        b["file"] = file.getFileName().toStdString();
        b["message"] = processor.lastImportMessage.toStdString();
        b["notes"] = stringArrayJson (processor.lastImportNotes);
        b["dropped"] = stringArrayJson (processor.lastImportDropped);
        b["missing"] = stringArrayJson (processor.lastImportMissing);
        if (! okImport) b["ok"] = false;
        return reply (b, envelope);
    }

    // The export side of "import": write the live state out in whichever
    // format the extension names (.vital / .errasynth / .fxp Serum 1). Same
    // message-thread marshalling, for the same reason - a save reads the
    // engine state the editor also reads.
    if (cmd == "save")
    {
        const juce::String path (request.value ("path", std::string()));
        if (path.isEmpty())
            return fail ("missing 'path'");

        juce::File file (path);
        juce::String ext = file.getFileExtension().toLowerCase();
        if (ext != ".vital" && ext != ".errasynth" && ext != ".fxp")
            file = file.withFileExtension ("vital");

        bool okSave = false;
        {
            juce::WaitableEvent done;
            juce::MessageManager::callAsync ([this, &file, &okSave, &done]
            {
                okSave = processor.savePreset (file);
                done.signal();
            });
            if (! done.wait (30000))
                return fail ("preset save timed out");
        }

        Json b;
        b["saved"] = okSave;
        b["file"] = file.getFullPathName().toStdString();
        b["message"] = processor.lastImportMessage.toStdString();
        if (! okSave) b["ok"] = false;
        return reply (b, envelope);
    }

    if (cmd == "preset")
    {
        // The AI page's study loop: list the user's preset library, load one
        // as a reference, then read its values with list/get. Same import
        // machinery as cmd "import", just addressed by name in the library.
        if (request.count ("action"))
        {
            const std::string action = request["action"].get<std::string>();

            if (action == "list")
            {
                const juce::File dir = ErraSynthAudioProcessor::erraSynthPresetsDir();
                if (! dir.isDirectory())
                    return fail ("preset dir does not exist: " + dir.getFullPathName());

                // One scanner for the whole program (scanPresetLibrary): the
                // browser and this command have to agree on what the library is,
                // or the AI studies a folder the user cannot see.
                const auto library = ErraSynthAudioProcessor::scanPresetLibrary();

                Json files = Json::array();
                for (const auto& f : library)
                    files.push_back (Json {
                        { "name", ErraSynthAudioProcessor::presetDisplayName (f).toStdString() },
                        { "path", f.getRelativePathFrom (dir).toStdString() },
                        { "bytes", (int64) f.getSize() } });

                Json b;
                b["dir"] = dir.getFullPathName().toStdString();
                b["files"] = files;
                return reply (b, envelope);
            }

            if (action == "load")
            {
                const juce::String name (request.value ("name", std::string()));
                if (name.isEmpty())
                    return fail ("missing 'name'");

                // The library, not lastPresetDir: a name from `list` is a path
                // relative to the library and means nothing anywhere else.
                const juce::File library = ErraSynthAudioProcessor::erraSynthPresetsDir();
                juce::File file = library.getChildFile (name);
                if (! file.existsAsFile())
                {
                    // `list` reports a name without its extension, so accept that
                    // rather than making every caller reconstruct it.
                    static const char* kExts[] = { ".fxp", ".SerumPreset", ".vital", ".errasynth" };
                    for (const char* ext : kExts)
                    {
                        const juce::File candidate = library.getChildFile (name + ext);
                        if (candidate.existsAsFile()) { file = candidate; break; }
                    }
                }
                if (! file.existsAsFile())
                    return fail ("no such preset: " + name);

                // Same message-thread hop as cmd "import": the load must not
                // swap wavetables under the editor's poll thread.
                bool okImport = false;
                {
                    juce::WaitableEvent done;
                    juce::MessageManager::callAsync ([this, &file, &okImport, &done]
                    {
                        okImport = processor.importPreset (file);
                        done.signal();
                    });
                    if (! done.wait (30000))
                        return fail ("preset load timed out");
                }

                Json b;
                b["loaded"] = okImport;
                b["preset"] = processor.engine().getPresetName().toStdString();
                b["message"] = processor.lastImportMessage.toStdString();
                if (! okImport) b["ok"] = false;
                return reply (b, envelope);
            }

            if (action == "scan")
            {
                // Batch study: fingerprint many presets without leaving the
                // user's current sound wrecked. The whole loop runs on the
                // message thread (same wavetable rule as import), behind one
                // snapshot of the live state taken with the JUCE calls.
                int limit = 10;
                if (request.count ("count") && request["count"].is_number())
                    limit = std::clamp (request["count"].get<int>(), 1, 25);

                const juce::File dir = ErraSynthAudioProcessor::erraSynthPresetsDir();
                if (! dir.isDirectory())
                    return fail ("preset dir does not exist: " + dir.getFullPathName());

                // Same scanner as the browser and `list`, so a batch study and a
                // hand-picked one see the same presets in the same order.
                std::vector<juce::File> files = ErraSynthAudioProcessor::scanPresetLibrary();
                if ((int) files.size() > limit)
                    files.resize ((size_t) limit);

                // Only parameters that differ from their default teach the
                // model anything, and keeping just those keeps the reply small.
                static const char* kPrint[] = {
                    "osc_1_on", "osc_1_level", "osc_1_transpose", "osc_1_destination",
                    "osc_2_on", "osc_2_level", "osc_2_destination",
                    "osc_3_on", "osc_3_level", "osc_3_destination",
                    "sample_on", "sample_level", "sample_destination",
                    "filter_1_on", "filter_1_model", "filter_1_cutoff", "filter_1_mix",
                    "filter_2_on", "filter_2_cutoff",
                    "distortion_on", "distortion_type", "distortion_drive", "distortion_mix",
                    "chorus_on", "chorus_dry_wet",
                    "phaser_on", "flanger_on",
                    "eq_on", "eq_low_gain", "eq_high_gain",
                    "compressor_on",
                    "delay_on", "delay_feedback", "delay_dry_wet",
                    "reverb_on", "reverb_size", "reverb_decay_time", "reverb_dry_wet",
                    "env_1_attack", "env_1_decay", "env_1_sustain", "env_1_release",
                    "lfo_1_frequency", "macro_control_1", "macro_control_2",
                    "macro_control_3", "macro_control_4",
                };

                Json scanned = Json::array();
                {
                    juce::WaitableEvent done;
                    juce::MessageManager::callAsync ([this, &files, &scanned, &done]
                    {
                        juce::MemoryBlock snapshot;
                        processor.getStateInformation (snapshot);

                        for (auto& f : files)
                        {
                            if (! processor.importPreset (f))
                                continue;
                            Json entry;
                            // The same token `list` calls "name", so a preset is
                            // identified the same way everywhere.  A bare file
                            // name would collide across the library's subfolders.
                            entry["file"] = ErraSynthAudioProcessor::presetDisplayName (f).toStdString();
                            entry["preset"] = processor.engine().getPresetName().toStdString();
                            Json diff = Json::object();
                            for (const char* n : kPrint)
                            {
                                const std::string resolved =
                                    resolveControlName (processor, juce::String (n));
                                if (resolved.empty())
                                    continue;
                                Json d = describe (processor, resolved);
                                if (! d.count ("value") || ! d.count ("default"))
                                    continue;
                                double v = d["value"].get<double>();
                                double def = d["default"].get<double>();
                                if (std::abs (v - def) > 1.0e-3)
                                    diff[n] = std::round (v * 1000.0) / 1000.0;
                            }
                            entry["diff"] = diff;
                            Client local;
                            Json mods = Json::parse (dispatch (
                                Json { { "cmd", "mod" }, { "action", "list" } }.dump(),
                                local).toStdString());
                            entry["mods"] = (mods.count ("connections") != 0
                                                 && mods["connections"].is_array())
                                                ? (int) mods["connections"].size() : 0;
                            scanned.push_back (entry);
                        }

                        if ((int) snapshot.getSize() > 0)
                            processor.setStateInformation (snapshot.getData(),
                                                           (int) snapshot.getSize());
                        done.signal();
                    });
                    if (! done.wait (60000))
                        return fail ("preset scan timed out");
                }

                Json b;
                b["dir"] = dir.getFullPathName().toStdString();
                b["scanned"] = scanned;
                b["restored"] = true;
                return reply (b, envelope);
            }

            return fail ("unknown preset action: " + juce::String (action));
        }

        Json b;
        b["preset"] = processor.engine().getPresetName().toStdString();
        return reply (b, envelope);
    }

    return {};
}
