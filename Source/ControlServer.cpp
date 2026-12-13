#include "ControlServer.h"
#include "ErraTrace.h"               // which teardown step froze the host
#include "ControlServerInternal.h"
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
#else
 #include <unistd.h>
#endif

namespace
{
    // Levenshtein distance, folded by the caller. Only ever runs on a rejection
    // path (a name that already failed two lookups) or on the matrix's short
    // connection list, so the quadratic cost is paid once per mistake rather
    // than once per command.
    int editDistance (const juce::String& a, const juce::String& b)
    {
        const int n = a.length(), m = b.length();
        if (n == 0) return m;
        if (m == 0) return n;

        std::vector<int> prev ((size_t) m + 1), cur ((size_t) m + 1);
        for (int j = 0; j <= m; ++j)
            prev[(size_t) j] = j;

        for (int i = 1; i <= n; ++i)
        {
            cur[0] = i;
            for (int j = 1; j <= m; ++j)
            {
                const int cost = a[i - 1] == b[j - 1] ? 0 : 1;
                cur[(size_t) j] = juce::jmin (juce::jmin (prev[(size_t) j] + 1,
                                                          cur[(size_t) (j - 1)] + 1),
                                              prev[(size_t) (j - 1)] + cost);
            }
            prev.swap (cur);
        }
        return prev[(size_t) m];
    }
}

