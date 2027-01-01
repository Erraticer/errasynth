// The diagnostics command: plan a bundle, write it, or open the folder it comes
// from. One of the control server's command families.
//
// Why the port needs this at all
// ------------------------------
// The SETTINGS page already exports a bundle, but that button needs a hand. An AI
// agent asked to work out why a patch misbehaves cannot click it, and neither
// can a script running on a tester's machine; and "external AI can drive this
// synth" is one of the two things this fork exists for, so the export has to be
// reachable the same way every other control is - over the port.
//
// The important part is what it does NOT do: it does not reimplement the
// collection. plan and collect both go through osui::diagnostics, the same
// buildPlan()/writeBundle() the button calls, so the list an agent reads back
// is the list the user would see if they clicked, and the archive is built from
// that same Plan. A second implementation here would drift from the first the
// moment either gained a checkbox.
//
// Wire shape:
//
//   {"cmd":"diagnostics"}                                  -> plan
//   {"cmd":"diagnostics","action":"plan","options":{...}}  -> plan
//   {"cmd":"diagnostics","action":"collect","saveTo":"...","options":{...}}
//   {"cmd":"diagnostics","action":"open"}
//
// `plan` writes nothing - not even the log rotation, which is reported as a
// number rather than performed. That matters: an agent asking what a bundle
// would contain must not be able to change the machine by asking.

#include "ControlServer.h"
#include "ControlServerInternal.h"
#include "PluginProcessor.h"

#include "ui/Diagnostics.h"

#include <string>

using namespace errasynth_control;

namespace
{
    //  The bounds are the ones the folder can actually be asked for without
    //  making the reply, or the archive, absurd. logsPerFamily is capped well
    //  above any real family size but below "the whole folder" so a caller
    //  cannot turn a status call into a multi-hundred-megabyte zip by guessing a
    //  large number.
    constexpr int kMaxLogsPerFamily = 1000;
    constexpr int kMaxTailKb = 16 * 1024;

    //  How many entries the *reply* lists. The zip is not bounded by this - a
    //  caller who asks for 1000 traces gets 1000 traces - but a preview that
    //  pastes 1000 lines into an agent's context window has stopped being a
    //  preview. What is left out is counted rather than dropped silently.
    constexpr int kMaxEntriesListed = 200;

    const char* kindName (osui::diagnostics::Entry::Kind k)
    {
        switch (k)
        {
            case osui::diagnostics::Entry::Kind::Text: return "text";
            case osui::diagnostics::Entry::Kind::File: return "file";
            case osui::diagnostics::Entry::Kind::Tail: return "tail";
        }

        return "?";
    }

    osui::diagnostics::Options optionsFrom (const Json& request)
    {
        osui::diagnostics::Options o;
        const Json opts = request.value ("options", Json::object());

        if (! opts.is_object())
            return o;

        o.logsPerFamily        = opts.value ("logsPerFamily", o.logsPerFamily);
        o.includeImportTrace   = opts.value ("includeImportTrace", o.includeImportTrace);
        o.includeSettings      = opts.value ("includeSettings", o.includeSettings);
        o.redactSecrets        = opts.value ("redactSecrets", o.redactSecrets);
#if JUCE_MAC
        o.includeInstanceCards = false; // Local discovery files contain credentials.
#else
        o.includeInstanceCards = opts.value ("includeInstanceCards", o.includeInstanceCards);
#endif
        o.importTraceTailKb    = opts.value ("importTraceTailKb", o.importTraceTailKb);

        o.logsPerFamily     = juce::jlimit (0, kMaxLogsPerFamily, o.logsPerFamily);
        o.importTraceTailKb = juce::jlimit (1, kMaxTailKb, o.importTraceTailKb);
        return o;
    }

    Json optionsJson (const osui::diagnostics::Options& o)
    {
        Json j;
        j["logsPerFamily"]        = o.logsPerFamily;
        j["includeImportTrace"]   = o.includeImportTrace;
        j["includeSettings"]      = o.includeSettings;
        j["redactSecrets"]        = o.redactSecrets;
        j["includeInstanceCards"] = o.includeInstanceCards;
        j["importTraceTailKb"]    = o.importTraceTailKb;
        return j;
    }

