#pragma once

// ============================================================================
//  Diagnostics - the SETTINGS page's "please send me your logs" button.
//
//  What this is for
//  ---------------
//  The plugin has been writing traces all along (Source/ErraTrace.h explains
//  why, and Source/ui/ModDrag.h and PluginProcessor.cpp's traceImport() add two
//  more), but a user who hits a bug had no way to find them, no way to tell
//  which build they came from, and no way to hand them over. "Send me
//  %APPDATA%\ErraSynth" is an instruction that works on exactly the machines
//  where nothing is wrong.
//
//  So: one button, one zip, and a README-* inside it that explains what the
//  files are to whoever opens it - which is usually not us.
//
//  What it deliberately does NOT do
//  --------------------------------
//  It does not copy the user's whole log folder. There was one
//  shutdown_trace_<pid>.log per plugin instantiation and 495 of them on this
//  machine; a bundle that size is not a bundle, it is the problem. A small
//  number of the newest of each family goes in, erratrace::rotateLogs() is
//  asked to tidy the folder first, and SUMMARY.txt says how much was left
//  behind so the difference is visible rather than silent.
//
//  It does not include anything that carries a secret. settings.json is
//  included with key/token/secret-bearing fields replaced; ErraSynth.settings,
//  hang_captures/ and Windows' own crash dumps are named in the README with
//  their paths and left alone, because they are large and are the user's call.
//
//  Both halves of that are stated inside the bundle, not just here.
// ============================================================================

#include <juce_audio_processors/juce_audio_processors.h>
#include "json/json.h"
#include <algorithm>
#include <string>
#include <vector>

#include "PluginProcessor.h"
#include "UiSettings.h"
#include "UiFont.h"

#include "../ErraTrace.h"
#include "erra_build_stamp.h"
#include "synth_parameters.h"

#include <atomic>

namespace osui
{
namespace diagnostics
{
    // ---- identity ----------------------------------------------------------
    //  ERRA_* macros come from the header CMake writes into the build tree
    //  (cmake/ErraBuildStamp.h.in). The reason the plugin can answer at all is
    //  in that file and in CMakeLists' comment beside the stamp.

    inline juce::String version()     { return juce::String (ERRA_VERSION); }
    inline juce::String commit()      { return juce::String (ERRA_GIT_COMMIT); }
    inline juce::String buildStamp()  { return juce::String (ERRA_BUILD_STAMP); }
    inline bool         builtDirty()  { return ERRA_GIT_DIRTY != 0; }

    //  One line, for the row under the buttons: the two things a report is
    //  useless without, always visible while the overlay is open.
    inline juce::String buildLine()
    {
        return "commit " + commit() + (builtDirty() ? "+dirty" : "") + "  built " + buildStamp();
    }

    //  What the host told this editor about scaling, and what the window
    //  actually got: written by ErraSynthEditor (setScaleFactor / resized), read
    //  by the summary and by the line under the DIAGNOSTICS row.
    //
    //  One number here answers a question no screenshot can: did the host ever
    //  say "you are on a 150% display", or is it drawing us at 100% and
    //  stretching the window? A host that does the latter produces text that is
    //  the right size and still soft - indistinguishable from "our rendering is
    //  broken" until this says which of the two it is.
    struct WindowScaling
    {
        std::atomic<float> hostScale { -1.0f };   // negative: never asked
        std::atomic<int>   editorW { 0 }, editorH { 0 };
    };

    inline WindowScaling& windowScaling()
    {
        static WindowScaling s;
        return s;
    }

