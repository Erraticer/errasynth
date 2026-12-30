// // Reading state: list/schema (every control with its range, units
// and enum labels), get (one value or many), and readout (why a
// driven value differs from its slider).
//
// One of the control server's command families. This used to be a section of a
// single dispatch() that held every command in one 1400-line body; it now lives
// in its own translation unit, and the router in ControlServer.cpp decides when
// it is asked. The helpers it calls (resolveControlName, writeControl, ...) are
// shared through ControlServerInternal.h.

#include "ControlServer.h"
#include "ControlServerInternal.h"
#include "PluginProcessor.h"
#include "VoiceCounts.h"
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
#include "wavetable.h"
#include "utils.h"
#include "synth_gui_interface.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

using namespace errasynth_control;

juce::String ControlServer::handleRead (const Json& request, const Json& envelope)
{
    const std::string cmd = request.value ("cmd", std::string());

    if (cmd == "list" || cmd == "schema")
    {
        const juce::String prefix = juce::String (request.value ("prefix", std::string()));
        juce::StringArray prefixes;
        if (request.count ("prefixes"))
        {
            const auto& groups = request["prefixes"];
            if (request.count ("prefix") || ! groups.is_array() || groups.empty() || groups.size() > 8)
                return fail ("use 1..8 prefixes instead of prefix", "BAD_ARGUMENT");
            for (const auto& group : groups)
            {
                if (! group.is_string())
                    return fail ("prefixes must be strings", "BAD_ARGUMENT");
                const juce::String part (group.get<std::string>());
                if (part.trim().isEmpty())
                    return fail ("empty parameter prefix", "BAD_ARGUMENT");
                prefixes.addIfNotAlreadyThere (part);
            }
        }
        else if (prefix.isNotEmpty())
            prefixes.add (prefix);

        Json params = Json::array();
        for (auto& c : controlsOf (processor))
        {
            if (! prefixes.isEmpty())
            {
                const juce::String name (c.first);
                bool matched = false;
                for (const auto& part : prefixes)
                    if (name.startsWith (part)) { matched = true; break; }
                if (! matched) continue;
            }
            params.push_back (describe (processor, c.first));
        }
        Json b;
        b["count"] = (int) params.size();
        b["params"] = params;
        return reply (b, envelope);
    }

    // ---- reads ----
    if (cmd == "get" && request.count ("checkId"))
    {
        for (auto it = request.begin(); it != request.end(); ++it)
            if (it.key() != "cmd" && it.key() != "checkId" && it.key() != "token"
                && it.key() != "expectedInstanceId" && it.key() != "id")
                return fail ("pass checkId alone", "BAD_ARGUMENT");
        const auto& field = request.at ("checkId");
        if (! field.is_string() || field.get_ref<const std::string&>().size() != 32
            || field.get_ref<const std::string&>().find_first_not_of ("0123456789abcdef") != std::string::npos)
            return fail ("expected a checkId from applyParameterPreview", "BAD_ARGUMENT");

        Json out;
        if (! onMessageThread ([&] {
            const auto it = std::find_if (parameterChecks.begin(), parameterChecks.end(),
                [&] (const auto& c) { return c.id == field.get_ref<const std::string&>(); });
            if (it == parameterChecks.end() || juce::Time::getMillisecondCounterHiRes() >= it->expires)
                return;

            // A block may start before our read. This clock cannot acknowledge
            // delivery of a host point, nor predict input in any later block.
            const auto samples = processor.audioSampleClock();
            const auto reset = processor.audioClockResets();
            const bool restarted = reset != it->reset || samples < it->samples;
            const bool awaiting = processor.wrapperType == juce::AudioProcessor::wrapperType_VST3
                                  && (restarted || samples == 0 || samples == it->samples);
            if (restarted)
            {
                // Re-anchor only the observation, leaving the receipt and its expiry intact.
                it->reset = reset;
                it->samples = samples;
            }
            Json differences = Json::object(), pending = Json::array();
            const auto& controls = controlsOf (processor);
            for (const auto& entry : it->expected)
            {
                const auto control = controls.find (entry.first);
                if (control == controls.end() || ! control->second) return;
                const float current = control->second->value();
                if (current != entry.second)
                    differences[entry.first] = { {"expected", entry.second}, {"current", current} };
                if (processor.hostEditPending (entry.first)) pending.push_back (entry.first);
            }
            out["state"] = ! differences.empty() ? "changed" : ! pending.empty() ? "pending"
                         : awaiting ? "awaiting_audio" : "matches_now";
            out["differences"] = std::move (differences);
            out["pending"] = std::move (pending);
        })) return fail ("readback did not complete", "CHECK_UNAVAILABLE");
        if (out.is_null()) return fail ("check unavailable on this instance", "CHECK_UNAVAILABLE");
        return reply (out, envelope);
    }

    if (cmd == "get")
    {
        Json values = Json::object();
        if (request.count ("names") && request["names"].is_array())
        {
            for (auto& n : request["names"])
            {
                const std::string resolved = resolveControlName (processor, juce::String (n.get<std::string>()));
                if (resolved.empty())
                    return fail (unknownName ("unknown control",
                                              juce::String (n.get<std::string>()),
                                              controlNameList (processor)));
                values[resolved] = describe (processor, resolved)["value"];
            }
        }
        else
        {
            const juce::String asked = juce::String (request.value ("name", std::string()));
            const std::string resolved = resolveControlName (processor, asked);
            if (resolved.empty())
                return fail (unknownName ("unknown control", asked,
                                          controlNameList (processor)));
            return reply (describe (processor, resolved), envelope);
        }

        Json b;
        b["values"] = values;
        return reply (b, envelope);
    }

    // ---- diagnostics ----
    if (cmd == "readout")
    {
        const juce::String asked = juce::String (request.value ("name", std::string()));
        const std::string resolved = resolveControlName (processor, asked);
        if (resolved.empty())
            return fail (unknownName ("unknown control", asked,
                                      controlNameList (processor)));
        const float raw = (float) describe (processor, resolved)["value"];
        Json b;
        b["name"] = resolved;
        b["raw"] = raw;
        b["state"] = processor.drivenReadoutState (resolved);
        const float driven = processor.drivenControlValue (resolved, raw);
        b["driven"] = driven;
        if (resolved == "effect_chain_order" && std::isfinite (raw) && raw >= 0.f && raw <= 3628799.f)
        {
            // The audio engine rounds the order code before decoding. Report
            // configured switches separately from the whole-plugin bypass.
            constexpr int count = serum_tables::kNumVitalEffects;
            static_assert (count == vital::constants::kNumEffects && count == 10);
            int order[count];
            vital::utils::decodeFloatToOrder (order, std::round (raw), count);
            const auto& controls = controlsOf (processor);
            Json chain = {{"order", Json::array()}, {"enabled", Json::array()}};
            for (const int index : order)
            {
                const std::string name = serum_tables::kVitalEffects[index];
                chain["order"].push_back (name);
                const auto it = controls.find (name + "_on");
                if (it != controls.end() && it->second && it->second->value() != 0.f)
                    chain["enabled"].push_back (name);
            }
            const auto bypass = controls.find ("bypass");
            if (bypass != controls.end() && bypass->second)
                chain["bypassed"] = bypass->second->value() > 0.5f;
            b["effectChain"] = std::move (chain);
        }
        else if (erra::voices::isUnison (resolved) && std::isfinite (driven))
            b["unisonVoices"] = erra::voices::unison (driven);
        else if (resolved == "chorus_voices" && std::isfinite (raw))
            b["chorusPairs"] = erra::voices::chorusPairs (raw);
        else if (std::isfinite (driven) && (resolved == "osc_1_wave_frame"
                 || resolved == "osc_2_wave_frame" || resolved == "osc_3_wave_frame"))
        {
            // Match the central source position in WaveView. Individual voices
            // can diverge through polyphonic modulation or unison frame spread.
            // Table ownership can change on the message thread. A busy editor
            // must not prevent the existing raw/driven reply.
            const int index = resolved[4] - '1';
            const std::string prefix = resolved.substr (0, 6);
            const bool completed = onMessageThread ([&] {
                auto* table = processor.engine().getWavetable (index);
                const int frames = table != nullptr ? table->numFrames() : 0;
                if (frames < 1)
                {
                    b["sourceFrameUnavailable"] = "noRenderedTable";
                    return;
                }
                const auto& controls = controlsOf (processor);
                const auto blend = controls.find (prefix + "frame_blend");
                const auto morph = controls.find (prefix + "spectral_morph_type");
                if (blend == controls.end() || ! blend->second ||
                    morph == controls.end() || ! morph->second)
                {
                    b["sourceFrameUnavailable"] = "missingControls";
                    return;
                }
                const bool spectral = (int) morph->second->value() != 0;
                const bool interpolate = frames > 1 && ! spectral && blend->second->value() >= 0.5f;
                const float limited = std::clamp (driven, 0.f, (float) (frames - 1));
                const float position = interpolate ? limited : (float) juce::roundToInt (limited);
                b["sourceFrame"] = Json {
                    { "frames", frames }, { "position", position }, { "heldTail", driven > frames - 1 },
                    { "mode", frames == 1 ? "single" : spectral ? "spectral" : interpolate ? "blend" : "stepped" }
                };
            }, 100);
            if (! completed)
                b["sourceFrameUnavailable"] = "messageThreadUnavailable";
        }
        return reply (b, envelope);
    }

    return {};
}
