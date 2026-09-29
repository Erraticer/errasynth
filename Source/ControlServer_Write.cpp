// // Writing state: set (one control), setMany (a batch, reported per
// item rather than failing wholesale), and reset (back to the
// parameter defaults). All three go through the same single write
// path as the editor.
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

juce::String ControlServer::handleWrite (const Json& request, const Json& envelope)
{
    const std::string cmd = request.value ("cmd", std::string());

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
        return reply (b, envelope);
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
        return reply (b, envelope);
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
        return reply (b, envelope);
    }

    return {};
}
