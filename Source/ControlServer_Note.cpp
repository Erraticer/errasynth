// // Auditioning and subscriptions: note plays the built-in keyboard so an
// agent can hear what it just changed, and watch pushes changed-value
// lines to the client that asked for them.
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
    // The held-note list is a set of (channel, note) that remembers press order.
    // A repeated press does not stack - the keyboard state does not stack either,
    // so two entries would mean a release that sends the note off twice and a
    // count that lies about how many keys were down.
    void rememberNote (std::vector<std::pair<int, int>>& held, int channel, int note)
    {
        const auto key = std::make_pair (channel, note);
        if (std::find (held.begin(), held.end(), key) == held.end())
            held.push_back (key);
    }

    void forgetNote (std::vector<std::pair<int, int>>& held, int channel, int note)
    {
        const auto key = std::make_pair (channel, note);
        const auto it = std::find (held.begin(), held.end(), key);
        if (it != held.end())
            held.erase (it);
    }
}

int ControlServer::releaseHeldNotes()
{
    std::vector<std::pair<int, int>> mine;
    {
        const juce::ScopedLock sl (heldNotesLock);
        mine.swap (heldNotes);
    }

    if (mine.empty())
        return 0;

    // The registry is cleared even if the keyboard is gone: the notes it names
    // cannot be sounding without one, and keeping them would make the next call
    // repeat a release that already has nowhere to go.
    if (auto* keyboard = processor.engine().getKeyboardState())
        for (const auto& key : mine)
            keyboard->noteOff (key.first, key.second, 0.0f);

    return (int) mine.size();
}

juce::String ControlServer::handleNote (const Json& request, Client& client, const Json& envelope)
{
    const std::string cmd = request.value ("cmd", std::string());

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

            // "Everything" has to mean every channel, and a client is allowed to
            // have pressed one this call did not name. The list knows them; the
            // extra noteOff for the channel just cleared lands on notes that are
            // already releasing, which the synth ignores.
            releaseHeldNotes();
            return reply (Json::object(), envelope);
        }

        // Undoes whatever is still down from earlier calls, without touching a
        // note the user is playing themselves. The page runs this when a turn
        // ends; a client can run it for the same reason.
        if (action == "release")
        {
            Json b;
            b["released"] = releaseHeldNotes();
            return reply (b, envelope);
        }

        const int note = juce::jlimit (0, 127, request.value ("note", 60));
        const float velocity = juce::jlimit (0.0f, 1.0f, request.value ("velocity", 0.8f));

        if (action == "on")
        {
            keyboard->noteOn (channel, note, velocity);
            {
                // Written after the press, not before: a note the keyboard
                // refused (nobody listening, a null engine) must not leave an
                // entry that a later release would send to a key that never
                // went down.
                const juce::ScopedLock sl (heldNotesLock);
                rememberNote (heldNotes, channel, note);
            }
            Json b;
            b["note"] = note;
            b["velocity"] = velocity;
            return reply (b, envelope);
        }
        if (action == "off")
        {
            keyboard->noteOff (channel, note, velocity);
            {
                const juce::ScopedLock sl (heldNotesLock);
                forgetNote (heldNotes, channel, note);
            }
            Json b;
            b["note"] = note;
            return reply (b, envelope);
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
                {
                    // After the press, and never across it: the keyboard takes
                    // its own lock inside noteOn and calls the synth from there,
                    // so holding this one around it only orders two locks that
                    // nothing needs ordered.
                    const juce::ScopedLock sl (heldNotesLock);
                    rememberNote (heldNotes, channel, value);
                }
                played.push_back (value);
            }
            Json b;
            b["notes"] = played;
            return reply (b, envelope);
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
        client.watchNames.clear();        // force a fresh baseline over this connection
        client.watchValues.clear();

        Json b;
        b["watching"] = client.watching;
        b["hz"] = client.watchHz;
        return reply (b, envelope);
    }

    return {};
}
