#pragma once

// ============================================================================
//  Diagnostics - the SETUP page's "please send me your logs" button.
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
#include <algorithm>
#include <string>
#include <vector>

#include "PluginProcessor.h"
#include "UiSettings.h"

#include "../ErraTrace.h"
#include "erra_build_stamp.h"
#include "synth_parameters.h"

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
        if (auto* ed = proc.getActiveEditor())
            s << field ("window", juce::String (ed->getWidth()) + " x " + juce::String (ed->getHeight()));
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

        s << "-- logs --" << juce::newLine;
        const juce::File dir = logDirectory();
        s << field ("directory", dir.getFullPathName());

        if (! dir.isDirectory())
        {
            s << field ("", "(folder does not exist)");
        }
        else
        {
            for (const auto& prefix : logFamilies())
            {
                const auto f = countFamily (dir, prefix);
                s << field ("  " + prefix + "*",
                            juce::String (f.count) + " file(s), " + humanBytes (f.bytes)
                                + (f.count > 0 ? "  " + f.oldest.toString (true, false)
                                                  + " .. " + f.newest.toString (true, false)
                                                : ""));
            }

            const juce::File breadcrumb = dir.getChildFile ("import_trace.log");
            s << field ("  import_trace.log",
                        breadcrumb.existsAsFile()
                            ? humanBytes (breadcrumb.getSize()) + "  last "
                                  + breadcrumb.getLastModificationTime().toString (true, true, false, true)
                            : "absent");

            auto countChildren = [&dir] (const juce::String& sub, const juce::String& pattern,
                                         int whatToLookFor)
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
            };

            s << field ("  hang_captures/",
                        juce::String (countChildren ("hang_captures", "*", juce::File::findDirectories))
                            + " capture(s), not included");
            s << field ("  instances/",
                        juce::String (countChildren ("instances", "*.json", juce::File::findFiles))
                            + " live card(s)");
            s << field ("  _trace_bak/",
                        juce::String (countChildren ("_trace_bak", "*.log", juce::File::findFiles))
                            + " archived trace(s)");
        }

        s << juce::newLine;
        s << "See README-diagnostics.txt for what each of these is, and for the locations" << juce::newLine;
        s << "this bundle deliberately leaves out." << juce::newLine;
        return s;
    }

    //  What goes in the bundle; the numbers are in the header comment above.
    inline constexpr int kLogsPerFamilyInBundle = 10;
    inline constexpr juce::int64 kImportTraceTailBytes = 512 * 1024;

    //  settings.json with anything that looks like a credential blanked out.
    //  Included at all because a bug report is very often about a *path* or an
    //  endpoint, and the alternative - "attach your settings" - is the kind of
    //  instruction nobody follows.
    inline juce::String redactedSettings()
    {
        const juce::File f = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                                 .getChildFile ("ErraSynth").getChildFile ("settings.json");

        if (! f.existsAsFile())
            return "(no settings.json)";

        auto parsed = juce::JSON::parse (f.loadFileAsString());
        auto* obj = parsed.getDynamicObject();

        if (obj == nullptr)
            return "(settings.json did not parse)\n\n" + f.loadFileAsString();

        // Collected first, then applied: setting a property while iterating the
        // set that holds it is a modification during traversal.
        juce::StringArray secretNames;

        for (const auto& p : obj->getProperties())
        {
            const auto key = p.name.toString().toLowerCase();

            if (key.contains ("key") || key.contains ("token") || key.contains ("secret")
                || key.contains ("password") || key.contains ("auth"))
                secretNames.add (p.name.toString());
        }

        for (const auto& name : secretNames)
            obj->setProperty (name, "<redacted>");

        return juce::JSON::toString (parsed, false);
    }

    inline juce::String readmeText()
    {
        const juce::File dir = logDirectory();
        const juce::String where = dir == juce::File() ? juce::String ("(unknown)") : dir.getFullPathName();

        juce::String s;

        s << "ErraSynth 诊断包 / diagnostics bundle" << juce::newLine
          << "=====================================" << juce::newLine << juce::newLine
          << "从 ErraSynth 的 SETUP 页导出。把它整个发出去即可 —— 里面有版本、构建" << juce::newLine
          << "commit、宿主和最近的日志，省掉来回问 \"你是什么版本\" 的那几轮。" << juce::newLine << juce::newLine

          << "包含什么" << juce::newLine
          << "--------" << juce::newLine
          << "  VERSION.txt              版本 / commit / 构建时间 / 插件格式 / 宿主" << juce::newLine
          << "  SUMMARY.txt              机器与运行状态摘要（库路径只给计数不给路径）" << juce::newLine
          << "  settings-redacted.json   UI 偏好；key / token / secret 一类字段已替换成" << juce::newLine
          << "                           <redacted>" << juce::newLine
          << "  logs/                    最近若干份日志，见下" << juce::newLine << juce::newLine

          << "日志都是什么" << juce::newLine
          << "------------" << juce::newLine
          << "  shutdown_trace_<pid>.log" << juce::newLine
          << "      插件销毁路径，一步一行，带 t= / dt= / tid。常开。" << juce::newLine
          << "      ★ 最后写下的那一行的**下一步**就是卡住的那一步；dt 那一列说明哪一步" << juce::newLine
          << "        花了时间。这一条比任何栈猜测都硬 —— 它点名的是我们的代码，而不是" << juce::newLine
          << "        一个符号可能已经变了的地址。文件名里的 pid 就是那次实例的进程号。" << juce::newLine
          << "      设 ERRA_SHUTDOWN_TRACE=0 可关闭。" << juce::newLine
          << "  shutdown_stall_<pid>.log" << juce::newLine
          << "      看门狗写的：某一步超过 3 秒没返回时才生成。它给每个线程测两次 CPU" << juce::newLine
          << "      （间隔 1 秒），用差值区分「空转烧核」（SPINNING）和「等锁」（BLOCKED）。" << juce::newLine
          << "      Windows 只说 HangType=Cross-thread，缺的就是这一半。" << juce::newLine
          << "  drag_trace_<pid>.log" << juce::newLine
          << "      调制拖拽的轨迹，含每个 chip 的屏幕矩形。要设 ERRA_SYNTH_TRACE_DRAG=1" << juce::newLine
          << "      才会有；没有这个环境变量时文件夹里是空的，不是坏了。" << juce::newLine
          << "  import_trace.log" << juce::newLine
          << "      预设 / 波表导入的面包屑，追加写、不按进程分。导入失败，或者出现" << juce::newLine
          << "      「振荡器还留着上一个预设的表」，看这个。" << juce::newLine << juce::newLine

          << "其他常见位置（不在这个包里）" << juce::newLine
          << "----------------------------" << juce::newLine
          << "  " << where << juce::newLine
          << "      上面这些日志和 settings.json 的所在，也就是本包 logs/ 的来源。" << juce::newLine
          << "  " << where << "\\instances\\" << juce::newLine
          << "      每个正在运行的实例一张 <pid>.json 卡片（端口、预设名、控制数）。" << juce::newLine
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

          << "没有包含什么，为什么" << juce::newLine
          << "--------------------" << juce::newLine
          << "  · settings.json 里的密钥类字段已脱敏。需要原始文件时请自己再附上。" << juce::newLine
          << "  · ErraSynth.settings、hang_captures/、CrashDumps/ 体积大或含环境信息，" << juce::newLine
          << "    没有自动收进来。开发者明确要的时候再单独给。" << juce::newLine
          << "  · 日志只收了每类最新的一小批。SUMMARY.txt 里写了文件夹里实际还有多少，" << juce::newLine
          << "    两者对不上是正常的。" << juce::newLine << juce::newLine

          << "怎么读 shutdown_trace 的 dt" << juce::newLine
          << "---------------------------" << juce::newLine
          << "  t=+  141ms  dt=+  110ms  tid 24812     ~control server exit" << juce::newLine
          << "  t=+  172ms  dt=+   31ms  tid 24812   ~processor engine destroyed" << juce::newLine
          << "                                          ^ 下一行本该在这里，没有，就是它卡住了" << juce::newLine;

        return s;
    }

    // ---- the zip -----------------------------------------------------------

    //  Writes the bundle. Returns false with `error` set to something a user can
    //  act on; the caller shows it and nothing else has to know why.
    inline bool writeBundle (ErraSynthAudioProcessor& proc, const juce::File& target,
                             juce::String& error)
    {
        const juce::File dir = logDirectory();

        // Tidy before counting, not after: the numbers in SUMMARY.txt are meant
        // to describe what the user will find if they go and look.
        if (dir.isDirectory())
            erratrace::rotateLogs();

        juce::ZipFile::Builder zip;

        auto addText = [&zip] (const juce::String& text, const juce::String& storedName)
        {
            juce::MemoryOutputStream buffer;
            // UTF-8 with a byte-order mark, CRLF line endings: these files get
            // opened in Notepad, and on Windows that is the pair that keeps
            // Chinese text from turning into boxes.
            buffer.writeText (text, false, true, "\r\n");

            // The builder reads its entries at writeToStream() time, so the
            // input stream has to own its bytes - `buffer` dies with this lambda
            // call, and keepInternalCopyOfData is what makes that safe.
            zip.addEntry (new juce::MemoryInputStream (buffer.getData(), buffer.getDataSize(), true),
                          9, storedName, juce::Time::getCurrentTime());
        };

        addText (versionText (proc), "VERSION.txt");
        addText (summaryText (proc), "SUMMARY.txt");
        addText (redactedSettings(), "settings-redacted.json");
        addText (readmeText(), "README-diagnostics.txt");

        if (dir.isDirectory())
        {
            for (const auto& prefix : logFamilies())
            {
                const auto files = familyFiles (dir, prefix);

                for (int i = 0; i < (int) files.size() && i < kLogsPerFamilyInBundle; ++i)
                    zip.addFile (files[(size_t) i].file, 9, "logs/" + files[(size_t) i].name);

                // Anything past the cap is deliberately left behind - SUMMARY.txt
                // already says how many are in the folder, so the difference
                // between "what is there" and "what is in here" is visible rather
                // than a quiet edit of the truth.
            }

            const juce::File breadcrumb = dir.getChildFile ("import_trace.log");

            if (breadcrumb.existsAsFile())
            {
                if (breadcrumb.getSize() <= kImportTraceTailBytes)
                {
                    zip.addFile (breadcrumb, 9, "logs/import_trace.log");
                }
                else
                {
                    juce::FileInputStream in (breadcrumb);

                    if (in.openedOk())
                    {
                        in.setPosition (breadcrumb.getSize() - kImportTraceTailBytes);

                        // Do not start mid-line: this file is read by a person.
                        while (! in.isExhausted() && in.readByte() != '\n') {}

                        juce::MemoryOutputStream buffer;
                        buffer.writeText ("(head elided: " + humanBytes (breadcrumb.getSize())
                                              + " total, last " + humanBytes (kImportTraceTailBytes)
                                              + " below)\r\n", false, true, "\r\n");
                        buffer.writeFromInputStream (in, -1);

                        zip.addEntry (new juce::MemoryInputStream (buffer.getData(),
                                                                   buffer.getDataSize(), true),
                                      9, "logs/import_trace.log",
                                      breadcrumb.getLastModificationTime());
                    }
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