namespace errasynth_control
{
    // The pid is what makes the discovery file per-instance, so a constant here
    // is not cosmetic: every instance on the machine would publish and read the
    // same file, and a standalone beside a DAW - or two plugins in one host -
    // would answer each other's lookups.  Returning 0 was that bug waiting for a
    // macOS build to happen.
    int currentProcessId()
    {
    #if JUCE_WINDOWS
        return (int) GetCurrentProcessId();
    #else
        return (int) ::getpid();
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

    int nameDistance (const juce::String& a, const juce::String& b)
    {
        return editDistance (a, b);
    }

    juce::String foldIdentifier (const juce::String& text)
    {
        juce::String out;
        out.preallocateBytes ((size_t) text.length());
        for (auto c : text)
            if (juce::CharacterFunctions::isLetterOrDigit (c))
                out += juce::CharacterFunctions::toLowerCase (c);
        return out;
    }

    std::vector<juce::String> controlNameList (ErraSynthAudioProcessor& p)
    {
        auto& controls = controlsOf (p);
        std::vector<juce::String> names;
        names.reserve (controls.size());
        for (const auto& c : controls)
            if (c.second != nullptr)
                names.push_back (juce::String (c.first));
        return names;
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

        // The third spelling: the display name with its spaces turned into
        // underscores, which is what a caller does when it treats a label as an
        // identifier. "Reverb Mix" is reverb_dry_wet, and "reverb_mix" is what
        // someone writes after reading the label back - close enough to the
        // answer that refusing it costs a whole round trip. Two spellings were
        // not enough because the model is not reading the same table we are.
        //
        // Folding can collide, and a collision is answered with nothing rather
        // than with a guess: quietly resolving to the wrong control is a worse
        // failure than the rejection whose suggestions will name both.
        const juce::String folded = foldIdentifier (input);
        if (folded.isEmpty())
            return {};

        std::string found;
        int matches = 0;
        for (const auto& name : controlNameList (p))
            if (foldIdentifier (name) == folded)
            {
                found = name.toStdString();
                ++matches;
            }

        for (int i = 0; i < count; ++i)
        {
            const vital::ValueDetails* d = vital::Parameters::getDetails (i);
            if (d == nullptr || d->display_name.empty())
                continue;
            if (! hasControl (p, d->name))
                continue;
            if (foldIdentifier (juce::String (d->display_name)) != folded)
                continue;
            if (found != d->name)       // engine name and display name of one control
            {
                found = d->name;
                ++matches;
            }
        }

        return matches == 1 ? found : std::string();
    }

    juce::String nearestNames (const juce::String& asked,
                               const std::vector<juce::String>& candidates,
                               int limit)
    {
        const juce::String folded = foldIdentifier (asked);
        if (folded.isEmpty() || candidates.empty())
            return {};

        std::vector<std::pair<int, juce::String>> scored;
        scored.reserve (candidates.size());
        for (const auto& c : candidates)
        {
            const juce::String fc = foldIdentifier (c);
            if (fc.isEmpty())
                continue;
            // Length alone rules most names out: "level" is not a near miss for
            // a forty-character destination, and skipping those keeps the scan
            // proportional to the plausible set rather than to the whole table.
            if (std::abs (fc.length() - folded.length()) > juce::jmax (3, folded.length() / 2))
                continue;
            scored.emplace_back (editDistance (folded, fc), c);
        }
        if (scored.empty())
            return {};

        std::sort (scored.begin(), scored.end(),
                   [] (const std::pair<int, juce::String>& x,
                       const std::pair<int, juce::String>& y)
                   { return x.first != y.first ? x.first < y.first : x.second < y.second; });

        // A candidate only gets offered if it is genuinely close. Half a dozen
        // unrelated names dressed up as "did you mean" would be worse than none:
        // the caller would try them.
        const int cutoff = juce::jmax (2, folded.length() / 3);
        juce::String out;
        int shown = 0;
        for (const auto& s : scored)
        {
            if (shown >= limit || s.first > cutoff)
                break;
            if (shown > 0)
                out << ", ";
            out << s.second;
            ++shown;
        }
        return out;
    }

    std::string unknownName (const juce::String& head, const juce::String& asked,
                             const std::vector<juce::String>& candidates)
    {
        juce::String s = head + ": " + asked;
        const juce::String near = nearestNames (asked, candidates);
        if (near.isNotEmpty())
            s << "; did you mean: " << near;
        else
            s << "; nothing close - list the names rather than guessing again";
        return s.toStdString();
    }

    juce::String filesNear (const juce::File& dir, const juce::String& asked, int limit)
    {
        if (! dir.isDirectory())
            return {};

        std::vector<juce::String> pool;
        for (const auto& e : juce::RangedDirectoryIterator (dir, false, "*",
                                                            juce::File::findFiles))
            pool.push_back (e.getFile().getFileNameWithoutExtension());

        // Stems only, because that is how `list` reports a preset and how a
        // caller types one back. A guess that includes ".vital" folds to
        // "pluck16vital" and would not match its own file.
        return nearestNames (asked, pool, limit);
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

    double semitoneFrequencyHz (const std::string& name, const juce::String& units, float value)
    {
        if (units.trim() != "semitones")
            return 0.0;

        const juce::String n (name);
        if (! n.endsWith ("_cutoff") && ! n.endsWith ("_center"))
            return 0.0;

        // Note 69 is 440 Hz and every semitone multiplies by 2^(1/12); the
        // engine's cutoff runs 8..136, which is 13 Hz to 21 kHz. Nothing in
        // the reply says where the numbering starts, and the offset is the
        // whole answer: read as MIDI notes without the 69 offset, the same
        // number is an octave or two out, and nothing in the result looks
        // wrong enough to check.
        const double hz = 440.0 * std::pow (2.0, ((double) value - 69.0) / 12.0);

        // A whole Hz below 1 kHz, none above: "900 Hz" and "1200 Hz" are what
        // the readouts say, and the decimals a raw conversion carries are
        // noise that invites copying.
        return hz >= 1000.0 ? std::round (hz) : std::round (hz * 10.0) / 10.0;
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
        {
            const float value = it->second->value();
            j["value"] = value;

            const juce::String units = j.count ("units") != 0
                                           ? juce::String (j["units"].get<std::string>()) : juce::String();
            if (const double hz = semitoneFrequencyHz (name, units, value); hz > 0.0)
                j["hz"] = hz;
        }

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
        // Both numbers, and `slot` first: the engine counts from 0 and the
        // matrix page counts from 1, and the one thing that must never happen
        // again is a reply that says "index" to a caller who is about to pass it
        // back as a slot. mod_curve's slot is 1-based, so index 0 -> slot 1, and
        // saying only one of the two left the caller to guess which.
        Json j;
        j["slot"] = index + 1;
        j["index"] = index;
        j["source"] = source;
        j["destination"] = destination;
        return j;
    }

    Json stringArrayJson (const std::vector<juce::String>& v)
    {
        Json a = Json::array();
        for (const auto& s : v) a.push_back (s.toStdString());
        return a;
    }
}   // namespace errasynth_control

// The command handlers live in their own translation units; this is how they
// reach the helpers above without every call site spelling the namespace out.
using namespace errasynth_control;

// ================== lifecycle ==================
ControlServer::ControlServer (ErraSynthAudioProcessor& p)
    : juce::Thread ("ErraSynth control"), processor (p)
{
}

ControlServer::~ControlServer()
{
    ERRA_TRACE ("  ~control server enter");
    signalThreadShouldExit();
    listener.close();                 // unblocks waitUntilReady
    ERRA_TRACE ("  ~control server listener closed");

    // Release the sockets *before* waiting, not after - the ordering rule
    // ~AiPage's destructor states, and the one this file still had backwards.
    // A control thread parked in socket->write() (a client that stopped
    // reading, which is what a crashed AI page or MCP tool leaves behind)
    // cannot see a flag; the socket is the only handle that reaches it.
    //
    // The cost of getting it wrong is not a slow close but a forced one:
    // juce::Thread::stopThread() kills the thread when the wait runs out, and
    // its own source calls that "very bad karma ... bound to be locks and
    // events left in silly states" (juce_Thread.cpp).  A thread killed while
    // inside a command that talks to the host can strand a lock the host itself
    // needs, and that is a permanent freeze rather than a slow shutdown.
    releaseClientSockets();
    ERRA_TRACE ("  ~control server client sockets released");

    // BEGIN, not a completion line: if the 2 s is not enough the thread is
    // killed where it stands.  The dt= on the next line is then the measurement
    // - a dt at or above the timeout means it was killed, not joined.
    ERRA_TRACE_BEGIN ("  ~control server stopThread (2000 ms, then it kills)");
    stopThread (2000);
    ERRA_TRACE ("  ~control server thread stopped");

    clients.clear();
    if (discoveryFile.existsAsFile())
        discoveryFile.deleteFile();
    ERRA_TRACE ("  ~control server exit");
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
    writeDiscoveryCard();

    startThread();
    return true;
}

void ControlServer::writeDiscoveryCard()
{
    Json info;
    info["app"] = "ErraSynth";
    info["pid"] = currentProcessId();
    info["port"] = port;
    discoveryFile.replaceWithText (juce::String (info.dump (2)));
    lastCardTouch = juce::Time::getMillisecondCounterHiRes() * 0.001;
}

void ControlServer::heartbeatCard (double now)
{
    if (discoveryFile == juce::File())
        return;
    if (now - lastCardTouch < (double) kCardHeartbeatSeconds)
        return;

    //  Missing means another instance's sweep took it while this one was quiet -
    //  asleep, stopped in a debugger, thrashing. Write it back rather than only
    //  re-stamping a file that is not there; that is what makes the sweep safe
    //  to run without knowing which pids are real.
    if (discoveryFile.existsAsFile())
    {
        //  Metadata only: no temp file, no window in which a client can read a
        //  half-written card, and nothing for the antivirus filter to inspect.
        discoveryFile.setLastModificationTime (juce::Time::getCurrentTime());
        lastCardTouch = now;
    }
    else
    {
        writeDiscoveryCard();
    }
}

// Does anything still listen there? A refused connect on loopback returns in
// microseconds, so this is cheap enough to ask per candidate card.
static bool portAnswers (int p)
{
    juce::StreamingSocket probe;
    const bool live = probe.connect ("127.0.0.1", p, 200);
    if (live)
        probe.close();
    return live;
}

int ControlServer::pruneStaleCards()
{
    const auto self = instanceFileFor (currentProcessId());
    const auto now = juce::Time::getCurrentTime();
    const auto cutoff = now - juce::RelativeTime::seconds ((double) kCardStaleSeconds);

    int removed = 0, examined = 0;
    for (const auto& entry : juce::RangedDirectoryIterator (instanceDir(), false, "*.json",
                                                            juce::File::findFiles))
    {
        if (removed >= kCardSweepMax || examined >= kCardExamMax)
            break;                    // see the constants: the rest waits a launch

        const auto card = entry.getFile();
        //  Never our own: a process whose card was just written is not stale,
        //  but the check costs nothing and keeps this safe to call twice.
        if (card == self)
            continue;
        if (card.getLastModificationTime() >= cutoff)
            continue;                 // still being touched: its owner is alive

        ++examined;

        //  Age alone cannot decide this. Any instance running a build older than
        //  the heartbeat - every DAW instance that was already open when this
        //  version was installed - writes its card once and never again, so an
        //  age test would delete the card of a perfectly live plugin (measured:
        //  it did, on the first launch, taking FL Studio's instance off the map
        //  while its port was still answering). The port is the fact; the age
        //  window only keeps this from probing every card in a large folder on
        //  every launch.
        int cardPort = 0;
        const auto parsed = Json::parse (card.loadFileAsString().toStdString(), nullptr, false);
        if (! parsed.is_discarded())
            cardPort = parsed.value ("port", 0);

        //  A card claiming the port this very instance is listening on cannot
        //  describe anyone else: one port has one listener, and that is us. It
        //  used to be refreshed by the probe below - a card saying 9765 probed
        //  9765, got our own answer, and was kept alive forever. That is how the
        //  2500-card pile on port 9765 would have survived its own sweep.
        if (cardPort > 0 && cardPort == port)
        {
            if (card.deleteFile())
                ++removed;
            continue;
        }

        if (cardPort > 0 && portAnswers (cardPort))
        {
            //  Alive but not heartbeating: keep it findable by refreshing it on
            //  its owner's behalf. The cost of being wrong here (a port some
            //  other app has since taken) is one card that outlives its owner.
            card.setLastModificationTime (now);
            continue;
        }

        if (card.deleteFile())
            ++removed;
    }

    if (examined > 0)
    {
        const juce::String note = "  discovery: examined " + juce::String (examined)
                                    + ", removed " + juce::String (removed)
                                    + ", my port " + juce::String (port);
        ERRA_TRACE (note.toRawUTF8());
    }
    return removed;
}

// ================== thread ==================
void ControlServer::run()
{
    //  Off the constructor's thread on purpose: on a folder that has been
    //  collecting cards since the first release this deletes thousands of files,
    //  and each one costs a filter-driver round trip. The control thread is the
    //  one place a stall is harmless.
    const int swept = pruneStaleCards();
    {
        const juce::String note = "  discovery: swept " + juce::String (swept) + " stale card(s)";
        ERRA_TRACE (note.toRawUTF8());
    }

    while (! threadShouldExit())
    {
        acceptNewClients();

        for (auto& client : clients)
            serviceClient (*client);

        clients.erase (std::remove_if (clients.begin(), clients.end(),
                                       [] (const std::unique_ptr<Client>& c) { return c->socket == nullptr; }),
                       clients.end());

        const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
        pushChanges (now);
        heartbeatCard (now);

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

// The destructor's version: close the handle, keep the object.  closeClient()
// above is called by the control thread on itself, where resetting the
// unique_ptr is safe; calling it from the destructor would reset a pointer the
// thread may be inside right now.  Closing the socket is the part a blocked
// read() or write() can actually see - the same mechanism, for the same reason,
// as FxBridge::cancel() and AIProvider::abort().
void ControlServer::releaseClientSockets()
{
    for (auto& client : clients)
        if (client->socket != nullptr)
            client->socket->close();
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

// The reply envelope: whatever the command put in the body, plus the caller's
// request id, then the ok/fail convention applied once.
//
// `ok()` used to be the only way out of a command, which meant it stamped
// ok:true over whatever the body said - so the b["ok"] = false that import and
// save set on failure were dead lines, and a save that could not write
// reported success next to saved:false. A body that has already decided it
// failed now goes out as a failure with its own fields intact: saved:false and
// the file it tried to write are the useful part of that reply, and collapsing
// them into an error string throws away exactly what the caller needs to see.
juce::String ControlServer::reply (Json b, const Json& envelope) const
{
    for (auto it = envelope.begin(); it != envelope.end(); ++it)
        b[it.key()] = it.value();

    if (b.count ("ok") && b["ok"].is_boolean() && ! b["ok"].get<bool>())
    {
        if (! b.count ("error"))
            b["error"] = b.value ("message", std::string ("command failed"));
        b["ok"] = false;
        return juce::String (b.dump());
    }
    return ok (b);
}

// The router. Every command family lives in its own translation unit now:
//
//   handleIntrospect  ping, hello/info, help
//   handleRead        list/schema, get, readout
//   handleWrite       set, setMany, reset, undo, redo, undoInfo
//   handleMod         the modulation matrix
//   handlePreset      import, save, preset
//   handlePage        page (bring a tab to the front, for screenshots) and
//                     shapetest (what a wave shape rebuild costs)
//   handleAnalyze     analyze/render/export - measurements of the loaded patch,
//                     and the wav + preset + sidecar set built from one render
//   handleLibrary     the four on-disk sample libraries
//   handleGenerate    generate, settings
//   handleNote        note, watch
//   handlePattern     pattern (the piano roll's notes: get / set / clear / load / export)
//   handleDiagnostics diagnostics (plan / collect / open)
//   handleSkin        skin (the 59 colour slots and the shape block: list / get /
//                     set / setMany / reset / save / load / style / setStyle -
//                     the only family that writes the editor's appearance rather
//                     than an engine control)
//
// A handler returns an empty string when the request is not one of its own, so
// the order of the calls below decides who sees what. No family claims
// `analyze`/`render` but handleAnalyze, so its position is free now.
//
// It did have to sit after handlePreset while it was a refusal: `preset
// action=scan` is handlePreset's, and the refusal also answered it. That is
// gone - the refusal is gone with it - so the two no longer interact.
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

    Json envelope;
    if (request.count ("id"))
        envelope["id"] = request["id"];

    if (auto r = handleIntrospect (request, envelope); r.isNotEmpty()) return r;
    if (auto r = handleRead       (request, envelope); r.isNotEmpty()) return r;
    if (auto r = handleWrite      (request, envelope); r.isNotEmpty()) return r;
    if (auto r = handleMod        (request, envelope); r.isNotEmpty()) return r;
    if (auto r = handlePreset     (request, envelope); r.isNotEmpty()) return r;
    if (auto r = handleAnalyze    (request, envelope); r.isNotEmpty()) return r;
    //  Right after analyze: both answer "what does this measure", and the docs
    //  that describe one are the docs a reader checks the other against.
    if (auto r = handleSample     (request, envelope); r.isNotEmpty()) return r;
    //  The editor comes right after the measurements: `page` is how anything
    //  visual gets verified, and it is the only command that needs a window.
    if (auto r = handlePage       (request, envelope); r.isNotEmpty()) return r;
    if (auto r = handleLibrary    (request, envelope); r.isNotEmpty()) return r;
    if (auto r = handleGenerate   (request, envelope); r.isNotEmpty()) return r;
    // Last of the positional families, and the only one that takes no client
    // state: it neither pushes watch events nor depends on who is asking.
    if (auto r = handleDiagnostics (request, envelope); r.isNotEmpty()) return r;
    if (auto r = handleSkin        (request, envelope); r.isNotEmpty()) return r;
    if (auto r = handleNote       (request, client, envelope); r.isNotEmpty()) return r;
    // `pattern` is claimed by no other family (its cmd is not one of theirs), so
    // its position is free; it sits here because that is where the piano roll
    // sits in the router's own list above.
    if (auto r = handlePattern    (request, envelope); r.isNotEmpty()) return r;

    //  Transcription writes the pattern, so it sits next to `pattern` rather
    //  than with the measurements: a reader looking for "what puts notes on the
    //  roll" should find both in the same place.
    if (auto r = handleTranscribe (request, envelope); r.isNotEmpty()) return r;

    return fail ("unknown cmd: " + juce::String (cmd));
}