    //  The reply body for both plan and collect: identical shape, so a caller
    //  that planned and then collected can diff the two and see that the archive
    //  is the one it agreed to.
    Json planToJson (const osui::diagnostics::Plan& p,
                     const osui::diagnostics::Options& o)
    {
        using namespace osui::diagnostics;

        Json b;
        b["commit"] = commit().toStdString();
        b["built"] = buildStamp().toStdString();
        b["dirty"] = builtDirty();
        b["logDirectory"] = p.logDir == juce::File() ? std::string()
                                                     : p.logDir.getFullPathName().toStdString();
        b["options"] = optionsJson (o);
        b["bundleFileName"] = bundleFileName().toStdString();

        Json entries = Json::array();
        int listed = 0;

        for (const auto& e : p.entries)
        {
            if (listed >= kMaxEntriesListed)
                break;

            Json j;
            j["storedName"] = e.storedName.toStdString();
            j["note"] = e.note.toStdString();
            j["bytes"] = (long long) e.bytes;
            j["kind"] = kindName (e.kind);
            entries.push_back (j);
            ++listed;
        }

        b["entries"] = entries;
        b["entriesListed"] = listed;
        b["entriesTotal"] = (int) p.entries.size();
        b["entriesOmitted"] = (int) p.entries.size() - listed;

        Json total;
        total["entries"] = (int) p.entries.size();
        total["bytes"] = (long long) p.totalBytes;
        total["human"] = humanBytes (p.totalBytes).toStdString();
        b["total"] = total;

        Json families = Json::array();

        for (const auto& f : p.families)
        {
            Json j;
            j["prefix"] = f.prefix.toStdString();
            j["inFolder"] = f.inFolder;
            j["inBundle"] = f.inBundle;
            j["folderBytes"] = (long long) f.folderBytes;
            families.push_back (j);
        }

        b["families"] = families;

        Json left;
        left["hangCaptures"] = p.hangCaptures;
        left["instanceCards"] = p.instanceCardsInFolder;
        left["archivedTraces"] = p.archivedTraces;
        b["foldersNotIncluded"] = left;

        Json crumb;
        crumb["found"] = p.importTraceFound;
        crumb["bytes"] = (long long) p.importTraceBytes;
        crumb["included"] = o.includeImportTrace;
        b["importTrace"] = crumb;

        Json settings;
        settings["found"] = p.settingsFound;
        settings["bytes"] = (long long) p.settingsBytes;
        settings["included"] = o.includeSettings;
        settings["redacted"] = o.includeSettings && o.redactSecrets;
        b["settings"] = settings;

        // Named as a number rather than done: see the file comment. A caller
        // that then collects will have caused exactly this much tidying.
        Json rotation;
        rotation["wouldRemove"] = p.rotateWouldRemove;
        rotation["rule"] = "newest 30 of each family, and anything written in the last 14 days";
        b["rotation"] = rotation;

        return b;
    }

    //  Where a collect actually writes. `saveTo` is allowed to be a folder, a
    //  folder that does not exist yet, or a file name - the three things a caller
    //  reaches for - rather than only the one the UI happens to pass.
    juce::File resolveTarget (const juce::String& saveTo)
    {
        const juce::File f (saveTo);

        if (f.existsAsFile())
            return f;

        if (f.isDirectory() || f.getFileExtension().isEmpty())
            return f.getChildFile (osui::diagnostics::bundleFileName());

        return f;
    }
}

