#include "ControlServer.h"
#include "PluginProcessor.h"
#include "ui/UiSettings.h"           // the editor preferences, see the settings command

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

using Json = nlohmann::json;

// JUCE 8 dropped Process::getCurrentProcessId(), and pulling <windows.h> in here
// risks clashing with the pile of headers vital brings along, so declare the one
// Win32 entry point we need instead.
#if JUCE_WINDOWS
extern "C" __declspec (dllimport) unsigned long __stdcall GetCurrentProcessId();
#endif

namespace
{
    int currentProcessId()
    {
    #if JUCE_WINDOWS
        return (int) GetCurrentProcessId();
    #else
        return 0;
    #endif
    }

// ================== helpers ==================
    constexpr int kMaxEnumLabels = 128;
    constexpr double kTickSeconds = 0.02;      // 50 Hz service loop

    vital::control_map& controlsOf (ErraSynthAudioProcessor& p)
    {
        return p.engine().getControls();
    }

    bool hasControl (ErraSynthAudioProcessor& p, const std::string& name)
    {
        auto& controls = controlsOf (p);
        auto it = controls.find (name);
        return it != controls.end() && it->second != nullptr;
    }

    std::string resolveControlName (ErraSynthAudioProcessor& p, const juce::String& input)
    {
        const std::string wanted = input.trim().toStdString();
        if (hasControl (p, wanted))
            return wanted;

        const juce::String lower = input.trim().toLowerCase();
        const int count = vital::Parameters::getNumParameters();
        for (int i = 0; i < count; ++i)
        {
            const vital::ValueDetails* d = vital::Parameters::getDetails (i);
            if (d == nullptr || d->display_name.empty())
                continue;
            if (! hasControl (p, d->name))
                continue;
            if (juce::String (d->display_name).toLowerCase() == lower)
                return d->name;
        }
        return {};
    }

    const vital::ValueDetails* detailsFor (const std::string& name)
    {
        if (vital::Parameters::isParameter (name))
            return &vital::Parameters::getDetails (name);
        return nullptr;
    }

    Json enumLabels (const vital::ValueDetails& d)
    {
        if (d.string_lookup == nullptr || d.value_scale != vital::ValueDetails::kIndexed)
            return Json();

        const int top = (int) std::lround (d.max);
        if (top < 0 || top >= kMaxEnumLabels)
            return Json();

        Json labels = Json::array();
        for (int i = 0; i <= top; ++i)
            labels.push_back (d.string_lookup[i]);
        return labels;
    }

    // A caller may name an enum value instead of numbering it.
    bool valueFromLabel (const vital::ValueDetails& d, const juce::String& label, float& out)
    {
        Json labels = enumLabels (d);
        if (! labels.is_array())
            return false;

        const juce::String wanted = label.trim();
        int index = 0;
        for (auto& l : labels)
        {
            if (! l.is_string())
                continue;
            if (juce::String (l.get<std::string>()).trim().equalsIgnoreCase (wanted))
            {
                out = (float) index;
                return true;
            }
            ++index;
        }
        return false;
    }

    Json describe (ErraSynthAudioProcessor& p, const std::string& name)
    {
        Json j;
        j["name"] = name;

        if (const vital::ValueDetails* d = detailsFor (name))
        {
            if (! d->display_name.empty()) j["display"] = d->display_name;
            j["min"] = d->min;
            j["max"] = d->max;
            j["default"] = d->default_value;
            if (! d->display_units.empty()) j["units"] = d->display_units;
            if (! d->local_description.empty()) j["description"] = d->local_description;
            Json labels = enumLabels (*d);
            if (labels.is_array()) j["labels"] = labels;
        }

        auto& controls = controlsOf (p);
        auto it = controls.find (name);
        if (it != controls.end() && it->second != nullptr)
            j["value"] = it->second->value();

        return j;
    }

    // One write path, shared with the editor: the processor owns clamping and
    // host notification, so there is no second copy of that logic to drift.
    // We report back the value that actually landed, post-clamp.
    bool writeControl (ErraSynthAudioProcessor& p, const std::string& name, float value, float& applied)
    {
        applied = value;
        if (! p.setControlValue (name, value))
            return false;

        auto& controls = controlsOf (p);
        auto it = controls.find (name);
        if (it != controls.end() && it->second != nullptr)
            applied = it->second->value();
        return true;
    }

    Json modulationSummary (const std::string& source, const std::string& destination, int index)
    {
        Json j;
        j["index"] = index;
        j["source"] = source;
        j["destination"] = destination;
        return j;
    }
}

// ================== lifecycle ==================
ControlServer::ControlServer (ErraSynthAudioProcessor& p)
    : juce::Thread ("ErraSynth control"), processor (p)
{
}

ControlServer::~ControlServer()
{
    signalThreadShouldExit();
    listener.close();                 // unblocks waitUntilReady
    stopThread (2000);

    clients.clear();
    if (discoveryFile.existsAsFile())
        discoveryFile.deleteFile();
}

juce::File ControlServer::instanceDir()
{
    auto base = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                    .getChildFile ("ErraSynth").getChildFile ("instances");
    base.createDirectory();
    return base;
}

juce::File ControlServer::instanceFileFor (int pid)
{
    return instanceDir().getChildFile (juce::String (pid) + ".json");
}

