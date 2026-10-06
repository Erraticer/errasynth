// // The modulation matrix: its sources, its destinations, the current
// connection list, and connect / disconnect / set. Both names are
// validated here, before the engine sees them: an unknown
// destination used to reach the audio thread as a null pointer and
// take the process down.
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

namespace
{
    // vital's editor drags a brand-new connection up to at least this much so
    // that connecting something does something the moment it is made. The engine
    // itself has no such default - a connection starts at 0 - so every way of
    // making one has to apply the same floor, or a connection made through the
    // port would sit silent while the identical gesture in the editor would not.
    // A caller that really wants 0 can still send amount:0 explicitly.
    //
    // The number itself now lives on the processor
    // (ErraSynthAudioProcessor::kDefaultModulationAmount) because the matrix
    // page needs it too, and two copies of a default is how one of them ends up
    // looking broken. This alias is only here to keep the line below readable.
    constexpr float kDefaultModulationRatio = ErraSynthAudioProcessor::kDefaultModulationAmount;
}

juce::String ControlServer::handleMod (const Json& request, const Json& envelope)
{
    const std::string cmd = request.value ("cmd", std::string());

    // ---- modulation matrix ----
    if (cmd == "mod")
    {
        const std::string action = request.value ("action", std::string ("list"));

        if (action == "sources")
        {
            Json list = Json::array();
            for (auto& s : processor.engine().getEngine()->getModulationSources())
                list.push_back (s.first);
            Json b;
            b["sources"] = list;
            return reply (b, envelope);
        }

        if (action == "destinations")
        {
            Json mono = Json::array(), poly = Json::array();
            for (auto& s : processor.engine().getEngine()->getMonoModulations())
                mono.push_back (s.first);
            for (auto& s : processor.engine().getEngine()->getPolyModulations())
                poly.push_back (s.first);
            Json b;
            b["mono"] = mono;
            b["poly"] = poly;
            return reply (b, envelope);
        }

        if (action == "list")
        {
            Json list = Json::array();
            auto& bank = processor.engine().getModulationBank();
            for (size_t i = 0; i < bank.numConnections(); ++i)
            {
                auto* conn = bank.atIndex ((int) i);
                if (conn == nullptr || conn->source_name.empty() || conn->destination_name.empty())
                    continue;

                const std::string number = std::to_string (i + 1);
                Json entry = modulationSummary (conn->source_name, conn->destination_name, (int) i);
                auto read = [&] (const char* field) -> float
                {
                    auto it = controlsOf (processor).find ("modulation_" + number + "_" + field);
                    return it != controlsOf (processor).end() && it->second != nullptr ? it->second->value() : 0.0f;
                };
                entry["amount"] = read ("amount");
                entry["bipolar"] = read ("bipolar") > 0.5f;
                entry["stereo"] = read ("stereo") > 0.5f;
                entry["bypass"] = read ("bypass") > 0.5f;
                entry["active"] = std::abs (entry["amount"].get<float>()) > 1.0e-6f;
                list.push_back (entry);
            }
            Json b;
            b["connections"] = list;
            b["max"] = (int) vital::kMaxModulationConnections;
            return reply (b, envelope);
        }

        const juce::String source = juce::String (request.value ("source", std::string()));
        const juce::String dest = juce::String (request.value ("destination", std::string()));
        if (source.isEmpty() || dest.isEmpty())
            return fail ("mod needs 'source' and 'destination'");

        if (action == "connect")
        {
            // Validate before connecting. processor.connectModulation() refuses
            // an unknown name too - this is the same check made early so the
            // caller gets a reason instead of a bare `created: false`, which is
            // indistinguishable from "that pair was already connected".
            {
                bool knownSource = false;
                for (auto& s : processor.modulationSources())
                    if (s == source.toStdString()) { knownSource = true; break; }
                if (! knownSource)
                    return fail ("unknown modulation source: " + source);
                if (! processor.isModulationDestination (dest.toStdString()))
                    return fail ("not a modulation destination: " + dest);
                // Same rule the engine applies: a slot's own amount knob cannot
                // be its destination, because that is a feedback loop.
                const std::string d = dest.toStdString();
                if (d.rfind ("modulation_", 0) == 0 && d.size() > 8
                    && d.compare (d.size() - 7, 7, "_amount") == 0)
                    return fail ("a modulation amount is not a valid destination: " + dest);
            }

            const bool created = processor.engine().connectModulation (source.toStdString(), dest.toStdString());
            int index = processor.engine().getConnectionIndex (source.toStdString(), dest.toStdString());
            if (index < 0)
                return fail ("could not connect " + source + " to " + dest
                             + " (the matrix may be full)");
            // No amount means "just connect it": use the same floor the editor
            // does, and say which number that was, so the reply is not a
            // connection the caller cannot see the depth of.
            float appliedAmount = 0.0f;
            {
                const std::string number = std::to_string (index + 1);
                const float amount = request.count ("amount")
                                   ? request["amount"].get<float>()
                                   : kDefaultModulationRatio;
                writeControl (processor, "modulation_" + number + "_amount", amount, appliedAmount);
                if (request.count ("bipolar"))
                {
                    float ignored = 0.0f;
                    writeControl (processor, "modulation_" + number + "_bipolar",
                                  request["bipolar"].get<bool>() ? 1.0f : 0.0f, ignored);
                }
                if (request.count ("stereo"))
                {
                    float ignored = 0.0f;
                    writeControl (processor, "modulation_" + number + "_stereo",
                                  request["stereo"].get<bool>() ? 1.0f : 0.0f, ignored);
                }
            }
            Json b;
            b["created"] = created;
            b["index"] = index;
            b["source"] = source.toStdString();
            b["destination"] = dest.toStdString();
            b["amount"] = appliedAmount;
            return reply (b, envelope);
        }

        if (action == "disconnect")
        {
            // Report whether anything was actually there. A disconnect that
            // silently succeeds on a pair that was never connected makes a
            // typo look like a working teardown.
            const bool existed = processor.disconnectModulation (source.toStdString(), dest.toStdString());
            Json b;
            b["disconnected"] = existed;
            b["source"] = source.toStdString();
            b["destination"] = dest.toStdString();
            if (! existed)
                b["note"] = "no such connection";
            return reply (b, envelope);
        }

        if (action == "set")
        {
            const int index = processor.engine().getConnectionIndex (source.toStdString(), dest.toStdString());
            if (index < 0)
                return fail ("no such connection");

            const std::string number = std::to_string (index + 1);
            Json changed = Json::object();
            auto put = [&] (const char* field, float v)
            {
                float out = 0.0f;
                if (writeControl (processor, "modulation_" + number + "_" + field, v, out))
                    changed[field] = out;
            };
            if (request.count ("amount"))  put ("amount", request["amount"].get<float>());
            if (request.count ("power"))   put ("power", request["power"].get<float>());
            if (request.count ("bipolar")) put ("bipolar", request["bipolar"].get<bool>() ? 1.0f : 0.0f);
            if (request.count ("stereo"))  put ("stereo", request["stereo"].get<bool>() ? 1.0f : 0.0f);
            if (request.count ("bypass"))  put ("bypass", request["bypass"].get<bool>() ? 1.0f : 0.0f);

            Json b;
            b["index"] = index;
            b["changed"] = changed;
            return reply (b, envelope);
        }

        return fail ("unknown mod action: " + juce::String (action));
    }

    return {};
}
