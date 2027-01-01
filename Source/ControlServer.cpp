#include "ControlServer.h"
#include "ErraTrace.h"               // which teardown step froze the host
#include "ControlServerInternal.h"
#include "ControlParameterUnits.h"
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
            if (const auto* d = detailsFor (name))
            {
                const auto kind = parameterUnit (name, *d);
                if (kind != ParamUnit::none)
                {
                    j["physical"] = physicalValue (kind, value);
                    if (kind == ParamUnit::rate)
                    {
                        const auto sync = controls.find (rateSyncKey (name));
                        if (sync != controls.end() && sync->second)
                            j["freeRateActive"] = sync->second->value() == 0.0f;
                    }
                }
                if (name.rfind ("lfo_", 0) == 0 && j.count ("labels"))
                {
                    const int index = (int) std::lround (value);
                    if (index >= 0 && index < (int) j["labels"].size())
                        j["currentLabel"] = j["labels"][index];
                }
            }
        }

        return j;
    }

    // One write path, shared with the editor: the processor owns clamping and
    // host notification, so there is no second copy of that logic to drift.
    // We report back the value that actually landed, post-clamp.
    bool writeControl (ErraSynthAudioProcessor& p, const std::string& name, float value, float& applied)
    {
        auto writeOnce = [&] {
            applied = value;
            if (! p.setControlValue (name, value)) return false;
            auto& controls = controlsOf (p);
            auto it = controls.find (name);
            if (it != controls.end() && it->second != nullptr)
                applied = it->second->value();
            return true;
        };
       #if ERRA_FX_ONLY
        // Host bypass automation can be echoed on the very next process call.
        // Dispatch before mutating so a cancelled queued write has no effect.
        // Strict batches already run on the message thread.
        if (name == "bypass" && ! juce::MessageManager::existsAndIsCurrentThread())
        {
            bool wrote = false;
            return onMessageThread ([&] { wrote = writeOnce(); }, 1500) && wrote;
        }
       #endif
        return writeOnce();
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

    // ==================== where a write may land ====================
    //
    //  Six commands take a path from the caller and write it: save (a preset),
    //  export (wav + preset + sidecar), analyze's wav dump, generate's output,
    //  diagnostics collect, and page snapshot. All six used to take whatever
    //  string arrived. On a desktop that is the point - the user asked for the
    //  file in that folder. Once an agent can drive the port, the same door
    //  writes wherever the agent was told to, and the caller is no longer the
    //  person who will read the consequence: a preset dropped into the Startup
    //  folder runs at next login, and one written over an .exe in Downloads is
    //  a program the user cannot start.
    //
    //  So a write must satisfy two things: it has to land inside the user's own
    //  files, and its name has to be a kind of file this server produces.
    //  Neither rule asks who is calling, which is deliberate - they have to hold
    //  for a confused agent as much as for a hostile one.
    //
    //  Reads are not restricted, and the reason is worth writing down: no
    //  command returns a file's bytes. `import` parses a preset, `sample` and
    //  `transcribe` decode audio, `diagnostics` reports what it *would* collect.
    //  A read here is an oracle about one file, not a copy of it.

    static juce::String folded (juce::String s)
    {
       #if JUCE_WINDOWS
        return s.toLowerCase();            // Windows compares paths that way
       #else
        return s;
       #endif
    }

    // Is `f` inside `dir`, on a path-component boundary? A plain startsWith says
    // yes to DocumentsOld when asked about Documents.
    static bool insideDir (const juce::File& dir, const juce::File& f)
    {
        const juce::String d = folded (dir.getFullPathName());
        const juce::String p = folded (f.getFullPathName());

        if (d.isEmpty() || ! p.startsWith (d))
            return false;
        if (p.length() == d.length())
            return true;

        const auto next = p[d.length()];
        return next == '/' || next == '\\';
    }

    //  Folders whose contents are credentials or run without being asked to.
    //  Matched on whole path components at any depth, because that is where they
    //  actually are: the interesting one is never the root, it is
    //  ~/repos/x/.git/hooks or ~/AppData/Roaming/Microsoft/.../Startup.
    static bool hasForbiddenComponent (const juce::String& path)
    {
        static const char* denied[] = { ".ssh", ".gnupg", ".aws", ".azure", ".kube",
                                        ".docker", ".git", ".password-store", ".config",
                                        "launchagents", "launchdaemons", "autostart",
                                        "startup" };

        juce::StringArray parts;
        parts.addTokens (path.replaceCharacter ('\\', '/'), "/", "");

        for (const auto& part : parts)
        {
            const auto lower = part.toLowerCase();
            for (const auto* d : denied)
                if (lower == d)
                    return true;
        }
        return false;
    }

    // The extensions this server writes. Narrow on purpose: every one of these
    // is data that something else has to open, so a file that lands in the wrong
    // place is a mess rather than a way in.
    static bool isWritableExtension (const juce::String& ext)
    {
        static const char* allowed[] = { ".wav", ".aif", ".aiff", ".flac", ".mp3", ".ogg",
                                         ".fxp", ".vital", ".errasynth", ".errawt",
                                         ".mid", ".midi", ".json", ".zip", ".png" };

        for (const auto* e : allowed)
            if (ext == e)
                return true;
        return false;
    }

    static juce::String allowedExtensions()
    {
        return "wav aif aiff flac mp3 ogg fxp vital errasynth errawt mid midi json zip png";
    }

    juce::String writePathProblem (const juce::File& file)
    {
        const juce::String full = file.getFullPathName();
        if (full.isEmpty())
            return "the path is empty";

        // ---- 1. what it is called -------------------------------------------
        if (! isWritableExtension (file.getFileExtension().toLowerCase()))
            return "refusing to write '" + file.getFileName() + "': this server only "
                   "writes " + allowedExtensions() + " files";

        // ---- 2. where it is --------------------------------------------------
        if (hasForbiddenComponent (full))
            return "refusing to write " + full + ": that folder holds credentials or "
                   "code that runs at login, and the port does not write there";

        const auto home = juce::File::getSpecialLocation (juce::File::userHomeDirectory);
        const auto temp = juce::File::getSpecialLocation (juce::File::tempDirectory);

        const bool inHome  = insideDir (home, file);
        const bool inTemp  = insideDir (temp, file);
        //  The content tree is included by name as well as by position: it lives
        //  under Documents by default, but SETTINGS can put it on another disk,
        //  and the user who moved it there still gets to export into it.
        const bool inContent = insideDir (ErraSynthAudioProcessor::erraSynthContentDir(), file)
                            || insideDir (ErraSynthAudioProcessor::generatedAudioDir(), file);

        if (! inHome && ! inTemp && ! inContent)
            return "refusing to write " + full + ": writes stay inside your own folders ("
                   + home.getFullPathName() + ", the temp folder, or the ErraSynth content "
                   "tree at " + ErraSynthAudioProcessor::erraSynthContentDir().getFullPathName()
                   + ") - choose a path under one of those";

        //  Under the home folder, two subtrees are off limits even though they
        //  are the user's: the application data (except our own two folders,
        //  which hold settings and skins) and anything that starts an app at
        //  login. Both are inside the profile, so the rule above does not cover
        //  them.
        if (inHome && ! inTemp && ! inContent)
        {
            const auto appData = home.getChildFile ("AppData");     // Windows
            const auto library = home.getChildFile ("Library");     // macOS

            const auto roaming  = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
            const auto oursRoam = roaming.getChildFile ("ErraSynth");
            const auto oursLocal = home.getChildFile ("AppData").getChildFile ("Local").getChildFile ("ErraSynth");

            if ((insideDir (appData, file) && ! insideDir (oursRoam, file) && ! insideDir (oursLocal, file))
                || (insideDir (library, file) && ! insideDir (oursRoam, file)))
                return "refusing to write " + full + ": application data is not a place for "
                       "presets or audio, and only ErraSynth's own folder there is writable";
        }

        return {};
    }

    bool writePathAllowed (const juce::File& file)
    {
        return writePathProblem (file).isEmpty();
    }

    // ==================== where a request may be sent ====================
    //
    //  The mirror of the rule above for the other direction. A write has to land
    //  somewhere the user owns; a `generate` has to go somewhere the caller can
    //  plausibly own. The two cases are not symmetric, because the trust is not:
    //  an endpoint that lives in SETTINGS is a decision the user made and can
    //  see, while one that arrives in the request is a one-off the caller
    //  invented - and being able to reach the port is not the same as being the
    //  user, which is the whole reason the port checks tokens at all.
    //
    //  So a request-supplied endpoint may name a machine on this network:
    //  loopback, the private ranges, and names only the local resolver answers.
    //  That is exactly the set for which "the caller could have made this
    //  request itself" is true, which is what makes allowing it cost nothing;
    //  and it covers every self-hosted TTS setup, which is why it is not
    //  narrower than that. Anywhere else has to be written into SETTINGS first:
    //  a configured endpoint persists, shows on the AI page and survives a
    //  restart, and spending the user's key and bandwidth on a host is the kind
    //  of thing that should take a decision rather than a parameter.
    //
    //  A scheme outside http/https is refused for both sources. `file:` is not a
    //  network request at all - URL::createInputStream serves it by reading the
    //  disk, and the body then comes back through the JSON error path, which
    //  would make this a local file reader by accident.

    //  "https://user:pw@host:8443/path?q" -> "host". Bracketed IPv6 keeps its
    //  brackets; a bare IPv6 has several colons, so only a single-colon tail is
    //  read as a port.
    static juce::String hostOfEndpoint (const juce::String& endpoint)
    {
        juce::String s = endpoint.trim();

        //  A scheme is only a scheme when it is spelled "://". A bare
        //  "127.0.0.1:9880" is what the AI page's field also accepts, and the
        //  colon there is a port, not a scheme separator.
        if (const auto p = s.indexOf ("://"); p > 0)
            s = s.substring (p + 3);

        if (const auto at = s.indexOfChar ('@'); at >= 0)
        {
            const auto slash = s.indexOfChar ('/');
            if (slash < 0 || at < slash)     // credentials, not a path with an @ in it
                s = s.substring (at + 1);
        }

        int cut = s.length();
        for (const auto c : { '/', '?', '#' })
            if (const auto i = s.indexOfChar (c); i >= 0)
                cut = juce::jmin (cut, i);
        s = s.substring (0, cut).trim();

        if (s.startsWithChar ('['))
        {
            if (const auto close = s.indexOfChar (']'); close > 0)
                s = s.substring (0, close + 1);
        }
        else if (const auto colon = s.lastIndexOfChar (':');
                 colon > 0 && s.indexOfChar (':') == colon)
        {
            s = s.substring (0, colon);
        }

        return s.toLowerCase();
    }

    static bool isLocalNetworkHost (const juce::String& host)
    {
        if (host.isEmpty())
            return false;

        if (host == "localhost" || host == "::1" || host == "[::1]" || host.startsWith ("127."))
            return true;

        if (host.startsWith ("10.") || host.startsWith ("192.168.")
            || host.startsWith ("169.254.") || host.startsWith ("[fd")
            || host.startsWith ("[fe80"))
            return true;

        //  172.16.0.0/12 is 172.16 through 172.31, not all of 172.
        if (host.startsWith ("172."))
        {
            const auto second = host.fromFirstOccurrenceOf (".", false, false)
                                    .upToFirstOccurrenceOf (".", false, false);
            if (const int n = second.getIntValue(); n >= 16 && n <= 31)
                return true;
        }

        if (host.endsWith (".local") || host.endsWith (".localdomain")
            || host.endsWith (".lan") || host.endsWith (".internal")
            || host.endsWith (".home.arpa") || host.endsWith (".home"))
            return true;

        //  A single label ("tts-box", "nas") is answered by the local resolver
        //  or by nothing: public DNS does not serve one, so it names a machine
        //  on this network by construction. Bare IPv6 is excluded - a URL has to
        //  bracket it, and the bracketed forms were handled above.
        return host.indexOfChar ('.') < 0 && host.indexOfChar (':') < 0;
    }

    juce::String endpointProblem (const juce::String& endpoint, bool fromRequest)
    {
        const juce::String e = endpoint.trim();
        if (e.isEmpty())
            return "the endpoint is empty";

        // ---- 1. the scheme --------------------------------------------------
        juce::String scheme = "http";        // what a bare host:port means
        if (const auto p = e.indexOf ("://"); p > 0)
            scheme = e.substring (0, p).toLowerCase();
        else if (e.startsWithIgnoreCase ("file:"))
            scheme = "file";                 // file:/c:/x, no double slash

        if (scheme != "http" && scheme != "https")
            return "refusing to send a request to '" + e + "': only http and https "
                   "endpoints can be reached. A file: address is not a service, it is "
                   "a file on this disk";

        const juce::String host = hostOfEndpoint (e);
        if (host.isEmpty())
            return "refusing to send a request to '" + e + "': it names no host";

        // ---- 2. the destination, for a name the caller made up --------------
        //  The same host spelled out in the request is the configured endpoint
        //  and is not second-guessed; what is judged is a destination that only
        //  exists in this one request.
        if (fromRequest && ! isLocalNetworkHost (host)
            && host != hostOfEndpoint (osui::UiSettings::get().genEndpoint()))
            return "refusing to send a request to '" + e + "': `endpoint` may name a "
                   "machine on this network - loopback, a private address, or a local "
                   "name like 'tts-box' - and nothing else. For a service on the "
                   "internet, put it in SETTINGS first (`settings genEndpoint=...`): a "
                   "configured endpoint is a decision that persists and shows on the AI "
                   "page, which is what sending a request there takes";

        return {};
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

    // Only the acceptor mutates connections. Finish its iteration before
    // walking the vector, then cancel all queued jobs before joining any one.
    notify();
    waitForThreadToExit (-1);
    for (auto& connection : connections)
        connection->signalThreadShouldExit();
    releaseClientSockets();
    for (auto& connection : connections)
        connection->waitForThreadToExit (-1);
    connections.clear();
    expireOfflineEngine (true);
    ERRA_TRACE ("  ~control server connections joined");

    if (ownsDiscoveryCard())
        discoveryFile.deleteFile();
    ERRA_TRACE ("  ~control server exit");
}

juce::File ControlServer::instanceDir()
{
   #if JUCE_LINUX
    // Match the companion client. Only instance cards use this root.
    const auto xdg = juce::SystemStats::getEnvironmentVariable ("XDG_CONFIG_HOME", {});
    const auto home = juce::File::getSpecialLocation (juce::File::userHomeDirectory);
    auto profile = xdg.startsWithChar ('/') ? juce::File (xdg) : juce::File();
    if (profile == juce::File() || profile == profile.getParentDirectory())
    {
        if (home == juce::File() || home == home.getParentDirectory()) return {};
        profile = home.getChildFile (".config");
    }
   #else
    const auto profile = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
   #endif
    // An unresolved profile must never turn a private registration into a
    // root-relative file. Leave the synth usable without external control.
    if (profile == juce::File() || profile == profile.getParentDirectory()) return {};
    // A valid profile may be temporarily unwritable. Retry directory creation
    // with the card, without changing the profile or the listener's identity.
    return profile.getChildFile ("ErraSynth").getChildFile ("instances");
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
    const auto directory = instanceDir();
    if (directory == juce::File()) return false;
    const int base = basePortFromEnvironment();

    for (int i = 0; i < kPortAttempts && base + i <= 65535; ++i)
    {
        const int candidate = base + i;
        if (listener.createListener (candidate, "127.0.0.1"))
        {
            port = candidate;
            break;
        }
    }

    if (port == 0)
    {
        //  Every port in the range is taken. The plugin is still perfectly
        //  usable - it is just not reachable from outside, and a client that
        //  looks for it finds nothing rather than an error. Saying so in a file
        //  next to the instance cards is the difference between "the synth has no
        //  external control" and "something else on this machine is holding 25
        //  ports"; the second is a five-second fix and the first is a bug report.
        const juce::File note = directory.getParentDirectory()
                                    .getChildFile ("control_port_exhausted.log");
        note.getParentDirectory().createDirectory();
        note.appendText (juce::Time::getCurrentTime().toISO8601 (true)
                         + "  pid " + juce::String (currentProcessId())
                         + "  tried " + juce::String (base) + "-"
                         + juce::String (juce::jmin (65535, base + kPortAttempts - 1))
                         + ", all in use\n");
        ERRA_TRACE ("control server: no free port in range, gave up");
        return false;
    }

    //  Drawn before the card is written, so the first card a client can read
    //  already carries the token that card is for. 128 bits from the same UUID
    //  generator the plugin uses for everything else that needs to be unique;
    //  nothing here has to be cryptographically unpredictable beyond that, and a
    //  guessable-token attack would have to reach the port first.
    token = juce::Uuid().toString();

    // Multiple modules in a DAW do not share C++ statics. Even the first
    // hosted instance needs its own lifetime-specific name. Keep the legacy
    // first card for the standalone, private draft worker and headless probes.
    {
        static juce::CriticalSection registration;
        const juce::ScopedLock lock (registration);
        const auto pid = juce::String (currentProcessId());
        discoveryFile = directory.getChildFile (pid + ".json");
        const auto wrapper = processor.wrapperType;
        if ((wrapper != juce::AudioProcessor::wrapperType_Standalone
             && wrapper != juce::AudioProcessor::wrapperType_Undefined)
            || discoveryFile.exists())
            discoveryFile = directory.getChildFile (pid + "-" + juce::String (port)
                                                     + "-" + instanceId() + ".json");
        writeDiscoveryCard();
    }

    if (startThread())
        return true;

    listener.close();
    if (ownsDiscoveryCard())
        discoveryFile.deleteFile();
    discoveryFile = juce::File();
    port = 0;
    return false;
}

bool ControlServer::ownsDiscoveryCard() const
{
    if (discoveryFile == juce::File() || ! discoveryFile.existsAsFile() || discoveryFile.isSymbolicLink()
        || discoveryFile.getSize() > 4096)
        return false;

    const auto info = Json::parse (discoveryFile.loadFileAsString().toStdString(), nullptr, false);
    return info.is_object() && info.count ("app") && info["app"] == "ErraSynth"
           && info.count ("pid") && info["pid"] == currentProcessId()
           && info.count ("port") && info["port"] == port
           && info.count ("token") && info["token"] == token.toStdString();
}

void ControlServer::writeDiscoveryCard()
{
    Json info;
    info["app"] = "ErraSynth";
    info["pid"] = currentProcessId();
    info["port"] = port;
    info["token"] = token.toStdString();

    // Publish only a complete file. A *.json temporary is visible to discovery.
    const auto dir = discoveryFile.getParentDirectory();
    const auto publish = [&]
    {
        if (dir.createDirectory().failed() || discoveryFile.exists())
            return false;
        juce::TemporaryFile temp (discoveryFile, dir.getChildFile (juce::Uuid().toString() + ".tmp"));
        return temp.getFile().appendText (juce::String (info.dump (2)))
               && temp.overwriteTargetFileWithTemporary() && ownsDiscoveryCard();
    };
    const bool published = publish();
    const auto now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    nextCardTouch = now + (published ? kCardHeartbeatSeconds : 1);
}

void ControlServer::heartbeatCard (double now)
{
    if (discoveryFile == juce::File() || now < nextCardTouch)
        return;

    if (discoveryFile.exists() || discoveryFile.isSymbolicLink())
    {
        if (ownsDiscoveryCard())
        {
            const bool touched = discoveryFile.setLastModificationTime (juce::Time::getCurrentTime());
            nextCardTouch = now + (touched ? kCardHeartbeatSeconds : 1);
            return;
        }

        // Allow transient file locks to clear without producing duplicate cards.
        if (discoveryFile.existsAsFile() && ! discoveryFile.isSymbolicLink()
            && ! juce::FileInputStream (discoveryFile).openedOk())
        {
            nextCardTouch = now + 1.0;
            return;
        }

        // A sibling may have taken the legacy path, or a third party may have
        // truncated even our unique card. Keep the old entry intact. Re-publish
        // the same live identity under an unused name, never the blocked one.
        const auto stem = juce::String (currentProcessId()) + "-" + juce::String (port)
                        + "-" + instanceId();
        const auto regular = discoveryFile.getSiblingFile (stem + ".json");
        discoveryFile = regular.exists() || regular.isSymbolicLink()
                          ? regular.getSiblingFile (stem + "-" + juce::Uuid().toString() + ".json")
                          : regular;
    }

    writeDiscoveryCard();
}

// The accept loop cannot wait for other ports. Old builds may have a live
// listener without a heartbeat. Only a port we have actually bound rules out
// another owner. Leave unreadable, ambiguous and unrelated records alone.
int ControlServer::pruneStaleCards()
{
    const auto self = discoveryFile;
    const auto deadline = juce::Time::getMillisecondCounterHiRes() + 25.0;
    if (! self.getParentDirectory().isDirectory()) return 0;
    const auto cutoff = juce::Time::getCurrentTime()
                      - juce::RelativeTime::seconds ((double) kCardStaleSeconds);
    const auto yieldToClient = [&]
    {
        return threadShouldExit() || juce::Time::getMillisecondCounterHiRes() >= deadline
               || listener.waitUntilReady (true, 0) != 0;
    };

    int removed = 0, examined = 0;
    for (const auto& entry : juce::RangedDirectoryIterator (self.getParentDirectory(), false, "*.json",
                                                            juce::File::findFiles))
    {
        if (removed >= kCardSweepMax || examined >= kCardExamMax || yieldToClient())
            break;

        const auto card = entry.getFile();
        if (card == self || card.isSymbolicLink()) continue;
        const auto stamp = card.getLastModificationTime();
        if (stamp >= cutoff) continue;
        ++examined;
        if (card.getSize() > 4096) continue;

        const auto info = Json::parse (card.loadFileAsString().toStdString(), nullptr, false);
        if (! info.is_object() || ! info.count ("app") || info["app"] != "ErraSynth"
            || ! info.count ("port") || ! info["port"].is_number_integer() || info["port"] != port
            || ! info.count ("pid") || ! info["pid"].is_number_integer() || info["pid"] <= 0
            || info["pid"] == currentProcessId()
            || ! info.count ("token") || ! info["token"].is_string() || info["token"] == "")
            continue;
        const juce::String owner (info["pid"].dump());
        const auto leaf = card.getFileName();
        if (leaf != owner + ".json" && ! leaf.startsWith (owner + "-" + juce::String (port) + "-"))
            continue;

        if (yieldToClient()) break;
        if (card.getLastModificationTime() == stamp && card.deleteFile())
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
//
//  What is left on the control thread is only what has to be single: accepting,
//  reaping connections that have finished, and keeping the discovery card warm.
//  Commands run on the connection's own thread - see Connection, and the note in
//  ControlServer.h for what is shared and why it is safe.
void ControlServer::run()
{
    // Make startup handshakes the first work on this thread. Maintenance is
    // optional and runs once, after startup, only when the listener is idle.
    const auto sweepAfter = juce::Time::getMillisecondCounterHiRes() * 0.001 + 2.0;
    bool swept = false;
    while (! threadShouldExit())
    {
        acceptNewClients();
        reapFinishedConnections();

        const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
        heartbeatCard (now);
        expireOfflineEngine (false);

        if (! swept && now >= sweepAfter && connections.empty()
            && listener.waitUntilReady (true, 0) == 0)
        {
            swept = true;
            pruneStaleCards();
            continue;
        }

        wait ((int) (kTickSeconds * 1000.0));
    }
}

ControlServer::Connection::Connection (ControlServer& ownerToUse,
                                       std::unique_ptr<juce::StreamingSocket> accepted)
    : juce::Thread ("errasynth connection"), owner (ownerToUse)
{
    client.socket = std::move (accepted);
}

ControlServer::Connection::~Connection()
{
    //  The owner closes the socket and joins before this runs; the signal here is
    //  for the case where construction failed and startThread was never called.
    signalThreadShouldExit();
}

void ControlServer::Connection::closeSocket()
{
    if (client.socket != nullptr)
        client.socket->close();
}

void ControlServer::Connection::run()
{
    while (! threadShouldExit())
    {
        //  Watch first, so a quiet connection still publishes: this thread is the
        //  only one that touches the baseline, which is why it lives on Client
        //  now rather than on the server.
        const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
        owner.pushChanges (client, now);
        owner.pushAudio (client, now);
        owner.serviceClient (client);

        if (! client.isOpen())
            break;

        //  wait() rather than a sleep: ~ControlServer signals this thread and
        //  expects it to see that within the same tick, not one tick later.
        wait ((int) (kTickSeconds * 1000.0));
    }

    //  This connection may still hold a listener on the audio tap when it goes
    //  away without an explicit `listen off` (a killed client, a disconnect, or
    //  a server teardown). Leaking that count would keep write() copying into
    //  the ring forever.
    if (client.listening)
    {
        client.listening = false;
        owner.processor.audioTap().removeListener();
    }

    //  Close, do not reset. The destructor joins this thread, then lets the
    //  unique_ptr go; resetting here would be a second writer to a pointer the
    //  destructor is about to touch.
    if (client.socket != nullptr)
        client.socket->close();

    client.closed = true;
    finished = true;
}

void ControlServer::acceptNewClients()
{
    //  The readiness test is at the top of the loop, not the bottom: a refused
    //  connection branches to `continue`, and without this it would land in
    //  waitForNextConnection() with nothing queued and park the control thread -
    //  no accepts, no reaping, no card heartbeat - until the next client
    //  happened to connect. That is exactly the kind of silent stall this whole
    //  change is about.
    while (! threadShouldExit())
    {
        if (listener.waitUntilReady (true, 0) <= 0)
            break;

        std::unique_ptr<juce::StreamingSocket> accepted (listener.waitForNextConnection());
        if (accepted == nullptr || ! accepted->isConnected())
            break;

        if ((int) connections.size() >= kMaxClients)
        {
            //  Drain first, then answer. Closing a socket that still has unread
            //  data makes TCP send RST instead of FIN, and the client loses the
            //  very line that says why it was refused - it sees a reset instead.
            //  The caller has already sent its first request by the time this
            //  runs, so the unread bytes are exactly that request.
            {
                char junk[1024];
                while (accepted->waitUntilReady (true, 0) > 0)
                    if (accepted->read (junk, (int) sizeof (junk), false) <= 0)
                        break;
            }

            //  Name the instance, not just the reason: discovery treats a live
            //  answer as proof the port belongs to a running synth, and without
            //  pid/port here a full server would have to be reported as "no
            //  instance at all" - which is the one wrong answer.
            Json body;
            body["ok"] = false;
            body["error"] = "too many clients: " + std::to_string (kMaxClients)
                            + " connections are being served right now "
                              "(close one, or run fewer in parallel)";
            body["code"] = "TOO_MANY_CLIENTS";
            body["pid"] = currentProcessId();
            body["port"] = port;
            const juce::String line = juce::String (body.dump()) + "\n";
            accepted->write (line.toRawUTF8(), (int) std::strlen (line.toRawUTF8()));
            accepted->close();
            continue;      // top-of-loop test decides whether more are queued
        }

        auto connection = std::make_unique<Connection> (*this, std::move (accepted));

        if (! connection->startThread())
        {
            //  No thread means nothing will ever answer on this socket. Close it
            //  and move on: a client reads a disconnect, which is honest, rather
            //  than a connection that is open and silent forever.
            ERRA_TRACE ("  control: could not start a connection thread, dropping");
            connection->closeSocket();
            continue;
        }

        connections.push_back (std::move (connection));
    }
}

void ControlServer::reapFinishedConnections()
{
    for (auto it = connections.begin(); it != connections.end(); )
    {
        if (! (*it)->hasFinished())
        {
            ++it;
            continue;
        }

        //  run() has already returned; this only reaps the thread object. The
        //  join is bounded because the thread is finished by definition.
        (*it)->waitForThreadToExit (-1);
        it = connections.erase (it);
    }
}

void ControlServer::closeClient (Client& client)
{
    //  A connection that was listening must stop counting as a listener before
    //  the socket disappears; every other exit (connection thread end, server
    //  teardown) funnels through here or checks the flag itself.
    if (client.listening)
    {
        client.listening = false;
        processor.audioTap().removeListener();
    }

    //  Close, mark it, keep the object: the thread that serves this connection
    //  tests isOpen() and walks away, and the destructor still has a valid
    //  unique_ptr to let go of.
    if (client.socket != nullptr)
        client.socket->close();

    client.closed = true;
}

// The destructor's version: close every handle, keep every object. Closing the
// socket is the part a blocked read() or write() can actually see - the same
// mechanism, for the same reason, as FxBridge::cancel() and AIProvider::abort().
void ControlServer::releaseClientSockets()
{
    for (auto& connection : connections)
        connection->closeSocket();
}

void ControlServer::send (Client& client, const juce::String& line)
{
    if (! client.isOpen())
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
    if (! client.isOpen())
        return;

    //  A real wait rather than a zero-timeout poll: this thread has nothing else
    //  to do, so an idle connection should cost nothing at all. 20 ms keeps a
    //  watch push inside its own budget and still returns immediately when a
    //  request arrives.
    if (client.socket->waitUntilReady (true, (int) (kTickSeconds * 1000.0)) <= 0)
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

    while (client.isOpen() && ! threadShouldExit())
    {
        const int newline = client.pending.indexOfChar ('\n');
        if (newline < 0)
            break;

        const juce::String line = client.pending.substring (0, newline).trim();
        client.pending = client.pending.substring (newline + 1);

        if (line.isNotEmpty())
        {
            send (client, dispatch (line, client));

            //  A connection that has spent its three wrong guesses is dropped
            //  *after* the refusal went out, so the caller reads a proper
            //  UNAUTHORIZED instead of watching the socket vanish.
            if (client.closeAfterReply)
            {
                closeClient (client);
                break;
            }
        }
    }
}

// ================== watch ==================
//
//  Serves one connection, on that connection's thread. The baseline used to be
//  one per server because one thread served everyone; now each connection keeps
//  its own, which also means a slow watcher's rate limit cannot hold up another
//  watcher.
void ControlServer::pushChanges (Client& client, double now)
{
    if (! client.isOpen() || ! client.watching)
        return;

    const double interval = 1.0 / juce::jmax (1.0, client.watchHz);
    if (now - client.lastPush < interval)
        return;

    auto& controls = controlsOf (processor);
    if (client.watchNames.size() != controls.size())
    {
        client.watchNames.clear();
        client.watchValues.clear();
        for (auto& c : controls)
        {
            client.watchNames.push_back (c.first);
            client.watchValues.push_back (c.second != nullptr ? c.second->value() : 0.0f);
        }
        client.watchPresetName = processor.engine().getPresetName();
        return;
    }

    Json changed = Json::object();
    size_t i = 0;
    for (auto& c : controls)
    {
        const float v = c.second != nullptr ? c.second->value() : 0.0f;
        if (std::abs (v - client.watchValues[i]) > 1.0e-9f)
        {
            changed[c.first] = v;
            client.watchValues[i] = v;
        }
        ++i;
    }

    const juce::String preset = processor.engine().getPresetName();
    const bool presetChanged = preset != client.watchPresetName;
    if (changed.empty() && ! presetChanged)
        return;

    client.watchPresetName = preset;
    client.lastPush = now;

    Json event;
    event["event"] = "changed";
    if (presetChanged) event["preset"] = preset.toStdString();
    if (! changed.empty())
    {
        if (client.watchPrefix.isEmpty())
            event["values"] = changed;
        else
        {
            Json filtered = Json::object();
            const juce::String prefix = client.watchPrefix;
            for (auto it = changed.begin(); it != changed.end(); ++it)
                if (juce::String (it.key()).startsWith (prefix))
                    filtered[it.key()] = it.value();
            if (! filtered.empty())
                event["values"] = filtered;
        }
    }
    send (client, juce::String (event.dump()));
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

juce::String ControlServer::fail (const juce::String& message, const juce::String& code) const
{
    Json body;
    body["ok"] = false;
    body["error"] = message.toStdString();
    body["code"] = code.toStdString();
    return juce::String (body.dump());
}

//  The one gate every socket request has to clear. Three outcomes:
//
//    - the token is right: the connection is marked and the request proceeds;
//    - it is missing or wrong: UNAUTHORIZED, with the rule spelled out, because
//      the caller is usually a client of ours that simply has not been taught
//      where the token lives - the message is the documentation;
//    - that was the third wrong guess: same refusal, and the connection is
//      dropped by the caller.
//
//  The token may be repeated on later requests. Nothing requires it, but a
//  stateless client (one call, one connection) has no other way to say who it
//  is, and rejecting it would be a rule with no purpose.
juce::String ControlServer::authenticate (const Json& request, Client& client)
{
    if (client.authenticated)
        return {};

    const std::string sent = request.value ("token", std::string());

    if (token.isNotEmpty() && ! sent.empty() && juce::String (sent) == token)
    {
        client.authenticated = true;
        client.authFailures = 0;
        return {};
    }

    if (++client.authFailures >= kAuthFailuresBeforeClose)
        client.closeAfterReply = true;

    return fail ("Local registration unavailable or changed. Use the Bridge from "
                 "the same profile and verify this instance again.",
                 "UNAUTHORIZED");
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

    //  Before the command is even looked at. A refused caller learns the rule
    //  and nothing else - not the command table, not the control names, not
    //  whether the control it asked for exists.
    if (! client.authenticated)
        if (auto refusal = authenticate (request, client); refusal.isNotEmpty())
            return refusal;

    const std::string cmd = request.value ("cmd", std::string());

    Json envelope;
    if (request.count ("id"))
        envelope["id"] = request["id"];

    if (request.count ("expectedInstanceId") && request.at ("expectedInstanceId") != instanceId().toStdString())
        return fail ("instance changed; copy a new prompt from the intended synth");

    if (request.count ("checkId") && cmd != "get")
        return fail ("use get with checkId only", "BAD_ARGUMENT");
    if ((request.count ("previewId") || request.count ("allowStoppedAudio")) && cmd != "applyParameterPreview")
        return fail ("use previewId and allowStoppedAudio only with applyParameterPreview", "BAD_ARGUMENT");
    // A misplaced preview option must never turn an intended read into a write.
    if (request.count ("dryRun") || request.count ("dry_run") || request.count ("audition")
        || (request.count ("presetEdit") && cmd != "previewParameters"))
        return fail ("use previewParameters for a read-only parameter preview", "BAD_ARGUMENT");

    //  The five commands that can take seconds - one renders and suspends audio
    //  for the duration, one waits on a remote service for up to 320 s, one runs
    //  a model, and export/render are the first one under another name - take
    //  turns with each other. Everything else runs concurrently: that is the
    //  point of serving each connection on its own thread, and it is why a `get`
    //  no longer stands behind somebody else's `analyze`.
    //
    //  Order matters inside the lock only for the engine: two renders at once
    //  would both suspend audio, and a generate that loads its result while a
    //  render is measuring would measure a patch that changed under it.
    const bool heavy = (cmd == "modules" && request.count ("action") && request["action"] == "measure")
                        || cmd == "analyze" || cmd == "analyzeIsolated" || cmd == "render" || cmd == "export"
                        || cmd == "transcribe" || cmd == "generate";

    if (heavy)
    {
        // The editor joins its preview worker on close. Never queue it behind
        // a network job that may itself be waiting for the message thread.
        if (client.audition != nullptr)
        {
            const juce::ScopedTryLock previewLock (heavyCommandLock);
            if (! previewLock.isLocked()) return fail ("renderer busy", "PATCH_BUSY");
            if (threadShouldExit() || juce::Thread::currentThreadShouldExit())
                return fail ("preview cancelled");
            return runFamilies (request, envelope, client);
        }
        const juce::ScopedLock lock (heavyCommandLock);
        if (threadShouldExit()) return fail ("instance closing");
        return runFamilies (request, envelope, client);
    }

    return runFamilies (request, envelope, client);
}

juce::String ControlServer::runFamilies (const Json& request, const Json& envelope, Client& client)
{
    const std::string cmd = request.value ("cmd", std::string());

    // This guard covers only local bridge operations. It is never taken in
    // processBlock. Avoid queueing stale edits behind a long measurement.
    const auto action = request.count ("action") && request["action"].is_string()
                          ? request["action"].get<std::string>() : std::string();
    // applyParameterPreview reserves the same lock for each message-thread
    // visit, releasing it while observing the host between the two visits.
    const bool patch = cmd == "modules" || cmd == "analyze" || cmd == "analyzeIsolated" || cmd == "render" || cmd == "export"
        || cmd == "set" || cmd == "setMany" || cmd == "setManyStrict" || cmd == "setPresetParameters"
        || cmd == "previewParameters" || cmd == "reset" || cmd == "mod"
        || cmd == "undo" || cmd == "redo" || cmd == "save" || cmd == "saveSnapshot"
        || cmd == "import" || (cmd == "preset" && action == "load")
        || (cmd == "library" && action.find ("wavetable_") == 0);
    const juce::ScopedTryLock reservation (patchCommandLock, false);
    if (patch && ! reservation.retryLock())
        return fail ("another patch edit or render is in progress; read back before retrying", "PATCH_BUSY");

    if (auto r = handleIntrospect (request, envelope); r.isNotEmpty()) return r;
    if (auto r = handleRead       (request, envelope); r.isNotEmpty()) return r;
    // Only ordinary socket edits. Keep local tools, previews and presetEdit
    // on their existing paths. Resolve the owning project before replying.
    if (client.socket && processor.wrapperType == juce::AudioProcessor::wrapperType_VST3 && processor.supportsPresetEdit()
        && (cmd == "set" || cmd == "setMany" || cmd == "setManyStrict" || cmd == "reset"))
    {
        juce::String result;
        if (! onMessageThread ([&] {
            DirectWrites writes;
            result = handleWrite (request, envelope, &writes);
            for (const auto& change : writes)
                if (change.second.first != change.second.second)
                {
                    processor.notifyBridgeParameterEdit();
                    break;
                }
        })) return fail ("parameter edit did not complete; read back before retrying");
        return result;
    }
    if (auto r = handleWrite      (request, envelope); r.isNotEmpty()) return r;
    if (auto r = handleMod        (request, envelope); r.isNotEmpty()) return r;
    if (auto r = handlePreset     (request, envelope); r.isNotEmpty()) return r;
    if (auto r = handleAnalyze    (request, envelope, client.audition); r.isNotEmpty()) return r;
    //  Right after analyze: both answer "what does this measure", and the docs
    //  that describe one are the docs a reader checks the other against.
    if (auto r = handleSample     (request, envelope); r.isNotEmpty()) return r;
    //  The editor comes right after the measurements: `page` is how anything
    //  visual gets verified, and it is the only command that needs a window.
    if (auto r = handlePage       (request, envelope); r.isNotEmpty()) return r;
    if (cmd == "modules") return handleModules (request);
    if (auto r = handleLibrary    (request, envelope); r.isNotEmpty()) return r;
    if (auto r = handleGenerate   (request, envelope); r.isNotEmpty()) return r;
    // Last of the positional families, and the only one that takes no client
    // state: it neither pushes watch events nor depends on who is asking.
    if (auto r = handleDiagnostics (request, envelope); r.isNotEmpty()) return r;
    if (auto r = handleSkin        (request, envelope); r.isNotEmpty()) return r;
    if (auto r = handleNote       (request, client, envelope); r.isNotEmpty()) return r;
    //  Right after note/watch: the second push family, and the only one whose
    //  events carry PCM rather than changed values.
    if (auto r = handleListen     (request, client, envelope); r.isNotEmpty()) return r;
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
