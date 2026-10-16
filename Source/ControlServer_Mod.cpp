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

    // How many points of a remap curve `mod curve` hands back when nobody says.
    // The picture is about 260px wide, so 64 gives it a sample every four
    // pixels - enough that a power bend is smooth and small enough that the
    // reply stays readable in a terminal.
    constexpr int kCurveSampleCount = 64;
}

juce::String ControlServer::handleMod (const Json& request, const Json& envelope)
{
    const std::string cmd = request.value ("cmd", std::string());

    // ---- modulation matrix ----
    if (cmd == "mod")
    {
        const std::string action = request.value ("action", std::string ("list"));

        // Both lists can be narrowed by `prefix`, and the destination one is
        // the reason it exists: 505 mono plus 344 poly targets is more than
        // belongs in one reply to a model, while "is osc_1_level legal" is a
        // one-prefix question. The filter lives here rather than in the client
        // because the totals have to be of the *whole* set - a narrowed reply
        // still says how many there were, so `osc_1_` answering with nine names
        // cannot be read as "there are nine destinations".
        const std::string prefix = request.value ("prefix", std::string());
        const auto keep = [&prefix] (const std::string& name)
        { return prefix.empty() || name.rfind (prefix, 0) == 0; };

        if (action == "sources")
        {
            Json list = Json::array();
            int total = 0;
            for (auto& s : processor.engine().getEngine()->getModulationSources())
            {
                ++total;
                if (keep (s.first))
                    list.push_back (s.first);
            }
            Json b;
            b["sources"] = list;
            b["count"] = (int) list.size();
            b["total"] = total;
            if (! prefix.empty())
                b["prefix"] = prefix;
            return reply (b, envelope);
        }

        if (action == "destinations")
        {
            Json mono = Json::array(), poly = Json::array();
            int monoTotal = 0, polyTotal = 0;
            for (auto& s : processor.engine().getEngine()->getMonoModulations())
            {
                ++monoTotal;
                if (keep (s.first))
                    mono.push_back (s.first);
            }
            for (auto& s : processor.engine().getEngine()->getPolyModulations())
            {
                ++polyTotal;
                if (keep (s.first))
                    poly.push_back (s.first);
            }
            Json b;
            b["mono"] = mono;
            b["poly"] = poly;
            b["monoTotal"] = monoTotal;
            b["polyTotal"] = polyTotal;
            if (! prefix.empty())
                b["prefix"] = prefix;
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

        // ---- the remap curve of one connection ----
        //
        //  Handled before the source/destination guard below, because a caller
        //  may name the slot instead of the pair - and a slot is all a curve
        //  needs. The curve itself is the engine's own per-connection
        //  LineGenerator; see ErraSynthAudioProcessor::modulationCurve().
        if (action == "curve")
        {
            const std::string op = request.value ("op", std::string ("get"));

            // op:list answers for the whole matrix rather than one link, so it
            // is asked before any slot is named and has to be handled before
            // the slot lookup below refuses an empty one. It exists because the
            // curves are the one part of the matrix no name reaches, so a
            // client that wants to put a matrix back needs all of them at once.
            if (op == "list")
            {
                Json curves = Json::array();
                auto& bank = processor.engine().getModulationBank();
                for (size_t i = 0; i < bank.numConnections(); ++i)
                {
                    auto* conn = bank.atIndex ((int) i);
                    if (conn == nullptr || conn->source_name.empty()
                        || conn->destination_name.empty())
                        continue;

                    const auto c = processor.modulationCurve ((int) i + 1);
                    if (c.slot == 0)
                        continue;

                    Json points = Json::array();
                    for (const auto& p : c.points)
                        points.push_back (Json::array ({ p.x, p.y, p.power }));

                    curves.push_back (Json { { "slot", c.slot },
                                             { "source", conn->source_name },
                                             { "destination", conn->destination_name },
                                             { "linear", c.linear },
                                             { "smooth", c.smooth },
                                             { "numPoints", (int) c.points.size() },
                                             { "points", points } });
                }

                Json b;
                b["curves"] = curves;
                b["count"] = (int) curves.size();
                return reply (b, envelope);
            }

            int slot = 0;
            if (request.count ("slot"))
                slot = request["slot"].get<int>();
            else
            {
                const std::string src = request.value ("source", std::string());
                const std::string dst = request.value ("destination", std::string());
                if (src.empty() || dst.empty())
                    return fail ("mod curve needs 'slot', or 'source' and 'destination'");
                const int index = processor.engine().getConnectionIndex (src, dst);
                if (index < 0)
                    return fail ("no such connection");
                slot = index + 1;
            }

            auto body = [] (const ErraSynthAudioProcessor::ModulationCurve& c)
            {
                Json points = Json::array();
                for (const auto& p : c.points)
                    points.push_back (Json::array ({ p.x, p.y, p.power }));

                Json b;
                b["slot"] = c.slot;
                b["linear"] = c.linear;
                b["smooth"] = c.smooth;
                b["revision"] = c.revision;
                b["numPoints"] = (int) c.points.size();
                b["points"] = points;
                return b;
            };

            // Existence is checked once, on the read, so every op below can
            // report the same thing for an empty slot instead of three
            // different ones.
            if (processor.modulationCurve (slot).slot == 0)
                return fail ("no connection in slot " + juce::String (slot));

            if (op == "get")
            {
                Json b = body (processor.modulationCurve (slot));
                Json samples = Json::array();
                for (float v : processor.modulationCurveSamples (slot, kCurveSampleCount))
                    samples.push_back (v);
                b["samples"] = samples;
                return reply (b, envelope);
            }

            if (op == "set")
            {
                if (! request.count ("points") || ! request["points"].is_array())
                    return fail ("mod curve op:set needs 'points', an array of [x, y] or "
                                 "[x, y, power]");
                std::vector<ErraSynthAudioProcessor::ModulationCurvePoint> points;
                for (auto& entry : request["points"])
                {
                    if (! entry.is_array() || entry.size() < 2 || entry.size() > 3)
                        return fail ("each point must be [x, y] or [x, y, power]");
                    ErraSynthAudioProcessor::ModulationCurvePoint p;
                    p.x = entry[0].get<float>();
                    p.y = entry[1].get<float>();
                    p.power = entry.size() > 2 ? entry[2].get<float>() : 0.0f;
                    points.push_back (p);
                }

                const ErraSynthAudioProcessor::ModulationCurve before =
                    processor.modulationCurve (slot);
                const bool smooth = request.count ("smooth") ? request["smooth"].get<bool>()
                                                             : before.smooth;
                if (! processor.setModulationCurve (slot, points, smooth))
                    return fail ("the curve was refused: at least two points, x and y in "
                                 "0..1, x non-decreasing, power within +/-20");

                Json b = body (processor.modulationCurve (slot));
                b["changed"] = true;
                return reply (b, envelope);
            }

            if (op == "preset")
            {
                const std::string name = request.value ("name", std::string());
                if (! processor.setModulationCurvePreset (slot, name))
                    return fail ("unknown curve preset: " + juce::String (name)
                                 + " (linear, triangle, square, sin, saw_up, saw_down)");
                return reply (body (processor.modulationCurve (slot)), envelope);
            }

            if (op == "reset")
            {
                processor.resetModulationCurve (slot);
                return reply (body (processor.modulationCurve (slot)), envelope);
            }

            if (op == "flip")
            {
                const std::string axis = request.value ("axis", std::string ("horizontal"));
                if (axis != "horizontal" && axis != "vertical")
                    return fail ("axis must be 'horizontal' or 'vertical'");
                processor.flipModulationCurve (slot, axis == "horizontal");
                return reply (body (processor.modulationCurve (slot)), envelope);
            }

            if (op == "samples")
            {
                const int count = request.count ("count") ? request["count"].get<int>()
                                                          : kCurveSampleCount;
                Json samples = Json::array();
                for (float v : processor.modulationCurveSamples (slot, count))
                    samples.push_back (v);
                Json b;
                b["slot"] = slot;
                b["samples"] = samples;
                return reply (b, envelope);
            }

            if (op == "probe")
            {
                // What the engine is doing with this curve right now.
                //
                //  The voice handler publishes two status outputs per connection
                //  (synth_voice_handler.cpp:123-131, and again in the effects
                //  handler for the FX chain): `modulation_source_<n>` is the raw
                //  source before the curve, and `modulation_amount_<n>` is the
                //  connection's kModulationPreScale output - the source *after*
                //  the curve, the power and the amount, but with the
                //  destination's own scale divided back out. The two are read as
                //  a pair inside one handler call, microseconds apart, so they
                //  describe the same instant; that is what lets a caller check
                //  `out == f(in)` instead of holding two unrelated numbers.
                //
                //  Both are per-voice and read kClearValue (INT_MIN) while
                //  nothing is playing, so "clear" is reported separately from
                //  "zero" - the same distinction the editor's own readouts had to
                //  learn.
                auto* engine = processor.engine().getEngine();
                if (engine == nullptr)
                    return fail ("no engine");

                const std::string number = std::to_string (slot);
                const auto* rawOut = engine->getStatusOutput ("modulation_source_" + number);
                const auto* mapOut = engine->getStatusOutput ("modulation_amount_" + number);
                if (rawOut == nullptr || mapOut == nullptr)
                    return fail ("the engine publishes no readout for slot "
                                 + juce::String (slot));

                const float raw = rawOut->value()[0];
                const float mapped = mapOut->value()[0];

                Json b;
                b["slot"] = slot;
                b["in"] = raw;
                b["out"] = mapped;
                b["inClear"] = rawOut->isClearValue (raw);
                b["outClear"] = mapOut->isClearValue (mapped);
                return reply (b, envelope);
            }

            return fail ("unknown mod curve op: " + juce::String (op));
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
