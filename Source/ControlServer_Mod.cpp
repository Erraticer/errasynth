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
#include "line_generator.h"
#include "BridgeLfoEdit.h"
#include "synth_types.h"
#include "sound_engine.h"
#include "synth_gui_interface.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <utility>                   // std::pair, for the ranked connection list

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

        if (action == "lfo_shapes")
        {
            // One message-thread read for all eight sources, including unrouted ones.
            // Keep the point convention identical to lfo_shape get. No preview samples.
            Json states = Json::array();
            if (! onMessageThread ([&] {
                for (int i = 0; i < 8; ++i)
                {
                    auto* line = processor.engine().getLfoSource (i);
                    if (! line) return;
                    states.push_back (line->stateToJson());
                }
            })) return fail ("LFO snapshot timed out");
            if (states.size() != 8) return fail ("LFO unavailable");

            Json shapes = Json::object();
            for (int i = 0; i < 8; ++i)
            {
                const auto& state = states[i];
                Json points = Json::array();
                for (int n = 0; n < state["num_points"].get<int>(); ++n)
                    points.push_back (Json::array ({state["points"][2 * n],
                        1.0f - state["points"][2 * n + 1].get<float>(), state["powers"][n]}));
                shapes["lfo_" + std::to_string (i + 1)] = Json{{"points", points}, {"smooth", state["smooth"]}};
            }
            return reply (Json{{"shapes", shapes}}, envelope);
        }

        if (action == "lfo_shape")
        {
            if (! request.count ("lfo") || ! request["lfo"].is_number_integer()
                || request["lfo"] < 1 || request["lfo"] > 8)
                return fail ("lfo must be 1..8");
            const int index = request["lfo"].get<int>() - 1;
            const auto op = request.value ("op", std::string ("get"));
            if (op != "get" && op != "preview" && op != "set")
                return fail ("op must be get, preview or set");
            Json state;
            if (op != "get")
            {
                if (! request.count ("points") || ! request["points"].is_array()
                    || request["points"].size() < 2 || request["points"].size() > LineGenerator::kMaxPoints)
                    return fail ("expected 2..100 points [phase, level, optional power]");
                Json xy = Json::array(), powers = Json::array();
                float last = -1;
                for (const auto& point : request["points"])
                {
                    if (! point.is_array() || point.size() < 2 || point.size() > 3
                        || ! point[0].is_number() || ! point[1].is_number()
                        || (point.size() == 3 && ! point[2].is_number()))
                        return fail ("expected numeric [phase, level, optional power]");
                    const float x = point[0].get<float>(), y = point[1].get<float>();
                    const float power = point.size() == 3 ? point[2].get<float>() : 0;
                    if (! (x >= 0 && x <= 1 && x > last && y >= 0 && y <= 1 && std::abs (power) <= 20))
                        return fail ("phase must increase, phase and level in 0..1, power in -20..20");
                    last = x;
                    xy.push_back (x);
                    xy.push_back (1.0f - y); // Vital stores screen Y, not output level.
                    powers.push_back (power);
                }
                if (xy[0].get<float>() != 0 || last != 1)
                    return fail ("include endpoints 0 and 1");
                if (request.count ("smooth") && ! request["smooth"].is_boolean())
                    return fail ("smooth must be boolean");
                state = Json{{"points", xy}, {"powers", powers}, {"num_points", (int) powers.size()},
                             {"name", "Custom"}, {"smooth", request.value ("smooth", false)}};
            }
            std::string editError;
            if (op != "preview" && ! onMessageThread ([&] {
                auto* line = processor.engine().getLfoSource (index);
                if (! line) { state = Json(); return; }
                if (op == "set")
                {
                    editError = editLfo (processor, *line, [&] { line->jsonToState (state); });
                    if (! editError.empty()) return;
                }
                state = line->stateToJson();
            })) return fail ("LFO operation timed out");
            if (! editError.empty()) return fail (editError);
            if (state.is_null()) return fail ("LFO unavailable");
            LineGenerator preview;
            preview.jsonToState (state);
            Json points = Json::array(), levels = Json::array();
            for (int i = 0; i < preview.getNumPoints(); ++i)
            {
                const auto point = preview.getPoint (i);
                points.push_back (Json::array ({point.first, 1.0f - point.second, state["powers"][i]}));
            }
            for (int i = 0; i <= 32; ++i)
                levels.push_back (1.0f - preview.getValueAtPhase (i / 32.0f));
            return reply (Json{{"lfo", index + 1}, {"op", op}, {"points", points},
                               {"smooth", state["smooth"]}, {"levels", levels}}, envelope);
        }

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

        // ---- one name rule for the whole family ----
        //
        // `get` / `set` have always accepted the display name ("Filter 1 Cutoff")
        // as well as the engine name ("filter_1_cutoff"). `mod` compared the
        // strings it was handed, so a destination copied out of a control reply
        // was refused by mod_set while the identical name was accepted through
        // set - two rules for one name, and the failure was reported as "no such
        // connection", which reads like "that link does not exist".
        const auto normDest = [this] (const juce::String& asked)
        {
            const std::string r = resolveControlName (processor, asked);
            return r.empty() ? asked : juce::String (r);
        };

        // Sources are not controls, so resolveControlName cannot answer for
        // them; the same fold is what turns "LFO 1" or "lfo1" into lfo_1.
        // Ambiguous folds keep the caller's own string, so the rejection quotes
        // what was asked rather than a guess.
        const auto normSource = [this] (const juce::String& asked)
        {
            const auto pool = processor.modulationSources();
            for (const auto& s : pool)
                if (asked == juce::String (s))
                    return juce::String (s);

            const juce::String f = foldIdentifier (asked);
            juce::String hit;
            int matches = 0;
            for (const auto& s : pool)
                if (foldIdentifier (juce::String (s)) == f)
                {
                    hit = juce::String (s);
                    ++matches;
                }
            return matches == 1 ? hit : asked;
        };

        // What a rejection quotes: the connections that exist, nearest
        // destination first. A bare "no such connection" leaves the caller to
        // guess whether the name or the link was wrong; the matrix itself is
        // the answer to both.
        const auto connectionsNear = [this] (const juce::String& dst, int limit)
        {
            const juce::String folded = foldIdentifier (dst);
            std::vector<std::pair<int, juce::String>> rows;
            auto& bank = processor.engine().getModulationBank();
            for (size_t i = 0; i < bank.numConnections(); ++i)
            {
                auto* conn = bank.atIndex ((int) i);
                if (conn == nullptr || conn->source_name.empty()
                    || conn->destination_name.empty())
                    continue;
                const juce::String dest = juce::String (conn->destination_name);
                rows.emplace_back (nameDistance (foldIdentifier (dest), folded),
                                   juce::String ((int) i + 1) + ". "
                                       + juce::String (conn->source_name) + " -> " + dest);
            }
            std::stable_sort (rows.begin(), rows.end(),
                              [] (const std::pair<int, juce::String>& a,
                                  const std::pair<int, juce::String>& b)
                              { return a.first < b.first; });
            juce::String out;
            for (size_t i = 0; i < rows.size() && (int) i < limit; ++i)
                out << (i ? ", " : "") << rows[i].second;
            return out;
        };

        const auto noSuchConnection = [&] (const juce::String& s0, const juce::String& d0)
        {
            juce::String msg = "no such connection: " + s0 + " -> " + d0;
            const juce::String near = connectionsNear (d0, 4);
            if (near.isNotEmpty())
                msg << "; the matrix holds: " << near;
            else
                msg << "; the matrix is empty";
            return msg.toStdString();
        };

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
            else if (request.count ("index"))
                // mod_connect and mod_list report both numbers; a caller that
                // reached for the 0-based one is not making a mistake we should
                // punish with "no connection in slot 0".
                slot = request["index"].get<int>() + 1;
            else
            {
                // Same two normalisers as mod_set: a curve may be named by the
                // pair, and the pair has to mean what it means everywhere else.
                const juce::String src
                    = normSource (juce::String (request.value ("source", std::string())));
                const juce::String dst
                    = normDest (juce::String (request.value ("destination", std::string())));
                if (src.isEmpty() || dst.isEmpty())
                    return fail ("mod curve needs 'slot', or 'source' and 'destination'");
                const int index = processor.engine().getConnectionIndex (src.toStdString(),
                                                                       dst.toStdString());
                if (index < 0)
                    return fail (noSuchConnection (src, dst));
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
            // different ones. The matrix is quoted because "slot 6" on its own
            // does not say how many there are, and an empty slot 6 reads the
            // same whether the caller is off by one or the link is gone.
            if (processor.modulationCurve (slot).slot == 0)
            {
                juce::String msg = "no connection in slot " + juce::String (slot);
                const juce::String held = connectionsNear (juce::String(), 4);
                msg << (held.isNotEmpty() ? "; the matrix holds: " + held
                                          : juce::String ("; the matrix is empty"));
                return fail (msg.toStdString());
            }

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

            // A misspelt op is the same class of failure as a misspelt name, and
            // the set is short enough to be worth naming.
            return fail (unknownName ("unknown mod curve op", juce::String (op),
                                      std::vector<juce::String> {
                                          "get", "set", "preset", "reset", "flip",
                                          "samples", "probe", "list" }));
        }

        // Normalised once, before any action sees them: connect, disconnect and
        // set must agree about what a pair is, or one of them writes a
        // connection the other cannot find.
        const juce::String source
            = normSource (juce::String (request.value ("source", std::string())));
        const juce::String dest
            = normDest (juce::String (request.value ("destination", std::string())));
        if (source.isEmpty() || dest.isEmpty())
            return fail ("mod needs 'source' and 'destination'");

        if (action == "connect")
        {
            // Validate before connecting. processor.connectModulation() refuses
            // an unknown name too - this is the same check made early so the
            // caller gets a reason instead of a bare `created: false`, which is
            // indistinguishable from "that pair was already connected".
            {
                const auto sources = processor.modulationSources();
                bool knownSource = false;
                for (auto& s : sources)
                    if (s == source.toStdString()) { knownSource = true; break; }
                if (! knownSource)
                {
                    std::vector<juce::String> pool;
                    pool.reserve (sources.size());
                    for (auto& s : sources)
                        pool.push_back (juce::String (s));
                    return fail (unknownName ("unknown modulation source", source, pool));
                }
                if (! processor.isModulationDestination (dest.toStdString()))
                {
                    // The destination list runs to hundreds of names, so the
                    // nearest few are the only thing that turns "not a
                    // destination" into something the caller can act on.
                    std::vector<juce::String> pool;
                    for (auto& s : processor.engine().getEngine()->getMonoModulations())
                        pool.push_back (juce::String (s.first));
                    for (auto& s : processor.engine().getEngine()->getPolyModulations())
                        pool.push_back (juce::String (s.first));
                    return fail (unknownName ("not a modulation destination", dest, pool));
                }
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
            // Both counts, `slot` first: mod_curve counts from 1 and the engine
            // from 0, so a reply that offers only the 0-based number is how a
            // caller ends up rewriting the neighbouring connection's curve.
            b["slot"] = index + 1;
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
                b["note"] = noSuchConnection (source, dest);
            return reply (b, envelope);
        }

        if (action == "set")
        {
            const int index = processor.engine().getConnectionIndex (source.toStdString(), dest.toStdString());
            if (index < 0)
                return fail (noSuchConnection (source, dest));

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
            b["slot"] = index + 1;
            b["index"] = index;
            b["changed"] = changed;
            return reply (b, envelope);
        }

        return fail (unknownName ("unknown mod action", juce::String (action),
                                  std::vector<juce::String> {
                                      "list", "sources", "destinations", "curve",
                                      "connect", "disconnect", "set" }));
    }

    return {};
}
