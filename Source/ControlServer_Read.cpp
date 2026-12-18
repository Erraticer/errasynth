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
        b["driven"] = processor.drivenControlValue (resolved, raw);
        return reply (b, envelope);
    }

    return {};
}