    /** The display's own scale.

        `Desktop::getGlobalScaleFactor()` looks like the obvious answer and is
        the wrong one: it is JUCE's global override, 1.0 unless something called
        setGlobalScaleFactor, and on Windows the real HiDPI factor lives on the
        display. Reading the display is what makes this line a fact about the
        machine rather than about our own settings.
    */
    inline float displayScale()
    {
        if (const auto* d = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
            return (float) d->scale;

        return 1.0f;
    }

    /** The same three numbers on one line, for the SETTINGS page.

        The summary only exists inside a bundle, and asking a user to write an
        archive before they can tell whether the host ever reported a scale is
        the wrong way round - so the line that decides it sits under the build
        stamp, where it is readable the moment the overlay opens.
    */
    inline juce::String scalingLine()
    {
        const auto& w = windowScaling();
        const float asked = w.hostScale.load();

        juce::String s = asked < 0.0f ? juce::String ("host scale: never asked")
                                      : "host scale " + juce::String (asked, 3);

        s << "   display " << juce::String (displayScale(), 3);

        if (w.editorW.load() > 0)
            s << "   window " << w.editorW.load() << " x " << w.editorH.load();

        return s;
    }

    //  The folder every trace file is written to. Delegated to ErraTrace so that
    //  what this reads is what the writers write - one definition, no second
    //  copy of the per-platform rule.
    inline juce::File logDirectory()
    {
        const std::string dir = erratrace::logDirectory();
        return dir.empty() ? juce::File() : juce::File (juce::String (dir));
    }

    //  Which wrapper the host loaded. Asked of the processor rather than read
    //  out of a compile-time macro: this project's sources are compiled once
    //  into a shared code target that all three formats link, so
    //  JucePlugin_Build_VST3, _VST and _Standalone are all 1 in this very
    //  translation unit at the same time and none of them answers the question.
    inline juce::String formatName (const ErraSynthAudioProcessor& proc)
    {
        const char* d = juce::AudioProcessor::getWrapperTypeDescription (proc.wrapperType);
        return (d != nullptr && *d != '\0') ? juce::String (d) : juce::String ("unknown");
    }

    inline juce::String bundleFileName()
    {
        return "ErraSynth-diagnostics-" + commit() + "-"
             + juce::Time::getCurrentTime().formatted ("%Y%m%d-%H%M") + ".zip";
    }

    // ---- the log folder, as a set of numbers -------------------------------

    struct LogFile
    {
        juce::File file;
        juce::String name;
        juce::int64 size = 0;
        juce::Time time;
    };

    struct Family
    {
        juce::String prefix;
        int count = 0;
        juce::int64 bytes = 0;
        juce::Time newest, oldest;
    };

    //  Kept in step with rotateLogs()'s table: the pair is what makes "how much
    //  is there" and "what gets deleted" agree about what a family is.
    inline const std::vector<juce::String>& logFamilies()
    {
        static const std::vector<juce::String> families
        {
            "shutdown_trace_", "shutdown_stall_", "drag_trace_", "hang_trace_"
        };
        return families;
    }

    inline std::vector<LogFile> familyFiles (const juce::File& dir, const juce::String& prefix)
    {
        std::vector<LogFile> out;

        if (! dir.isDirectory())
            return out;

        for (const auto& e : juce::RangedDirectoryIterator (dir, false, prefix + "*.log",
                                                            juce::File::findFiles))
        {
            LogFile l;
            l.file = e.getFile();
            l.name = l.file.getFileName();
            l.size = l.file.getSize();
            l.time = l.file.getLastModificationTime();
            out.push_back (l);
        }

        // Newest first, so "take the first N" is "take the most recent".
        std::sort (out.begin(), out.end(),
                   [] (const LogFile& a, const LogFile& b) { return a.time > b.time; });
        return out;
    }

    inline Family countFamily (const juce::File& dir, const juce::String& prefix)
    {
        Family f;
        f.prefix = prefix;

        for (const auto& l : familyFiles (dir, prefix))
        {
            if (f.count == 0) { f.newest = l.time; f.oldest = l.time; }
            else
            {
                if (l.time > f.newest) f.newest = l.time;
                if (l.time < f.oldest) f.oldest = l.time;
            }

            ++f.count;
            f.bytes += l.size;
        }

        return f;
    }

    //  How many things are in one sub-folder of the log directory. Used for the
    //  three folders a bundle deliberately does not reach into, so the preview
    //  can say "12 captures, not included" instead of quietly omitting them -
    //  "what is not here" is the question that makes a bundle hard to trust.
    inline int countChildrenIn (const juce::File& dir, const juce::String& sub,
                                const juce::String& pattern, int whatToLookFor)
    {
        const juce::File d = dir.getChildFile (sub);

        if (! d.isDirectory())
            return 0;

        int n = 0;

        for (const auto& e : juce::RangedDirectoryIterator (d, false, pattern, whatToLookFor))
        {
            juce::ignoreUnused (e);
            ++n;
        }

        return n;
    }

    inline juce::String humanBytes (juce::int64 n)
    {
        if (n < 1024) return juce::String (n) + " B";
        if (n < 1024 * 1024) return juce::String (n / 1024.0, 1) + " KB";
        return juce::String (n / (1024.0 * 1024.0), 1) + " MB";
    }

    // ---- the three generated documents -------------------------------------

    inline juce::String field (const juce::String& label, const juce::String& value)
    {
        return label.paddedRight (' ', 20) + value + juce::newLine;
    }

    //  Which ERRA_* switches this machine has set. Only the ones that are set:
    //  every one of them is off by default and a list of twenty-five "unset"
    //  lines is how a summary stops being read. The list is the set of switches
    //  any source file reads - a new switch missing from here is a gap in this
    //  document, never a wrong answer about an old one.
    inline juce::String environmentSection()
    {
        static const char* const names[] =
        {
            "ERRA_SHUTDOWN_TRACE", "ERRA_SYNTH_TRACE_DRAG", "ERRA_SYNTH_OFFICIAL_UI",
            "ERRA_SYNTH_TAB", "ERRA_SYNTH_REPORT", "ERRA_SYNTH_SETUP", "ERRA_SYNTH_NO_VIEWS",
            "ERRA_SYNTH_SKIN", "ERRA_SYNTH_SKIN_EDIT", "ERRA_SYNTH_SKIN_DESIGNER",
            "ERRA_SYNTH_DOCK", "ERRA_SYNTH_WT_EDIT", "ERRA_SYNTH_WT_PAGE",
            "ERRA_SYNTH_ZONE_EDIT", "ERRA_SYNTH_PORT", "ERRA_SYNTH_AGENT_DIR",
            "ERRA_SYNTH_AI_ENDPOINT", "ERRA_SYNTH_GEN_ENDPOINT", "ERRA_SYNTH_AI_NOTES",
            "ERRA_SYNTH_AI_SEND", "ERRA_SYNTH_AI_KEEPOPEN", "ERRA_SYNTH_AI_EXPAND_MS",
            "ERRA_SYNTH_VITAL_DIR", "ERRA_SYNTH_SERUM_DIR", "ERRA_SYNTH_SERUM2_DIR",
            "ERRA_SAPI_DUMP"
        };

        juce::String s;
        int shown = 0;

        for (const char* name : names)
        {
            const auto value = juce::SystemStats::getEnvironmentVariable (name, {});
            if (value.isEmpty())
                continue;

            ++shown;
            s << "  " << juce::String (name).paddedRight (' ', 26) << "= " << value << juce::newLine;
        }

        if (shown == 0)
            s << "  (none - every ERRA_* switch is off by default)" << juce::newLine;

        return s;
    }

    inline juce::String versionText (const ErraSynthAudioProcessor& proc)
    {
        const juce::PluginHostType host;

        juce::String s;
        s << "ErraSynth" << juce::newLine;
        s << field ("version:", version());
        s << field ("commit:", commit());
        s << field ("built:", buildStamp());
        s << field ("tree:", builtDirty() ? "uncommitted work present (site/ excluded)"
                                         : "clean");
        s << field ("plugin format:", formatName (proc));
        s << field ("host:", juce::String (host.getHostDescription()));
        s << field ("host version:", juce::File (juce::PluginHostType::getHostPath()).getVersion());
        s << field ("host path:", juce::PluginHostType::getHostPath());
        s << field ("exported:", juce::Time::getCurrentTime().toString (true, true, true, true));
        s << juce::newLine;
        s << "This is the file the plugin's own reports are pinned to: the commit above is" << juce::newLine;
        s << "compiled into the binary, so a bundle and its build can never be a guess about" << juce::newLine;
        s << "each other." << juce::newLine;
        return s;
    }

    inline juce::String summaryText (ErraSynthAudioProcessor& proc)
    {
        juce::String s;

        s << "ErraSynth diagnostics" << juce::newLine;
        s << "exported " << juce::Time::getCurrentTime().toString (true, true, true, true)
          << juce::newLine << juce::newLine;

        s << "-- build --" << juce::newLine;
        s << field ("version", version());
        s << field ("commit", commit());
        s << field ("built", buildStamp());
        s << field ("tree", builtDirty() ? "uncommitted work in Source/ (site/ excluded)"
                                         : "clean");
        s << field ("format", formatName (proc));

        const juce::PluginHostType host;
        s << field ("host", juce::String (host.getHostDescription())
                              + " " + juce::File (juce::PluginHostType::getHostPath()).getVersion());
        s << field ("host path", juce::PluginHostType::getHostPath());
        s << juce::newLine;

        s << "-- machine --" << juce::newLine;
        s << field ("os", juce::SystemStats::getOperatingSystemName());
        s << field ("64-bit", juce::SystemStats::isOperatingSystem64Bit() ? "yes" : "no");
        s << field ("cpu", juce::SystemStats::getCpuModel());
        s << field ("cpus", juce::String (juce::SystemStats::getNumCpus()));
        s << field ("ram", juce::String (juce::SystemStats::getMemorySizeInMegabytes()) + " MB");
        s << juce::newLine;

        s << "-- editor --" << juce::newLine;
        s << field ("ui scale", juce::String (UiSettings::get().uiScale(), 2));
        s << field ("theme", UiSettings::get().themeName());

        // Report the resolved family, including for legacy skin preferences.
        s << field ("typeface", uifont::currentLabel() + " (" + uifont::currentId() + ")");
        //  The size correction, because "the text is too big / too small" is a
        //  report this file is asked to settle, and the number that decides it
        //  is not visible anywhere else. 1.19 means every height was multiplied
        //  by 1.19 to bring this family's em up to the reference.
        s << field ("font scale", juce::String (uifont::currentScale(), 3)
                                  + "x (sizes are given against Arial's em)");
        s << field ("font credit", juce::String (uifont::current().notice));

        // getActiveEditor() walks a weak_ptr, which is not something to do from
        // the control port's socket thread - and that is exactly where this runs
        // when the bundle was asked for over the port rather than by clicking the
        // button. Off the message thread the honest answer is that we did not
        // look, not that no editor is open.
        if (! juce::MessageManager::existsAndIsCurrentThread())
            s << field ("window", "(not read - asked off the message thread)");
        else if (auto* ed = proc.getActiveEditor())
        {
            s << field ("window", juce::String (ed->getWidth()) + " x " + juce::String (ed->getHeight()));

            //  The scale the host asked for, next to the one the display
            //  reports. "Never asked" is the answer that matters: a host that
            //  does not report a scale is a host that will stretch whatever
            //  window it was given, and the interface then looks soft at
            //  exactly the right size - which reads like our rendering being
            //  broken and is not.
            const auto& w = windowScaling();
            const float asked = w.hostScale.load();
            s << field ("host scale", asked < 0.0f
                                        ? juce::String ("(never asked - the host scales the window itself)")
                                        : juce::String (asked, 3));
            s << field ("display scale", juce::String (displayScale(), 3));
        }
        else
            s << field ("window", "(no editor open)");
        s << field ("record limit", juce::String (UiSettings::get().recLimitSeconds()) + " s");
        s << juce::newLine;

        // The parameter count is the cheapest way to tell two builds apart from
        // outside - a missing new parameter is one the host does not have - so it
        // is worth having next to the commit.
        s << "-- engine --" << juce::newLine;
        s << field ("host parameters", juce::String (proc.getParameters().size()));
        s << field ("engine parameters", juce::String (vital::Parameters::getNumParameters()));
        s << field ("controls", juce::String ((int) proc.engine().getControls().size()));
        s << juce::newLine;

        auto& ui = UiSettings::get();
        s << "-- ai --" << juce::newLine;
        s << field ("chat endpoint", ui.aiEndpoint().isEmpty() ? "not configured" : ui.aiEndpoint());
        s << field ("chat model", ui.aiModel());
        s << field ("gen endpoint", ui.genEndpoint().isEmpty() ? "not configured" : ui.genEndpoint());
        s << field ("gen model", ui.genModel());
        s << juce::newLine;

        // Counts, not the configured strings: a bundle does not need to carry a
        // user's folder names around, and the count is what answers "is the
        // library resolving".
        s << "-- libraries --" << juce::newLine;
        {
            const auto roots = ErraSynthAudioProcessor::presetRoots();
            const auto entries = ErraSynthAudioProcessor::scanPresetLibrary();

            for (const auto& r : roots)
            {
                int n = 0;
                for (const auto& e : entries)
                    if (e.library == r.name)
                        ++n;

                s << field (r.name + " presets", juce::String (n) + (n == 1 ? " preset" : " presets"));
            }

            // A letter per library whose folder was typed by hand; "-" means it
            // is on its default. Whether a path was typed is the difference
            // between "the library is empty" and "the library is empty because
            // of a typo", and it is the one thing about the paths worth
            // reporting without carrying the paths themselves.
            s << field ("custom lib paths",
                        juce::String (ui.vitalDir().isEmpty() ? "-" : "v")
                            + juce::String (ui.serumDir().isEmpty() ? "-" : "s")
                            + juce::String (ui.serum2Dir().isEmpty() ? "-" : "2")
                            + "   (vital / serum / serum2; - = default)");
        }
        s << juce::newLine;

        s << "-- environment (ERRA_* switches; off unless listed) --" << juce::newLine;
        s << environmentSection();
        s << juce::newLine;

        // What the log folder holds, and which of it this particular bundle
        // carries, is bundleSection()'s job now - it reads the Plan, so its
        // numbers describe the archive the reader is holding rather than the
        // one that would have been made had nobody unticked a box.
        return s;
    }

    // ---- what goes in, as a choice rather than a constant -------------------
    //  These were constants when the only way to make a bundle was to click the
    //  button and take what you were given. Now that the same export can be
    //  asked for over the control port - by an AI agent that cannot click, and
    //  by a tester who would rather see the list before agreeing to it - "what
    //  is in there" has to be something the caller decides. The UI's checkbox
    //  panel and the port's `options` object both arrive here, which is what
    //  keeps those two from drifting into two different bundles.

    struct Options
    {
        //  How many of each trace family. 0 means the folder is described but
        //  nothing from it is copied: a bundle that is only the report.
        int logsPerFamily = 10;

        bool includeImportTrace = true;
        bool includeSettings = true;

        //  The settings file goes in with anything that looks like a credential
        //  replaced. Turning this off is the user saying the keys in there are
        //  theirs to send - so the bundle says so in as many words when it is
        //  off, rather than quietly shipping the tokens bare.
        bool redactSecrets = true;

        //  One small json per running instance (port, preset, control count).
        //  Off by default: it describes how the machine is set up rather than
        //  what went wrong.
        bool includeInstanceCards = false;

        //  How much of the append-only import breadcrumb, in KB. That file is
        //  read by a person and "which file did it choke on" is always at the
        //  end, so a tail is what is wanted rather than the whole history.
        int importTraceTailKb = 512;
    };

    //  What the preview promised and what the writer does are the same list:
    //  the zip is built from the Plan, not from a second walk of the folder.
    //  Two walks can disagree - a trace file can appear between them - and the
    //  preview would then be a lie about a bundle the user never saw.
    struct Entry
    {
        enum class Kind { Text, File, Tail };

        Kind kind = Kind::Text;
        juce::String storedName;     // the path inside the zip
        juce::String note;           // one line for the preview, in the user's terms
        juce::File file;             // File / Tail
        juce::int64 bytes = 0;
        juce::String text;           // Text
    };

    struct FamilyStat
    {
        juce::String prefix;
        int inFolder = 0;            // there now
        int afterRotate = 0;         // what rotateLogs() would leave behind
        int inBundle = 0;
        juce::int64 folderBytes = 0;
    };

    struct Plan
    {
        std::vector<Entry> entries;
        std::vector<FamilyStat> families;
        juce::int64 totalBytes = 0;

        juce::File logDir;
        bool importTraceFound = false;
        juce::int64 importTraceBytes = 0;
        bool settingsFound = false;
        juce::int64 settingsBytes = 0;

        //  The folders this bundle deliberately does not reach into, as counts,
        //  so the preview can say what it is leaving where it is rather than
        //  silently omitting it.
        int hangCaptures = 0;
        int instanceCardsInFolder = 0;
        int archivedTraces = 0;

        //  From rotateLogs(..., dryRun = true): "and exporting will tidy away N
        //  old files". Counted by the same code that will do the deleting.
        int rotateWouldRemove = 0;
    };

    //  Where JUCE keeps the editor preferences. Note that this is NOT the same
    //  folder as logDirectory() on every platform - on Windows both happen to be
    //  %APPDATA%\ErraSynth, on macOS the logs live under ~/Library/Logs and this
    //  under Library/ErraSynth - so the two are asked for separately and only
    //  the README treats them as one pile.
    inline juce::File settingsFile()
    {
       #if JUCE_MAC
        return UiSettings::file();
       #else
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                   .getChildFile ("ErraSynth").getChildFile ("settings.json");
       #endif
    }

    //  The name the settings file is stored under, which is also the promise the
    //  README makes about it: a file called -RAW contains the credentials, and is
    //  the only one in this format that does. Defined once so the document, the
    //  preview and the zip cannot disagree about which of the two was written.
    inline juce::String settingsStoredName (bool redact)
    {
        return redact ? juce::String ("settings-redacted.json")
                      : juce::String ("settings-RAW.json");
    }

    // Only explicit RAW exports include the original text. Both report paths
    // use this function, including when the log directory is absent.
    inline void redactSettingsTree (nlohmann::json& node)
    {
        if (node.is_string())
        {
            // Endpoints and labels can both contain URLs. A query, fragment or
            // userinfo can carry credentials even when the field name is benign.
            const auto& text = node.get_ref<const std::string&>();
            const auto first = text.find ("//");
            if (first == std::string::npos) return;
            bool hide = text.find_first_of ("?#", first + 2) != std::string::npos;
            for (auto pos = first; ! hide && pos != std::string::npos; pos = text.find ("//", pos + 1))
            {
                const auto end = text.find_first_of ("@/\\ \t\r\n", pos + 2);
                hide = end != std::string::npos && text[end] == '@';
            }
            if (hide) node = "<redacted>";
        }
        else if (node.is_array())
        {
            for (auto& child : node) redactSettingsTree (child);
        }
        else if (node.is_object())
        {
            for (auto i = node.begin(); i != node.end(); ++i)
            {
                std::string key;
                for (const char c : i.key())
                    if (c >= 'A' && c <= 'Z') key += (char) (c + 'a' - 'A');
                    else if (c >= 'a' && c <= 'z') key += c;

                bool sensitive = false;
                for (const char* part : { "key", "token", "secret", "password", "auth",
                                          "credential", "passphrase", "passwd", "bearer", "cookie" })
                    if (key.find (part) != std::string::npos) { sensitive = true; break; }

                if (sensitive) i.value() = "<redacted>";
                else redactSettingsTree (i.value());
            }
        }
    }

    inline juce::String settingsJson (bool redact)
    {
        const auto f = settingsFile();
        if (! redact)
            return f.existsAsFile() ? f.loadFileAsString() : juce::String ("(no settings.json)");

        constexpr auto omitted = R"({"omitted":"settings unavailable or outside safe JSON limits"})";
        try
        {
            // Bound the input before allocating. Reject embedded NULs because
            // some parsers treat them as EOF even when more input follows.
            juce::FileInputStream in (f);
            if (! in.openedOk()) return omitted;
            const auto n = in.getTotalLength();
            if (n <= 0 || n > 1024 * 1024) return omitted;
            std::string raw ((size_t) n, '\0');
            if (in.read (raw.data(), (int) n) != n || in.getStatus().failed()
                || ! in.isExhausted() || raw.find ('\0') != std::string::npos)
                return omitted;

            // Stop at the parser boundary, before descending further. A false
            // callback result alone only discards a value after it is parsed.
            using Json = nlohmann::json;
            struct TooDeep {};
            auto parsed = Json::parse (raw, [] (int depth, Json::parse_event_t event, Json&)
            {
                if (depth >= 32 && (event == Json::parse_event_t::object_start
                                    || event == Json::parse_event_t::array_start))
                    throw TooDeep {};
                return true;
            });
            if (! parsed.is_object()) return omitted;
            redactSettingsTree (parsed);
            return juce::String::fromUTF8 (parsed.dump (2).c_str());
        }
        catch (...) { return omitted; }
    }

    inline juce::String readmeText (const Options& opt)
    {
        const juce::File dir = logDirectory();
        const juce::String where = dir == juce::File() ? juce::String ("(unknown)") : dir.getFullPathName();

        const juce::String settingsName = settingsStoredName (opt.redactSecrets);

        juce::String s;

        // The two "what is in here" lines that depend on a checkbox, built once
        // so the body below reads as the document rather than as a pile of
        // conditionals. The RAW one is worded as a warning on purpose: it is the
        // only path through this file that puts a credential in a zip.
        const juce::String settingsBlock = ! opt.includeSettings
            ? juce::String ("  （settings.json 未包含 —— 本次导出把它排除在外）") + juce::newLine
            : (opt.redactSecrets
                   ? "  " + settingsName.paddedRight (' ', 25) + "UI 偏好；key / token / secret 一类字段已替换成" + juce::newLine
                         + "                           <redacted>" + juce::newLine
                   : "  " + settingsName.paddedRight (' ', 25) + "★ UI 偏好的原始文件，没有脱敏：里面的 API key /" + juce::newLine
                         + "                           token 是明文。发出前请确认这是你要的。" + juce::newLine);

        const juce::String logsBlock = opt.logsPerFamily > 0
            ? juce::String ("  logs/                    每类最新 " + juce::String (opt.logsPerFamily) + " 份，见下") + juce::newLine
            : juce::String ("  logs/                    未包含（本次导出排除了日志）") + juce::newLine;

        const juce::String cardsBlock = opt.includeInstanceCards
            ? juce::String ("  instances/               每个运行中实例一张卡片（端口、预设名、控制数）") + juce::newLine
            : juce::String ("");

        const juce::String settingsExclusion = ! opt.includeSettings
            ? juce::String ("  · settings.json 本次没有包含 —— 导出前的勾选面板可以把它加上。") + juce::newLine
            : (opt.redactSecrets
                   ? juce::String ("  · settings.json 里的密钥类字段已脱敏（文件名 settings-redacted.json）。") + juce::newLine
                         + "    需要原始文件时，在导出前把 REDACT SECRETS 关掉，它会另存为" + juce::newLine
                         + "    settings-RAW.json。" + juce::newLine
                   : juce::String ("  ★ settings-RAW.json 是未脱敏的原始文件，API key / token 是明文；") + juce::newLine
                         + "    这是导出时明确选择的结果，转发前请自行确认。" + juce::newLine);

        s << "ErraSynth 诊断包 / diagnostics bundle" << juce::newLine
          << "=====================================" << juce::newLine << juce::newLine
          << "从 ErraSynth 的 SETTINGS 页导出。把它整个发出去即可 —— 里面有版本、构建" << juce::newLine
          << "commit、宿主和最近的日志，省掉来回问 \"你是什么版本\" 的那几轮。" << juce::newLine << juce::newLine

          << "包含什么" << juce::newLine
          << "--------" << juce::newLine
          << "  VERSION.txt              版本 / commit / 构建时间 / 插件格式 / 宿主" << juce::newLine
          << "  SUMMARY.txt              机器与运行状态摘要（库路径只给计数不给路径）" << juce::newLine
          << settingsBlock
          << logsBlock
          << cardsBlock
          << juce::newLine

          << "日志都是什么" << juce::newLine
          << "------------" << juce::newLine
          << "  shutdown_trace_<pid>.log" << juce::newLine
          << "      插件销毁路径，一步一行，带 t= / dt= / tid。常开。" << juce::newLine
          << "      ★ 最后写下的那一行的**下一步**就是卡住的那一步；dt 那一列说明哪一步" << juce::newLine
          << "        花了时间。这一条比任何栈猜测都硬 —— 它点名的是我们的代码，而不是" << juce::newLine
          << "        一个符号可能已经变了的地址。文件名里的 pid 就是那次实例的进程号。" << juce::newLine
          << "      设 ERRA_SHUTDOWN_TRACE=0 可关闭。" << juce::newLine
#if JUCE_MAC
          << "      若宿主无响应，请在活动监视器中对宿主进程取样。" << juce::newLine
#else
          << "  shutdown_stall_<pid>.log" << juce::newLine
          << "      看门狗写的：某一步超过 3 秒没返回时才生成。它给每个线程测两次 CPU" << juce::newLine
          << "      （间隔 1 秒），用差值区分「空转烧核」（SPINNING）和「等锁」（BLOCKED）。" << juce::newLine
          << "      Windows 只说 HangType=Cross-thread，缺的就是这一半。" << juce::newLine
#endif
          << "  drag_trace_<pid>.log" << juce::newLine
          << "      调制拖拽的轨迹，含每个 chip 的屏幕矩形。要设 ERRA_SYNTH_TRACE_DRAG=1" << juce::newLine
          << "      才会有；没有这个环境变量时文件夹里是空的，不是坏了。" << juce::newLine
          << "  import_trace.log" << juce::newLine
          << "      预设 / 波表导入的面包屑，追加写、不按进程分。导入失败，或者出现" << juce::newLine
          << "      「振荡器还留着上一个预设的表」，看这个。" << juce::newLine << juce::newLine

          << "其他常见位置（不在这个包里）" << juce::newLine
          << "----------------------------" << juce::newLine
          << "  " << where << juce::newLine
#if JUCE_MAC
          << "      这里是退出日志目录。设置和实例信息在用户 Library 下的 ErraSynth 目录。" << juce::newLine
          << "      请勿分享 instances 里的连接信息。" << juce::newLine << juce::newLine
#else
          << "      上面这些日志和 settings.json 的所在，也就是本包 logs/ 的来源。" << juce::newLine
          << "  " << where << "\\instances\\" << juce::newLine
          << "      每个实例的本机登记文件，含连接凭据。请勿上传或发给他人。" << juce::newLine
          << "  " << where << "\\hang_captures\\" << juce::newLine
          << "      tools/watch_hang.py 抓的挂起现场：WaitChain、每线程 CPU 两次采样、" << juce::newLine
          << "      minidump。体积大，所以没有自动收进包。" << juce::newLine
          << "  " << where << "\\ErraSynth.settings" << juce::newLine
          << "      引擎自己的设置（vital 侧写入），几百 KB，没有自动收进包。" << juce::newLine
          << "  " << where << "\\ErraSynth.settings.bak_rack_*" << juce::newLine
          << "      机架状态的历史备份，同上。" << juce::newLine
          << "  %LOCALAPPDATA%\\CrashDumps\\" << juce::newLine
          << "      Windows 自己的崩溃转储。" << juce::newLine
          << "  %USERPROFILE%\\Documents\\ErraSynth\\Presets\\" << juce::newLine
          << "      出厂预设第一次运行时被写到这里。" << juce::newLine << juce::newLine

#endif
          << "没有包含什么，为什么" << juce::newLine
          << "--------------------" << juce::newLine
          << settingsExclusion
#if JUCE_MAC
          << "  · 默认不收集实例登记文件，请在分享前核对文件路径和设置。" << juce::newLine
#else
          << "  · ErraSynth.settings、hang_captures/、CrashDumps/ 体积大或含环境信息，" << juce::newLine
          << "    没有自动收进来。开发者明确要的时候再单独给。" << juce::newLine
          << "  · 日志只收了每类最新的一小批。SUMMARY.txt 里写了文件夹里实际还有多少，" << juce::newLine
          << "    两者对不上是正常的。" << juce::newLine
          << "  · 默认不收集 instances/ 登记文件。连接问题请只反馈测试结果和错误码。" << juce::newLine << juce::newLine

#endif
          << "怎么读 shutdown_trace 的 dt" << juce::newLine
          << "---------------------------" << juce::newLine
          << "  t=+  141ms  dt=+  110ms  tid 24812     ~control server exit" << juce::newLine
          << "  t=+  172ms  dt=+   31ms  tid 24812   ~processor engine destroyed" << juce::newLine
          << "                                          ^ 下一行本该在这里，没有，就是它卡住了" << juce::newLine
          << juce::newLine

          << "这一包是怎么导出来的" << juce::newLine
          << "--------------------" << juce::newLine
          << "  SETTINGS 页点 SAVE BUNDLE 会先列出将要打包的每一项和体积，在勾选页确认后才写盘。" << juce::newLine
          << "  外部程序可以经控制端口要同一份清单（同一个收集器，不是第二份实现）：" << juce::newLine
          << "      {\"cmd\":\"diagnostics\",\"action\":\"plan\"}                  先看清单" << juce::newLine
          << "      {\"cmd\":\"diagnostics\",\"action\":\"collect\",\"saveTo\":\"...\"}   落盘" << juce::newLine
          << juce::newLine
          << "  本次导出所用的选项：" << juce::newLine
          << "    logs per family   " << (opt.logsPerFamily > 0 ? juce::String (opt.logsPerFamily)
                                                               : juce::String ("(none)")) << juce::newLine
          << "    settings          " << (opt.includeSettings
                                           ? juce::String (opt.redactSecrets ? "yes (redacted)"
                                                                             : "yes (RAW, unredacted)")
                                           : juce::String ("no")) << juce::newLine
          << "    import trace      " << (opt.includeImportTrace
                                           ? "yes (" + juce::String (opt.importTraceTailKb) + " KB tail)"
                                           : juce::String ("no")) << juce::newLine
          << "    instance cards    " << (opt.includeInstanceCards ? "yes" : "no") << juce::newLine;

        return s;
    }

    //  Goes at the end of SUMMARY.txt: what this bundle carries, and what the
    //  folder still holds that it does not. Written from the Plan rather than
    //  from a fresh look at the folder, so the numbers describe the archive the
    //  reader is holding - not the one that would have been made if nobody had
    //  unticked a box.
    //
    //  "What is NOT in here" gets as much room as "what is", because that is the
    //  half a bundle is normally distrusted for: a folder with 495 traces in it
    //  and ten in the zip looks like a silent edit unless the ten are labelled.
    inline juce::String bundleSection (const Plan& p, const Options& opt)
    {
        juce::String s;

        s << "-- this bundle --" << juce::newLine;
        s << field ("entries", juce::String ((int) p.entries.size()));
        s << field ("size", humanBytes (p.totalBytes) + " uncompressed");
        s << field ("logs per family", opt.logsPerFamily > 0 ? juce::String (opt.logsPerFamily)
                                                             : juce::String ("(none)"));
        s << field ("settings", ! opt.includeSettings
                                    ? juce::String ("not included")
                                    : juce::String (opt.redactSecrets ? "included, redacted"
                                                                      : "included, NOT REDACTED"));
        s << field ("import trace", (opt.includeImportTrace && p.importTraceFound)
                                        ? "last " + juce::String (opt.importTraceTailKb) + " KB"
                                        : juce::String ("not included"));
        s << field ("instance cards", opt.includeInstanceCards ? "included" : "not included");
        s << juce::newLine;

        s << "-- the log folder --" << juce::newLine;
        s << field ("directory", p.logDir == juce::File() ? juce::String ("(unknown)")
                                                         : p.logDir.getFullPathName());

        if (p.families.empty())
        {
            s << field ("", "(folder does not exist)");
        }
        else
        {
            for (const auto& f : p.families)
                s << field ("  " + f.prefix + "*",
                            juce::String (f.inFolder) + " file(s), " + humanBytes (f.folderBytes)
                                + "   -> " + juce::String (f.inBundle) + " in this bundle");

            s << field ("  import_trace.log",
                        p.importTraceFound ? humanBytes (p.importTraceBytes) : juce::String ("absent"));
            s << field ("  hang_captures/",
                        juce::String (p.hangCaptures) + " capture(s), not included");
            s << field ("  instances/",
                        juce::String (p.instanceCardsInFolder) + " card(s)"
                            + (opt.includeInstanceCards ? ", included" : ", not included"));
            s << field ("  _trace_bak/",
                        juce::String (p.archivedTraces) + " archived trace(s)");
        }

        if (p.rotateWouldRemove > 0)
        {
            s << juce::newLine;
            s << "Writing a bundle also tidies the folder: " << p.rotateWouldRemove
              << " file(s) are past the keep limit" << juce::newLine;
            s << "(the newest 30 of each family, and anything written in the last 14 days)."
              << juce::newLine;
        }

        s << juce::newLine;
        s << "See README-diagnostics.txt for what each of these is, and for the locations"
          << juce::newLine;
        s << "this bundle deliberately leaves out." << juce::newLine;
        return s;
    }

    inline Entry textEntry (const juce::String& storedName, const juce::String& note,
                            const juce::String& text)
    {
        Entry e;
        e.kind = Entry::Kind::Text;
        e.storedName = storedName;
        e.note = note;
        e.text = text;
        e.bytes = text.getNumBytesAsUTF8();
        return e;
    }

    // ---- the plan ----------------------------------------------------------

    //  Works out what a bundle would contain, without touching the disk. The
    //  order of the entries is the order they appear in the archive and in the
    //  preview, so the list a person agrees to is the list they get.
    //
    //  Call it from anywhere: the message thread behind the button, the socket
    //  thread behind the port's `diagnostics action=plan`, an AI agent that
    //  cannot click. Everything it reads is either the processor or the log
    //  folder, and it writes to neither.
    inline Plan buildPlan (ErraSynthAudioProcessor& proc, const Options& opt)
    {
        Plan p;
        p.logDir = logDirectory();

       #if JUCE_MAC
        // Preferences and the import trace may exist before the first shutdown.
        if (p.logDir == juce::File())
       #else
        if (! p.logDir.isDirectory())
       #endif
        {
            // Still a plan - the report is worth having on a machine whose log
            // folder does not exist yet, which is exactly the machine where
            // "nothing was written" is the finding.
            p.entries.push_back (textEntry ("VERSION.txt", "build identity", versionText (proc)));
            p.entries.push_back (textEntry ("SUMMARY.txt", "the machine, and what this bundle carries",
                                            summaryText (proc) + bundleSection (p, opt)));
            p.entries.push_back (textEntry ("README-diagnostics.txt", "what these files are - read this first",
                                            readmeText (opt)));

            if (opt.includeSettings)
            {
                const auto e = textEntry (settingsStoredName (opt.redactSecrets),
                                          "UI preferences", settingsJson (opt.redactSecrets));
                p.totalBytes += e.bytes;
                p.entries.push_back (e);
            }

            for (const auto& e : p.entries)
                p.totalBytes += e.bytes;

            return p;
        }

        //  The rotation is only *asked* here, never performed: a preview that
        //  deletes files is not a preview. The number it returns is the one
        //  writeBundle() will act on, because it comes from the same rule.
        p.rotateWouldRemove = erratrace::rotateLogs (30, 14, true);

        for (const auto& prefix : logFamilies())
        {
            const auto files = familyFiles (p.logDir, prefix);

            FamilyStat st;
            st.prefix = prefix;
            st.inFolder = (int) files.size();

            for (const auto& f : files)
            {
                st.folderBytes += f.size;

                // Newest first, so "the first N" is "the most recent N".
                if (st.inBundle >= opt.logsPerFamily)
                    continue;

                Entry e;
                e.kind = Entry::Kind::File;
                e.storedName = "logs/" + f.name;
                e.note = f.name + "   " + humanBytes (f.size) + "   "
                           + f.time.toString (true, true, false, false);
                e.file = f.file;
                e.bytes = f.size;
                p.entries.push_back (e);
                p.totalBytes += e.bytes;
                ++st.inBundle;
            }

            p.families.push_back (st);
        }

#if JUCE_MAC
        const auto appData = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                                 .getChildFile ("ErraSynth");
        const juce::File crumb = appData.getChildFile ("import_trace.log");
#else
        const juce::File crumb = p.logDir.getChildFile ("import_trace.log");
#endif
        p.importTraceFound = crumb.existsAsFile();
        p.importTraceBytes = p.importTraceFound ? crumb.getSize() : 0;

        if (opt.includeImportTrace && p.importTraceFound)
        {
            const juce::int64 tail = (juce::int64) juce::jmax (1, opt.importTraceTailKb) * 1024;

            Entry e;
            e.kind = Entry::Kind::File;
            e.storedName = "logs/import_trace.log";
            e.file = crumb;

            if (p.importTraceBytes <= tail)
            {
                e.note = "import breadcrumb, complete (" + humanBytes (p.importTraceBytes) + ")";
                e.bytes = p.importTraceBytes;
            }
            else
            {
                e.kind = Entry::Kind::Tail;
                e.note = "import breadcrumb, last " + humanBytes (tail) + " of "
                           + humanBytes (p.importTraceBytes);
                e.bytes = tail;
            }

            p.entries.push_back (e);
            p.totalBytes += e.bytes;
        }

#if ! JUCE_MAC
        if (opt.includeInstanceCards)
        {
            const juce::File cards = p.logDir.getChildFile ("instances");

            for (const auto& it : juce::RangedDirectoryIterator (cards, false, "*.json",
                                                                 juce::File::findFiles))
            {
                Entry c;
                c.kind = Entry::Kind::File;
                c.storedName = "instances/" + it.getFile().getFileName();
                c.note = it.getFile().getFileName() + "   " + humanBytes (it.getFile().getSize());
                c.file = it.getFile();
                c.bytes = it.getFile().getSize();
                p.entries.push_back (c);
                p.totalBytes += c.bytes;
            }
        }

#endif
        p.hangCaptures = countChildrenIn (p.logDir, "hang_captures", "*", juce::File::findDirectories);
#if JUCE_MAC
        p.instanceCardsInFolder = countChildrenIn (appData, "instances", "*.json", juce::File::findFiles);
#else
        p.instanceCardsInFolder = countChildrenIn (p.logDir, "instances", "*.json", juce::File::findFiles);
#endif
        p.archivedTraces = countChildrenIn (p.logDir, "_trace_bak", "*.log", juce::File::findFiles);

        if (opt.includeSettings)
        {
            const juce::File settings = settingsFile();
            p.settingsFound = settings.existsAsFile();
            p.settingsBytes = p.settingsFound ? settings.getSize() : 0;

            const auto e = textEntry (settingsStoredName (opt.redactSecrets),
                                      p.settingsFound
                                          ? "UI preferences, " + humanBytes (p.settingsBytes)
                                                + (opt.redactSecrets ? " (credentials replaced)"
                                                                     : " - NOT REDACTED")
                                          : juce::String ("UI preferences (not found on this machine)"),
                                      settingsJson (opt.redactSecrets));
            p.totalBytes += e.bytes;
            p.entries.push_back (e);
        }

        //  The three documents go in last and land first: last because
        //  SUMMARY.txt describes the walk above, first because it is what
        //  whoever opens the zip should read.
        std::vector<Entry> docs;
        docs.push_back (textEntry ("VERSION.txt", "build identity", versionText (proc)));
        docs.push_back (textEntry ("SUMMARY.txt", "the machine, and what this bundle carries",
                                   summaryText (proc) + bundleSection (p, opt)));
        docs.push_back (textEntry ("README-diagnostics.txt", "what these files are - read this first",
                                   readmeText (opt)));

        for (const auto& d : docs)
            p.totalBytes += d.bytes;

        p.entries.insert (p.entries.begin(), docs.begin(), docs.end());
        return p;
    }

    // ---- the zip -----------------------------------------------------------

    //  Writes the bundle a plan describes. Returns false with `error` set to
    //  something a user can act on; the caller shows it and nothing else has to
    //  know why. `written` - when a caller wants it - comes back as the plan the
    //  archive was actually built from, so the control port can report entries
    //  and size without opening the zip it just wrote.
    inline bool writeBundle (ErraSynthAudioProcessor& proc, const juce::File& target,
                             const Options& opt, juce::String& error,
                             Plan* written = nullptr)
    {
        // Tidy before planning, not after: the numbers the plan carries are meant
        // to describe what the user will find if they go and look, and a folder
        // still holding a year of one-per-instantiation traces is not that.
        if (logDirectory().isDirectory())
            erratrace::rotateLogs();

        const Plan plan = buildPlan (proc, opt);

        if (written != nullptr)
            *written = plan;

        juce::ZipFile::Builder zip;

        for (const auto& e : plan.entries)
        {
            switch (e.kind)
            {
                case Entry::Kind::Text:
                {
                    juce::MemoryOutputStream buffer;
                    // UTF-8 with a byte-order mark, CRLF line endings: these files
                    // get opened in Notepad, and on Windows that is the pair that
                    // keeps Chinese text from turning into boxes.
                    buffer.writeText (e.text, false, true, "\r\n");

                    // The builder reads its entries at writeToStream() time, so
                    // the input stream has to own its bytes - `buffer` dies with
                    // this iteration, and keepInternalCopyOfData is what makes
                    // that safe.
                    zip.addEntry (new juce::MemoryInputStream (buffer.getData(),
                                                               buffer.getDataSize(), true),
                                  9, e.storedName, juce::Time::getCurrentTime());
                    break;
                }

                case Entry::Kind::File:
                    zip.addFile (e.file, 9, e.storedName);
                    break;

                case Entry::Kind::Tail:
                {
                    juce::FileInputStream in (e.file);

                    // A log another host still has open is skipped rather than
                    // allowed to fail the whole export: "one file could not be
                    // read" is not a reason to hand over nothing.
                    if (! in.openedOk())
                        break;

                    in.setPosition (juce::jmax ((juce::int64) 0, e.file.getSize() - e.bytes));

                    // Do not start mid-line: this file is read by a person.
                    while (! in.isExhausted() && in.readByte() != '\n') {}

                    juce::MemoryOutputStream buffer;
                    buffer.writeText ("(head elided: " + humanBytes (e.file.getSize())
                                          + " total, last " + humanBytes (e.bytes)
                                          + " below)\r\n", false, true, "\r\n");
                    buffer.writeFromInputStream (in, -1);

                    zip.addEntry (new juce::MemoryInputStream (buffer.getData(),
                                                               buffer.getDataSize(), true),
                                  9, e.storedName, e.file.getLastModificationTime());
                    break;
                }
            }
        }

        juce::FileOutputStream out (target);

        if (! out.openedOk())
        {
            error = "could not open " + target.getFullPathName() + " for writing";
            return false;
        }

        if (! zip.writeToStream (out, nullptr))
        {
            error = "writing the archive failed";
            out.flush();
            target.deleteFile();    // a half-written zip is worse than none
            return false;
        }

        out.flush();

        if (out.getStatus().failed())
        {
            error = out.getStatus().getErrorMessage();
            return false;
        }

        return true;
    }
}
}
