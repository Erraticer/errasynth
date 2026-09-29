// // The four on-disk sample libraries the AI can browse: Serum 1,
// Serum 2, Vital, and the synth's own Documents/ErraSynth tree.
// Each has wavetables the tools can list and load into an
// oscillator, and presets they can read as compact summaries. The
// foreign folders come from SETUP (settings.json), the env hooks, or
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

juce::String ControlServer::handleLibrary (const Json& request, const Json& envelope)
{
    const std::string cmd = request.value ("cmd", std::string());

    if (cmd == "library")
    {
        const std::string action = request.value ("action", std::string());
        const std::string library = request.value ("library", std::string());

        const juce::File root = library == "serum"     ? ErraSynthAudioProcessor::serumPresetsDir()
                              : library == "serum2"    ? ErraSynthAudioProcessor::serum2PresetsDir()
                              : library == "vital"     ? ErraSynthAudioProcessor::vitalPresetsDir()
                              : library == "errasynth" ? ErraSynthAudioProcessor::erraSynthContentDir()
                              : juce::File();
        if (root.getFullPathName().isEmpty())
            return fail ("library '" + library + "' has no folder (set it in SETUP or check the default location)");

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
            const char* pattern = (library == "vital")      ? "*.vitaltable"
                                 : (library == "errasynth") ? "*.vitaltable;*.wav"
                                 : "*.wav";
            juce::Array<juce::File> found;
            base.findChildFiles (found, juce::File::findFiles, true, pattern);

            Json tables = Json::array();
            for (auto& f : found)
            {
                if ((int) tables.size() >= cap)
                    break;
                tables.push_back (f.getRelativePathFrom (root)
                                      .replaceCharacter ('\\', '/').toStdString());
            }
            std::sort (tables.begin(), tables.end());

            Json b;
            b["library"] = library;
            b["count"] = (int) tables.size();
            b["tables"] = tables;
            return reply (b, envelope);
        }

        if (action == "wavetable_load")
        {
            if (! request.count ("path") || ! request["path"].is_string())
                return fail ("missing 'path'");
            const juce::File file = resolve (request["path"].get<std::string>());
            if (file.getFullPathName().isEmpty() || ! file.existsAsFile())
                return fail ("no such wavetable: " + request.value ("path", ""));

            int slot = 0;
            if (request.count ("slot") && request["slot"].is_number())
                slot = std::clamp (request["slot"].get<int>(), 0, 2);

            // The swap happens on the message thread (the same rule as preset
            // load): the oscillators read the creator from the audio thread.
            bool okLoad = false;
            std::string err, name;
            {
                juce::WaitableEvent done;
                juce::MessageManager::callAsync ([this, file, slot, &okLoad, &err, &name, &done]
                {
                    json wt;
                    if (file.hasFileExtension (".vitaltable"))
                    {
                        try { wt = json::parse (file.loadFileAsString().toStdString()); }
                        catch (const std::exception&) { wt = json(); }
                        if (! wt.is_object() || wt.count ("groups") == 0)
                            err = "not a valid .vitaltable";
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
                            creator->jsonToState (wt);
                            okLoad = true;
                        }
                    }
                    done.signal();
                });
                if (! done.wait (15000))
                    return fail ("wavetable load timed out");
            }
            if (! okLoad)
                return fail (err);

            Json b;
            b["loaded"] = true;
            b["slot"] = slot;
            b["name"] = name;
            b["file"] = file.getFileName().toStdString();
            return reply (b, envelope);
        }

        if (action == "preset_read")
        {
            if (! request.count ("path") || ! request["path"].is_string())
                return fail ("missing 'path'");
            const juce::File file = resolve (request["path"].get<std::string>());
            if (file.getFullPathName().isEmpty() || ! file.existsAsFile())
                return fail ("no such preset: " + request.value ("path", ""));

            Json b;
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
                b["style"] = state.value ("preset_style", "");
                if (state.count ("settings") && state["settings"].is_object())
                    b["settings"] = state["settings"];   // already display-domain
                Json wts = Json::array();
                if (state.count ("wavetables") && state["wavetables"].is_array())
                    for (const auto& t : state["wavetables"])
                        if (t.is_object() && t.count ("name"))
                            wts.push_back (t["name"].get<std::string>());
                b["wavetables"] = wts;
                if (state.count ("modulations") && state["modulations"].is_array())
                    b["modulations"] = state["modulations"];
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
                return reply (b, envelope);
            }

            return fail ("could not read " + file.getFileName().toStdString()
                         + " as a serum 1 fxp, serum 2 fxp or vital preset");
        }

        return fail ("unknown library action (list | wavetables | wavetable_load | preset_read)");
    }

    return {};
}