juce::String ControlServer::handleDiagnostics (const Json& request, const Json& envelope)
{
    const std::string cmd = request.value ("cmd", std::string());

    if (cmd == "performance")
    {
        auto& meter = processor.callbackMeter();
        const auto op = request.value ("action", std::string ("read"));
        std::uint64_t started = 0;
        if (op == "start")
        {
            started = meter.start (request.value ("onlyIfIdle", false));
            if (! started) return fail ("monitor already running", "MONITOR_BUSY");
        }
        else if (op == "stop") meter.stop (request.value ("epoch", std::uint64_t (0)));
        else if (op != "read") return fail ("performance action must be start, read or stop");
        const auto r = meter.read();
        Json report {{"enabled", r.enabled}, {"epoch", r.epoch}, {"blocks", r.count},
                     {"windowBlocks", r.window}, {"overBudget", r.over}};
        if (started) report["startedEpoch"] = started;
        if (r.count)
        {
            report["sampleRate"] = r.rate;
            report["blockSize"] = r.frames;
            report["lastBudgetMs"] = 1000.0 * r.frames / r.rate;
            report["lastMs"] = r.lastNs / 1e6;
            report["meanMs"] = r.elapsedNs / 1e6 / r.count;
            report["worstMs"] = r.worstNs / 1e6;
            report["audioSeconds"] = r.budgetNs / 1e9;
            report["loadPct"] = 100.0 * r.elapsedNs / r.budgetNs;
            report["peakLoadPct"] = r.peakPpm / 10000.0;
            report["windowLoadPct"] = Json{{"p50", r.p50}, {"p95", r.p95}, {"p99", r.p99}};
           #if ! ERRA_FX_ONLY
            report["voices"] = r.lastVoices;
            report["peakVoices"] = r.peakVoices;
            report["midiBufferMoves"] = r.growths;
            report["maxMidiBytes"] = r.maxMidiBytes;
           #endif
        }
        report["scope"] = "processBlock wall time / audio budget. Not host CPU or an xrun counter.";
        return reply (report, envelope);
    }

    if (cmd != "diagnostics")
        return {};

    const std::string action = request.value ("action", std::string ("plan"));
    const auto options = optionsFrom (request);

    if (action == "plan")
        return reply (planToJson (osui::diagnostics::buildPlan (processor, options), options),
                      envelope);

    if (action == "collect")
    {
        const std::string saveTo = request.value ("saveTo", std::string());

        if (saveTo.empty())
            return fail ("collect needs saveTo - a folder, or the .zip to write");

        const juce::File target = resolveTarget (juce::String (saveTo));

        //  A bundle is a zip of logs and settings, so where it lands matters for
        //  the same reason a preset's does - and it is the one write whose
        //  content is about the user rather than for them.
        if (auto why = writePathProblem (target); why.isNotEmpty())
            return fail (why, "PATH_REFUSED");

        // The parent may not exist yet; a caller that named a folder should not
        // have to create it first.
        target.getParentDirectory().createDirectory();

        juce::String error;
        osui::diagnostics::Plan written;

        if (! osui::diagnostics::writeBundle (processor, target, options, error, &written))
            return fail (error);

        Json b = planToJson (written, options);
        b["path"] = target.getFullPathName().toStdString();
        b["onDiskBytes"] = (long long) target.getSize();
        b["onDiskHuman"] = osui::diagnostics::humanBytes (target.getSize()).toStdString();

        // Named so a caller cannot mistake a bundle for the whole picture: the
        // zip is what the plan listed, and anything the plan left out is in
        // foldersNotIncluded above and in SUMMARY.txt inside.
        b["note"] = "the archive holds exactly the entries listed above";
        return reply (b, envelope);
    }

    if (action == "open")
    {
        const auto dir = osui::diagnostics::logDirectory();

        // revealToUser goes through the shell, which wants the message thread -
        // this handler runs on the socket thread. Queued rather than refused,
        // and said to be queued, because "did it open" is not a question a
        // synchronous reply can answer anyway.
        juce::MessageManager::callAsync ([dir]
        {
            if (dir.isDirectory())
                dir.revealToUser();
            else if (dir.getParentDirectory().isDirectory())
                dir.getParentDirectory().revealToUser();
        });

        Json b;
        b["queued"] = true;
        b["directory"] = dir == juce::File() ? std::string() : dir.getFullPathName().toStdString();
        return reply (b, envelope);
    }

    return fail ("unknown diagnostics action: " + juce::String (action)
                     + " (expected plan, collect or open)");
}