int ControlServer::basePortFromEnvironment()
{
    if (auto* env = std::getenv ("ERRA_SYNTH_PORT"))
    {
        const int p = juce::String (env).getIntValue();
        if (p > 1024 && p < 65535)
            return p;
    }
    return kDefaultPort;
}

bool ControlServer::start()
{
    const int base = basePortFromEnvironment();

    for (int i = 0; i < kPortAttempts; ++i)
    {
        const int candidate = base + i;
        if (listener.createListener (candidate, "127.0.0.1"))
        {
            port = candidate;
            break;
        }
    }

    if (port == 0)
        return false;

    discoveryFile = instanceFileFor (currentProcessId());
    Json info;
    info["app"] = "ErraSynth";
    info["pid"] = currentProcessId();
    info["port"] = port;
    discoveryFile.replaceWithText (juce::String (info.dump (2)));

    startThread();
    return true;
}

// ================== thread ==================
void ControlServer::run()
{
    while (! threadShouldExit())
    {
        acceptNewClients();

        for (auto& client : clients)
            serviceClient (*client);

        clients.erase (std::remove_if (clients.begin(), clients.end(),
                                       [] (const std::unique_ptr<Client>& c) { return c->socket == nullptr; }),
                       clients.end());

        pushChanges (juce::Time::getMillisecondCounterHiRes() * 0.001);

        wait ((int) (kTickSeconds * 1000.0));
    }
}

void ControlServer::acceptNewClients()
{
    if (listener.waitUntilReady (true, 0) <= 0)
        return;

    while ((int) clients.size() < kMaxClients)
    {
        std::unique_ptr<juce::StreamingSocket> accepted (listener.waitForNextConnection());
        if (accepted == nullptr || ! accepted->isConnected())
            break;

        auto client = std::make_unique<Client>();
        client->socket = std::move (accepted);
        clients.push_back (std::move (client));

        if (listener.waitUntilReady (true, 0) <= 0)
            break;
    }
}

void ControlServer::closeClient (Client& client)
{
    if (client.socket != nullptr)
    {
        client.socket->close();
        client.socket.reset();
    }
}

void ControlServer::send (Client& client, const juce::String& line)
{
    if (client.socket == nullptr || ! client.socket->isConnected())
        return;

    const juce::String out = line + "\n";
    const char* bytes = out.toRawUTF8();
    const int total = (int) std::strlen (bytes);
    int written = 0;

    while (written < total)
    {
        const int n = client.socket->write (bytes + written, total - written);
        if (n <= 0)
        {
            closeClient (client);
            return;
        }
        written += n;
    }
}

void ControlServer::serviceClient (Client& client)
{
    if (client.socket == nullptr)
        return;

    if (! client.socket->isConnected())
    {
        closeClient (client);
        return;
    }

    if (client.socket->waitUntilReady (true, 0) <= 0)
        return;

    char buffer[4096];
    const int n = client.socket->read (buffer, (int) sizeof (buffer), false);
    if (n <= 0)
    {
        closeClient (client);
        return;
    }

    client.pending += juce::String::fromUTF8 (buffer, n);

    // a client that never sends a newline is not speaking our protocol
    if (client.pending.length() > 4 * 1024 * 1024)
    {
        closeClient (client);
        return;
    }

    while (client.socket != nullptr)
    {
        const int newline = client.pending.indexOfChar ('\n');
        if (newline < 0)
            break;

        const juce::String line = client.pending.substring (0, newline).trim();
        client.pending = client.pending.substring (newline + 1);

        if (line.isNotEmpty())
            send (client, dispatch (line, client));
    }
}

// ================== watch ==================
void ControlServer::pushChanges (double now)
{
    bool anyWatching = false;
    for (auto& client : clients)
        if (client->socket != nullptr && client->watching)
            anyWatching = true;

    if (! anyWatching)
        return;

    auto& controls = controlsOf (processor);
    if (watchNames.size() != controls.size())
    {
        watchNames.clear();
        watchValues.clear();
        for (auto& c : controls)
        {
            watchNames.push_back (c.first);
            watchValues.push_back (c.second != nullptr ? c.second->value() : 0.0f);
        }
        watchPresetName = processor.engine().getPresetName();
        return;
    }

    Json changed = Json::object();
    size_t i = 0;
    for (auto& c : controls)
    {
        const float v = c.second != nullptr ? c.second->value() : 0.0f;
        if (std::abs (v - watchValues[i]) > 1.0e-9f)
        {
            changed[c.first] = v;
            watchValues[i] = v;
        }
        ++i;
    }

    const juce::String preset = processor.engine().getPresetName();
    const bool presetChanged = preset != watchPresetName;
    if (changed.empty() && ! presetChanged)
        return;

    watchPresetName = preset;

    for (auto& client : clients)
    {
        if (client->socket == nullptr || ! client->watching)
            continue;

        const double interval = 1.0 / juce::jmax (1.0, client->watchHz);
        if (now - client->lastPush < interval)
            continue;
        client->lastPush = now;

        Json event;
        event["event"] = "changed";
        if (presetChanged) event["preset"] = preset.toStdString();
        if (! changed.empty())
        {
            if (client->watchPrefix.isEmpty())
                event["values"] = changed;
            else
            {
                Json filtered = Json::object();
                const juce::String prefix = client->watchPrefix;
                for (auto it = changed.begin(); it != changed.end(); ++it)
                    if (juce::String (it.key()).startsWith (prefix))
                        filtered[it.key()] = it.value();
                if (! filtered.empty())
                    event["values"] = filtered;
            }
        }
        send (*client, juce::String (event.dump()));
    }
}

// ================== responses ==================
juce::String ControlServer::ok (Json body) const
{
    body["ok"] = true;
    return juce::String (body.dump());
}

juce::String ControlServer::fail (const juce::String& message) const
{
    Json body;
    body["ok"] = false;
    body["error"] = message.toStdString();
    return juce::String (body.dump());
}

// ================== commands ==================
juce::String ControlServer::dispatch (const juce::String& line, Client& client)
{
    Json request;
    try
    {
        request = Json::parse (line.toStdString());
    }
    catch (const std::exception& e)
    {
        return fail (juce::String ("malformed JSON: ") + e.what());
    }

    if (! request.is_object())
        return fail ("expected a JSON object");

    const std::string cmd = request.value ("cmd", std::string());
    Json body;
    if (request.count ("id"))
        body["id"] = request["id"];

    // Merge the request id into the body, then answer. `ok()` used to be the
    // only way out of here, which meant it stamped ok:true over whatever the
    // command had put in the body - so `import` and `save` setting
    // b["ok"] = false on failure were dead lines, and a save that could not
    // write reported success next to saved:false.
    //
    // A body that has already decided it failed goes out with its own fields
    // intact: `saved:false` and the file it tried to write are the useful part
    // of that reply, and collapsing them into an error string would throw away
    // exactly what the caller needs to see.
    auto finish = [&] (Json b) {
        for (auto it = body.begin(); it != body.end(); ++it) b[it.key()] = it.value();
        if (b.count ("ok") && b["ok"].is_boolean() && ! b["ok"].get<bool>())
        {
            if (! b.count ("error"))
                b["error"] = b.value ("message", std::string ("command failed"));
            b["ok"] = false;
            return juce::String (b.dump());
        }
        return ok (b);
    };

    // What an import had to approximate, as a list rather than a sentence: a
    // scan over a library can then rank the gaps instead of counting a string.
    auto stringArrayJson = [] (const std::vector<juce::String>& v)
    {
        Json a = Json::array();
        for (const auto& s : v) a.push_back (s.toStdString());
        return a;
    };

    // ---- introspection ----
    if (cmd == "ping")
        return finish (Json::object());

    if (cmd == "hello" || cmd == "info")
    {
        Json b;
        b["app"] = "ErraSynth";
        b["version"] = "0.4.0";
        b["pid"] = currentProcessId();
        b["port"] = port;
        b["preset"] = processor.engine().getPresetName().toStdString();
        auto& controls = controlsOf (processor);
        b["controls"] = (int) controls.size();
        b["engineParams"] = vital::Parameters::getNumParameters();
        b["protocol"] = 1;
        b["hint"] = "send {\"cmd\":\"help\"} for the command list";
        return finish (b);
    }

    if (cmd == "help")
    {
        Json b;
        b["commands"] = Json::array({
            Json{{"cmd", "hello|info"}, {"does", "identity, port, preset, control count"}},
            Json{{"cmd", "list"}, {"args", "prefix?, names?"}, {"does", "every control with range/units/enum labels/current value"}},
            Json{{"cmd", "get"}, {"args", "name | names[]"}, {"does", "read one or more"}},
            Json{{"cmd", "readout"}, {"args", "name"}, {"does", "diagnose why a driven read differs from its slider: raw, readout state, driven value"}},
            Json{{"cmd", "set"}, {"args", "name, value|label"}, {"does", "write one (clamped to its range)"}},
            Json{{"cmd", "setMany"}, {"args", "values{} | pairs[][name,value]"}, {"does", "write many"}},
            Json{{"cmd", "reset"}, {"args", "name? | prefix?"}, {"does", "back to the parameter default"}},
            Json{{"cmd", "mod"}, {"args", "action=sources|destinations|list|connect|disconnect|set"}, {"does", "the modulation matrix"}},
            Json{{"cmd", "import"}, {"args", "path"}, {"does", "load .fxp / .SerumPreset / .vital"}},
            Json{{"cmd", "save"}, {"args", "path"}, {"does", "write the live state as .vital / .errasynth / .fxp (Serum 1)"}},
            Json{{"cmd", "generate"}, {"args", "prompt, seconds?, name?, path?, endpoint?, model?, key?"},
                                     {"does", "ask the sound-generation service for a short clip and load it into the sample oscillator"}},
            Json{{"cmd", "preset"}, {"does", "current preset name"}},
            Json{{"cmd", "settings"}, {"args", "flagImportGaps? | serumDir? | serum2Dir? | vitalDir? | genEndpoint? | genModel? | genKey? | genMaxSeconds? | aiSettingsOpen?"}, {"does", "read (and optionally set) the editor preferences in settings.json"}},
            Json{{"cmd", "note"}, {"args", "action=on|off|allOff, note, velocity, channel?"}, {"does", "play the built-in keyboard so you can audition"}},
            Json{{"cmd", "watch"}, {"args", "on, hz?, prefix?"}, {"does", "push {\"event\":\"changed\"} lines as values move"}},
            Json{{"cmd", "ping"}, {"does", "liveness"}}
        });
        return finish (b);
    }

    if (cmd == "list" || cmd == "schema")
    {
        const juce::String prefix = juce::String (request.value ("prefix", std::string()));
        Json params = Json::array();
        for (auto& c : controlsOf (processor))
        {
            if (prefix.isNotEmpty() && ! juce::String (c.first).startsWith (prefix))
                continue;
            params.push_back (describe (processor, c.first));
        }
        Json b;
        b["count"] = (int) params.size();
        b["params"] = params;
        return finish (b);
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
                    return fail ("unknown control: " + juce::String (n.get<std::string>()));
                values[resolved] = describe (processor, resolved)["value"];
            }
        }
        else
        {
            const juce::String asked = juce::String (request.value ("name", std::string()));
            const std::string resolved = resolveControlName (processor, asked);
            if (resolved.empty())
                return fail ("unknown control: " + asked);
            return finish (describe (processor, resolved));
        }

        Json b;
        b["values"] = values;
        return finish (b);
    }

    // ---- diagnostics ----
    if (cmd == "readout")
    {
        const juce::String asked = juce::String (request.value ("name", std::string()));
        const std::string resolved = resolveControlName (processor, asked);
        if (resolved.empty())
            return fail ("unknown control: " + asked);
        const float raw = (float) describe (processor, resolved)["value"];
        Json b;
        b["name"] = resolved;
        b["raw"] = raw;
        b["state"] = processor.drivenReadoutState (resolved);
        b["driven"] = processor.drivenControlValue (resolved, raw);
        return finish (b);
    }

    // ---- writes ----
    if (cmd == "set")
    {
        const juce::String asked = juce::String (request.value ("name", std::string()));
        const std::string name = resolveControlName (processor, asked);
        if (name.empty())
            return fail ("unknown control: " + asked);

        float value = 0.0f;
        if (request.count ("label"))
        {
            const vital::ValueDetails* d = detailsFor (name);
            if (d == nullptr || ! valueFromLabel (*d, juce::String (request["label"].get<std::string>()), value))
                return fail ("no such value label for " + juce::String (name));
        }
        else if (request.count ("value"))
        {
            const Json& v = request["value"];
            if (v.is_number())
                value = v.get<float>();
            else if (v.is_string())
            {
                // accept a number in a string, or an enum label
                const juce::String text (v.get<std::string>());
                const vital::ValueDetails* d = detailsFor (name);
                if (d != nullptr && valueFromLabel (*d, text, value))
                { }
                else if (text.containsOnly ("0123456789+-.eE"))
                    value = text.getFloatValue();
                else
                    return fail ("value must be a number or a known label");
            }
            else if (v.is_boolean())
                value = v.get<bool>() ? 1.0f : 0.0f;
            else
                return fail ("value must be a number, string or boolean");
        }
        else
            return fail ("missing 'value'");

        float applied = 0.0f;
        if (! writeControl (processor, name, value, applied))
            return fail ("could not write " + juce::String (name));

        Json b;
        b["name"] = name;
        b["value"] = applied;
        return finish (b);
    }

    if (cmd == "setMany")
    {
        Json applied = Json::object();
        Json errors = Json::array();

        auto one = [&] (const juce::String& askedName, const Json& v)
        {
            const std::string name = resolveControlName (processor, askedName);
            if (name.empty())
            {
                errors.push_back ((juce::String ("unknown control: ") + askedName).toStdString());
                return;
            }

            // A bad value is an error, not a zero. The old form was
            // `v.is_number() ? v.get<float>() : String(...).getFloatValue()`,
            // which turned null, an object, an array and a non-numeric string
            // alike into "" -> 0.0f and then wrote it. A caller sending
            // {"osc_2_level": null} silently got silence instead of a message,
            // and one malformed entry in a batch could write a 0 over a real
            // setting. Same three cases as cmd "set", so the two agree.
            float value = 0.0f;
            if (v.is_number())
                value = v.get<float>();
            else if (v.is_string())
            {
                const juce::String text (v.get<std::string>());
                const vital::ValueDetails* d = detailsFor (name);
                if (d != nullptr && valueFromLabel (*d, text, value))
                { }
                else if (text.containsOnly ("0123456789+-.eE"))
                    value = text.getFloatValue();
                else
                {
                    errors.push_back ((juce::String ("value must be a number or a known label: ")
                                       + askedName).toStdString());
                    return;
                }
            }
            else if (v.is_boolean())
                value = v.get<bool>() ? 1.0f : 0.0f;
            else
            {
                errors.push_back ((juce::String ("value must be a number, string or boolean: ")
                                   + askedName).toStdString());
                return;
            }

            float out = 0.0f;
            if (! writeControl (processor, name, value, out))
                errors.push_back ((juce::String ("could not write ") + askedName).toStdString());
            else
                applied[name] = out;
        };

        // A malformed pair is a per-item error too. It used to fail the whole
        // command, which is worse than it sounds: the entries before it had
        // already been written, so the caller got an error and a half-applied
        // patch. Now every item is attempted and every bad one is named.
        if (request.count ("values") && request["values"].is_object())
            for (auto it = request["values"].begin(); it != request["values"].end(); ++it)
                one (juce::String (it.key()), it.value());
        else if (request.count ("pairs") && request["pairs"].is_array())
        {
            int position = 0;
            for (auto& pair : request["pairs"])
            {
                if (! pair.is_array() || pair.size() != 2)
                    errors.push_back ("pairs[" + std::to_string (position)
                                      + "]: expected [name, value]");
                else
                    one (juce::String (pair[0].get<std::string>()), pair[1]);
                ++position;
            }
        }
        else
            return fail ("setMany needs 'values' or 'pairs'");

        Json b;
        b["applied"] = applied;
        if (! errors.empty()) b["errors"] = errors;
        return finish (b);
    }

    if (cmd == "reset")
    {
        const juce::String prefix = juce::String (request.value ("prefix", std::string()));
        const juce::String single = juce::String (request.value ("name", std::string()));
        int count = 0;

        for (auto& c : controlsOf (processor))
        {
            const vital::ValueDetails* d = detailsFor (c.first);
            if (d == nullptr)
                continue;
            if (single.isNotEmpty() && c.first != resolveControlName (processor, single))
                continue;
            if (single.isEmpty() && prefix.isNotEmpty() && ! juce::String (c.first).startsWith (prefix))
                continue;

            float out = 0.0f;
            if (writeControl (processor, c.first, d->default_value, out))
                ++count;
        }

        Json b;
        b["reset"] = count;
        return finish (b);
    }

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
            return finish (b);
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
            return finish (b);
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
            return finish (b);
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
            if (request.count ("amount"))
            {
                const std::string number = std::to_string (index + 1);
                float out = 0.0f;
                writeControl (processor, "modulation_" + number + "_amount", request["amount"].get<float>(), out);
                if (request.count ("bipolar"))
                    writeControl (processor, "modulation_" + number + "_bipolar",
                                  request["bipolar"].get<bool>() ? 1.0f : 0.0f, out);
                if (request.count ("stereo"))
                    writeControl (processor, "modulation_" + number + "_stereo",
                                  request["stereo"].get<bool>() ? 1.0f : 0.0f, out);
            }
            Json b;
            b["created"] = created;
            b["index"] = index;
            b["source"] = source.toStdString();
            b["destination"] = dest.toStdString();
            return finish (b);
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
            return finish (b);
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
            return finish (b);
        }

        return fail ("unknown mod action: " + juce::String (action));
    }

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
        return finish (b);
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
        return finish (b);
    }

    if (cmd == "preset")
    {
        // The AI page's study loop: list the user's preset library, load one
        // as a reference, then read its values with list/get. Same import
        // machinery as cmd "import", just addressed by name in lastPresetDir.
        if (request.count ("action"))
        {
            const std::string action = request["action"].get<std::string>();

            if (action == "list")
            {
                const juce::File dir = processor.lastPresetDir;
                if (! dir.isDirectory())
                    return fail ("preset dir does not exist: " + dir.getFullPathName());

                static const char* kExts[] = { ".fxp", ".vital", ".json", ".errasynth", ".SerumPreset" };
                Json files = Json::array();
                for (const auto& ext : kExts)
                {
                    juce::Array<juce::File> found;
                    dir.findChildFiles (found, juce::File::findFiles, false,
                                        "*" + juce::String (ext));
                    for (auto& f : found)
                        files.push_back (Json { { "name", f.getFileName().toStdString() },
                                                { "bytes", (int64) f.getSize() } });
                }
                std::sort (files.begin(), files.end(),
                           [] (const Json& a, const Json& b)
                           { return a["name"] < b["name"]; });

                Json b;
                b["dir"] = dir.getFullPathName().toStdString();
                b["files"] = files;
                return finish (b);
            }

            if (action == "load")
            {
                const juce::String name (request.value ("name", std::string()));
                if (name.isEmpty())
                    return fail ("missing 'name'");
                const juce::File file = processor.lastPresetDir.getChildFile (name);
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
                return finish (b);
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

                const juce::File dir = processor.lastPresetDir;
                if (! dir.isDirectory())
                    return fail ("preset dir does not exist: " + dir.getFullPathName());

                static const char* kExts[] = { ".fxp", ".vital", ".json", ".errasynth", ".SerumPreset" };
                std::vector<juce::File> files;
                for (const auto& ext : kExts)
                {
                    juce::Array<juce::File> found;
                    dir.findChildFiles (found, juce::File::findFiles, false,
                                        "*" + juce::String (ext));
                    for (auto& f : found)
                        files.push_back (f);
                }
                std::sort (files.begin(), files.end(),
                           [] (const juce::File& a, const juce::File& b)
                           { return a.getFileName().compareNatural (b.getFileName()) < 0; });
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
                            entry["file"] = f.getFileName().toStdString();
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
                return finish (b);
            }

            return fail ("unknown preset action: " + juce::String (action));
        }

        Json b;
        b["preset"] = processor.engine().getPresetName().toStdString();
        return finish (b);
    }

    // ---- the sample libraries the AI can browse -----------------------------
    // Four libraries on disk - Serum 1, Serum 2, Vital, and the synth's own
    // Documents/ErraSynth tree - each with wavetables the tools can list and
    // load into an oscillator, and presets the tools can read as compact
    // summaries. The foreign folders come from SETUP (settings.json), the env
    // hooks, or the standard install locations, re-derived per call so an edit
    // takes effect at once. Paths from the outside are resolved step by step
    // under the root and ".." is refused, so nothing outside the library can
    // be named.
    // analyze/render and the preset scan batch are disabled: their render
    // loops ran on the message thread and froze the whole UI for as long as
    // the render lasted (processing suspended, so silent too). Bring them
    // back only from a worker thread that owns the engine.
    if (cmd == "analyze" || cmd == "render"
        || (cmd == "preset" && request.value ("action", std::string()) == "scan"))
        return fail ("analysis tools are disabled (they froze the UI; need a worker thread)");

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
            return finish (b);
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
            return finish (b);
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
            return finish (b);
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
                return finish (b);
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
                return finish (b);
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
                return finish (b);
            }

            return fail ("could not read " + file.getFileName().toStdString()
                         + " as a serum 1 fxp, serum 2 fxp or vital preset");
        }

        return fail ("unknown library action (list | wavetables | wavetable_load | preset_read)");
    }

    // ---- editor preferences ----
    // The import report's flag is a user preference, and a preference that can
    // only be flipped by clicking is a preference a script cannot set up (or a
    // test verify). It is the same settings.json the editor writes, so there is
    // one copy of it and no way for the two to disagree. Reading is always
    // allowed; writing only touches the keys that were actually sent.
    // ---- sound generation ----
    //  Ask the configured sound-generation service for a short clip, then put
    //  it in the sample slot. This is the path the AI page's generate tool
    //  takes and the path a script takes, so a test exercises exactly what a
    //  user gets.
    //
    //  The fetch runs here, on the socket thread, and blocks it - which is the
    //  right thread to block, because this call is seconds long by nature and
    //  the caller is waiting for the answer anyway. The swap into the engine is
    //  marshalled to the message thread, because that is the rule every other
    //  engine mutation follows (see the import command).
    if (cmd == "generate")
    {
        auto& prefs = osui::UiSettings::get();

        // The caller may override the connection, which is what lets a test
        // point at a stub service without writing to the user's settings file.
        // Anything not sent comes from the page's own fields.
        const juce::String endpoint = request.count ("endpoint") && request["endpoint"].is_string()
                                          ? juce::String (request["endpoint"].get<std::string>())
                                          : prefs.genEndpoint();
        const juce::String model = request.count ("model") && request["model"].is_string()
                                       ? juce::String (request["model"].get<std::string>())
                                       : prefs.genModel();
        const juce::String key = request.count ("key") && request["key"].is_string()
                                     ? juce::String (request["key"].get<std::string>())
                                     : prefs.genKey();
        const juce::String prompt = juce::String (request.value ("prompt", std::string()));

        if (endpoint.trim().isEmpty())
            return fail ("no sound-generation endpoint is set (fill it in on the AI page, "
                         "or send 'endpoint' with this request)");
        if (prompt.trim().isEmpty())
            return fail ("missing 'prompt'");

        // The ceiling. Clamped rather than refused: a model that asks for a
        // minute gets the ceiling, and the answer says the ceiling applied so
        // it can tell the user why the clip is shorter than they wanted.
        const int cap = prefs.genMaxSeconds();
        double seconds = cap;
        bool clamped = false;
        if (request.count ("seconds") && request["seconds"].is_number())
        {
            seconds = juce::jlimit (0.5, (double) cap, request["seconds"].get<double>());
            clamped = seconds < request["seconds"].get<double>();
        }

        // Where it lands. The generated-material folder inside the user's
        // content tree, so it sits beside presets and wavetables and is
        // something a backup already covers; the name is derived from the
        // prompt so a folder full of takes is still readable.
        juce::String stem = juce::File::createLegalFileName (juce::String (request.value ("name", std::string())));
        if (stem.isEmpty())
            stem = juce::File::createLegalFileName (prompt);
        if (stem.length() > 40)
            stem = stem.substring (0, 40).trim();
        if (stem.isEmpty())
            stem = "generated";
        stem += "_" + juce::String (juce::Time::currentTimeMillis() % 1000000);

        juce::File out = ErraSynthAudioProcessor::generatedAudioDir().getChildFile (stem + ".wav");
        if (request.count ("path") && request["path"].is_string())
        {
            const juce::File asked (juce::String (request["path"].get<std::string>()));
            if (asked.getFullPathName().isNotEmpty())
                out = asked.withFileExtension ("wav");
        }

        // Which dialect the endpoint speaks, from the same rule the AI page
        // uses - a URL naming Seed-Audio's host says which one it is, and a
        // second field for the same fact would be a second place to be wrong
        // about it. A caller may override it for a service whose address does
        // not give it away.
        FxBridge::Protocol protocol = FxBridge::Protocol::OpenAiAudio;
        {
            const juce::String e = endpoint;
            if (e.containsIgnoreCase ("bytedance") || e.containsIgnoreCase ("bytepluses")
                || e.containsIgnoreCase ("/api/v3/tts"))
                protocol = FxBridge::Protocol::SeedAudio;
        }
        if (request.count ("protocol") && request["protocol"].is_string())
        {
            const juce::String p = juce::String (request["protocol"].get<std::string>());
            if (p.equalsIgnoreCase ("seed-audio") || p.equalsIgnoreCase ("seedaudio"))
                protocol = FxBridge::Protocol::SeedAudio;
            else if (p.equalsIgnoreCase ("openai") || p.equalsIgnoreCase ("openai-audio"))
                protocol = FxBridge::Protocol::OpenAiAudio;
        }

        // Seed-Audio takes its length in prose, so the request carries the
        // same clause the AI page would append - literally the same function,
        // so the two paths cannot drift apart by a word. The ceil is applied
        // after the clamp above, so a script asking for 600 gets the cap in
        // the sentence as well as in the answer.
        juce::String toSend = prompt;
        if (protocol == FxBridge::Protocol::SeedAudio)
            toSend = osui::AiPage::withDurationClause (prompt, seconds);

        // The same request the AI page makes, issued the same way, so the two
        // paths cannot drift. A local, temporary bridge: this call owns it from
        // start to finish, which is why it does not live on the server.
        FxBridge bridge;
        juce::String whyNot;
        if (! bridge.start (endpoint, model, key, toSend, seconds, out, whyNot, protocol))
            return fail (whyNot);

        // Wait for it, with the service's own generous timeout plus slack.
        const double began = juce::Time::getMillisecondCounterHiRes();
        while (bridge.isRunning()
               && juce::Time::getMillisecondCounterHiRes() - began < 320000.0)
            juce::Thread::sleep (50);

        if (bridge.isRunning())
            return fail ("the sound-generation service did not answer within 5 minutes");

        const FxBridge::Result r = bridge.takeResult();
        if (! r.ok)
        {
            // Built through fail() rather than finish(), because finish() stamps
            // ok=true and the extra fields would otherwise be attached to a
            // success. A generation that reached the service and was refused is
            // not the same as a request that never left, and the caller can only
            // tell them apart if this says so.
            Json e;
            if (body.count ("id"))
                e["id"] = body["id"];
            e["ok"] = false;
            e["error"] = r.error.toStdString();
            e["httpStatus"] = r.httpStatus;
            e["seconds"] = r.seconds;
            if (r.note.isNotEmpty())
                e["note"] = r.note.toStdString();
            return juce::String (e.dump());
        }

        // Into the slot, on the message thread.
        juce::String swapError;
        {
            juce::WaitableEvent done;
            juce::MessageManager::callAsync ([this, &r, &stem, &swapError, &done]
            {
                swapError = processor.loadGeneratedSample (r.file, stem);
                done.signal();
            });
            if (! done.wait (30000))
                return fail ("loading the generated audio into the sample slot timed out");
        }
        if (swapError.isNotEmpty())
            return fail (swapError);

        Json b;
        b["ok"] = true;
        b["generated"] = true;
        b["seconds_requested"] = seconds;
        b["seconds_clamped"] = clamped;
        b["seconds_cap"] = cap;
        b["took_seconds"] = r.seconds;
        // What the service says it made, when it says. A prose-asked duration
        // is a request and not a guarantee, so this is the field that answers
        // "did it really come back the length I asked for".
        if (r.madeSeconds > 0.0)
            b["seconds_made"] = r.madeSeconds;
        b["protocol"] = (protocol == FxBridge::Protocol::SeedAudio) ? "seed-audio" : "openai-audio";
        b["file"] = r.file.getFullPathName().toStdString();
        b["name"] = stem.toStdString();
        if (r.note.isNotEmpty())
            b["detail"] = r.note.toStdString();
        b["landed_in"] = "sample";
        b["note"] = "loaded into the sample oscillator; sample_on, sample_level, "
                    "sample_destination and filter_1_on were set so it is audible";
        return finish (b);
    }

    if (cmd == "settings")
    {
        auto& prefs = osui::UiSettings::get();

        if (request.count ("flagImportGaps"))
        {
            const Json& v = request["flagImportGaps"];
            const bool on = v.is_boolean() ? v.get<bool>() : (v.is_number() && v.get<float>() != 0.0f);
            prefs.setFlagImportGaps (on);
        }

        // The library folders. Empty means "find it the usual way"; the tools
        // re-derive their roots per call, so a change here lands at once.
        if (request.count ("serumDir") && request["serumDir"].is_string())
            prefs.setSerumDir (juce::String (request["serumDir"].get<std::string>()));
        if (request.count ("serum2Dir") && request["serum2Dir"].is_string())
            prefs.setSerum2Dir (juce::String (request["serum2Dir"].get<std::string>()));
        if (request.count ("vitalDir") && request["vitalDir"].is_string())
            prefs.setVitalDir (juce::String (request["vitalDir"].get<std::string>()));

        // The sound-generation connection. Written here as well as from the AI
        // page so a test can point the synth at a stub service without typing
        // into a text box - the same reason the library folders are settable
        // from here. The key is only ever echoed back as a length, never in
        // clear: a settings dump is a thing that gets pasted into a bug report.
        if (request.count ("genEndpoint") && request["genEndpoint"].is_string())
            prefs.setGenEndpoint (juce::String (request["genEndpoint"].get<std::string>()));
        if (request.count ("genModel") && request["genModel"].is_string())
            prefs.setGenModel (juce::String (request["genModel"].get<std::string>()));
        if (request.count ("genKey") && request["genKey"].is_string())
            prefs.setGenKey (juce::String (request["genKey"].get<std::string>()));
        if (request.count ("genMaxSeconds") && request["genMaxSeconds"].is_number())
            prefs.setGenMaxSeconds (request["genMaxSeconds"].get<int>());

        // Whether the AI page shows its two connection rows. It is a display
        // choice rather than a connection, but it lives in the same file, and
        // exposing it here is what lets the fold be tested without a click.
        if (request.count ("aiSettingsOpen"))
        {
            const Json& v = request["aiSettingsOpen"];
            const bool on = v.is_boolean() ? v.get<bool>() : (v.is_number() && v.get<float>() != 0.0f);
            prefs.setAiSettingsOpen (on);
        }

        Json b;
        b["flagImportGaps"] = prefs.flagImportGaps();
        b["serumDir"] = prefs.serumDir().toStdString();
        b["serum2Dir"] = prefs.serum2Dir().toStdString();
        b["vitalDir"] = prefs.vitalDir().toStdString();
        b["genEndpoint"] = prefs.genEndpoint().toStdString();
        b["genModel"] = prefs.genModel().toStdString();
        b["genKeyLength"] = prefs.genKey().length();
        b["genConfigured"] = prefs.genEndpoint().isNotEmpty();
        b["genMaxSeconds"] = prefs.genMaxSeconds();
        b["aiSettingsOpen"] = prefs.aiSettingsOpen();
        b["file"] = osui::UiSettings::file().getFullPathName().toStdString();
        return finish (b);
    }

    // ---- offline render + acoustic fingerprint ----
    // The parameter dump says what was written; this says what came out.  It is
    // how a converter change gets judged without a host and without ears: run the
    // same preset on the old and the new build and diff the numbers.
    //
    // Both steps run on the message thread - the engine is not thread safe, and
    // the editor polls from there too, so serialising on it is the rule the
    // import path already follows.
    if (cmd == "analyze" || cmd == "render")
    {
        const juce::String path (request.value ("path", std::string()));
        bool imported = false;

        if (path.isNotEmpty())
        {
            const juce::File file (path);
            if (! file.existsAsFile())
                return fail ("no such file: " + path);

            juce::WaitableEvent done;
            juce::MessageManager::callAsync ([this, &file, &imported, &done]
            {
                imported = processor.importPreset (file);
                done.signal();
            });
            if (! done.wait (30000))
                return fail ("preset import timed out");

            if (! imported)
            {
                Json b;
                b["imported"] = false;
                b["ok"] = false;
                b["file"] = file.getFileName().toStdString();
                b["error"] = processor.lastImportMessage.toStdString();
                return juce::String (b.dump());
            }
        }

        const double seconds = juce::jlimit (0.05, 30.0, request.value ("seconds", 2.0));
        const int note = juce::jlimit (0, 127, request.value ("note", 60));
        const float velocity = juce::jlimit (0.0f, 1.0f, request.value ("velocity", 0.8f));

        juce::String payload;
        {
            juce::WaitableEvent done;
            juce::MessageManager::callAsync ([this, seconds, note, velocity, &payload, &done]
            {
                payload = processor.analyseLoadedPreset (seconds, note, velocity);
                done.signal();
            });
            if (! done.wait (60000))
                return fail ("analysis timed out");
        }

        Json analysis;
        try
        {
            analysis = Json::parse (payload.toStdString());
        }
        catch (const std::exception& e)
        {
            return fail (juce::String ("analysis failed: ") + e.what());
        }

        analysis["imported"] = imported;
        if (path.isNotEmpty())
            analysis["file"] = juce::File (path).getFileName().toStdString();
        if (imported)
            analysis["message"] = processor.lastImportMessage.toStdString();
        analysis["notes"] = stringArrayJson (processor.lastImportNotes);
        analysis["dropped"] = stringArrayJson (processor.lastImportDropped);
        analysis["missing"] = stringArrayJson (processor.lastImportMissing);
        return finish (analysis);
    }

    // ---- keyboard (so an agent can hear what it just changed) ----
    if (cmd == "note")
    {
        const std::string action = request.value ("action", std::string ("on"));
        const int channel = juce::jlimit (1, 16, request.value ("channel", 1));
        auto* keyboard = processor.engine().getKeyboardState();
        if (keyboard == nullptr)
            return fail ("no keyboard state");

        if (action == "allOff")
        {
            keyboard->allNotesOff (channel);
            return finish (Json::object());
        }

        const int note = juce::jlimit (0, 127, request.value ("note", 60));
        const float velocity = juce::jlimit (0.0f, 1.0f, request.value ("velocity", 0.8f));

        if (action == "on")
        {
            keyboard->noteOn (channel, note, velocity);
            Json b;
            b["note"] = note;
            b["velocity"] = velocity;
            return finish (b);
        }
        if (action == "off")
        {
            keyboard->noteOff (channel, note, velocity);
            Json b;
            b["note"] = note;
            return finish (b);
        }
        if (action == "chord")
        {
            if (! request.count ("notes") || ! request["notes"].is_array())
                return fail ("chord needs 'notes'");
            Json played = Json::array();
            for (auto& n : request["notes"])
            {
                const int value = juce::jlimit (0, 127, n.get<int>());
                keyboard->noteOn (channel, value, velocity);
                played.push_back (value);
            }
            Json b;
            b["notes"] = played;
            return finish (b);
        }
        return fail ("unknown note action: " + juce::String (action));
    }

    // ---- subscriptions ----
    if (cmd == "watch")
    {
        client.watching = request.value ("on", true);
        client.watchHz = juce::jlimit (0.5, 60.0, request.value ("hz", 30.0));
        client.watchPrefix = juce::String (request.value ("prefix", std::string()));
        client.lastPush = 0.0;
        watchNames.clear();               // force a fresh baseline
        watchValues.clear();

        Json b;
        b["watching"] = client.watching;
        b["hz"] = client.watchHz;
        return finish (b);
    }

    return fail ("unknown cmd: " + juce::String (cmd));
}
