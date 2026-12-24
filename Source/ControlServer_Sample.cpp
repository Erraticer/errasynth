// // The sample side of the control port.
//
//   sample action=info path=...    measure a recording before it becomes a patch
//   sample action=selftest         the analyser's own acceptance line
//   sample action=slice path=...   cut a recording into a kit, one hit per key
//   sample action=roots            the folders the SAMPLE page's strip reads
//
//   `roots` exists because "which folders does the browser read" and "where does
//   the synth write" used to have different answers: Generated\ was outside
//   sampleRoots() until the SETTINGS GENERATED row arrived, so a generated clip or
//   a baked take was loadable once and then unreachable. The two answers now
//   come from one function, and this action reads that function - so a test can
//   assert they agree without opening a menu.
//
//   `analyze` renders a note and measures the patch that results. This is the
//   other direction: it measures a *file*, which is what the MATCH page needs
//   before there is any patch to render. The two share the descriptor
//   definitions on purpose (see SampleAnalyzer.h) so the targets shown next to
//   a recording are the same yardstick a render will later be held to.
//
//   `slice` is the only action here that touches engine state, and it is the
//   slice work's S0 + S1 (see Slicer.h): find the transients, one zone per hit,
//   whole table in one publish. It goes through the message thread because of
//   that write - unlike info/selftest, which read a file and do arithmetic on
//   the caller's own thread.
//
//   Deliberately absent: any way to write *one* zone. Cutting and loading is
//   `library action=wavetable_load`, which already exists and already goes
//   through the message thread for the swap. A second path to the same state is
//   how the two drift apart. `slice` is not that second path - it is a whole
//   table decided at once, which is the case the single-zone doors cannot
//   express.
//
// One of the control server's command families; see ControlServer.cpp for the
// router.

#include "ControlServer.h"
#include "ControlServerInternal.h"
#include "PluginProcessor.h"
#include "SampleAnalyzer.h"
//  The zone table's own header, for the `zones` read-back: PluginProcessor.h
//  only forwards vital::Sample, so zoneCount()/zone() are not visible without
//  this.
#include "sample_source.h"

using Json = nlohmann::json;
using namespace errasynth_control;

juce::String ControlServer::handleSample (const Json& request, const Json& envelope)
{
    const std::string cmd = request.value ("cmd", std::string());
    if (cmd != "sample")
        return {};

    const std::string action = request.value ("action", std::string ("info"));

    if (action == "selftest")
    {
        const juce::String failures = ossample::selftest();

        Json b = Json::object();
        b["selftest"] = failures.isEmpty() ? "pass" : "fail";
        if (failures.isNotEmpty())
            b["failures"] = failures.toStdString();

        //  The same eight cases SampleAnalyzer::selftest walks, named here so a
        //  caller knows what a pass covers without reading the source.
        b["covers"] = { "55Hz", "110Hz", "220Hz", "440Hz", "640Hz", "880Hz", "1kHz",
                        "white noise reads as L0" };
        return reply (b, envelope);
    }

    if (action == "info")
    {
        if (! request.count ("path") || ! request["path"].is_string())
            return fail ("missing 'path'");

        const juce::String given = juce::String (request["path"].get<std::string>()).unquoted();
        //  JUCE's isAbsolutePath takes the path it is asking about; it is not a
        //  member. A relative path is read against the process's working
        //  directory, which is where a caller that passed one meant it.
        const juce::File file = juce::File::isAbsolutePath (given)
                              ? juce::File (given)
                              : juce::File::getCurrentWorkingDirectory().getChildFile (given);

        if (! file.existsAsFile())
            return fail ("no such file: " + given);

        const auto analysis = ossample::analyzeFile (file);

        if (analysis.numSamples <= 0)
            return fail (analysis.notes.isNotEmpty() ? analysis.notes
                                                     : "could not read " + given);

        Json b = Json::object();
        b["sample"] = analysis.toJson();
        return reply (b, envelope);
    }

    if (action == "roots")
    {
        //  Names, folders and how many playable files each holds. The wildcard
        //  mirrors the sample strip's own (Visualisers.h, kSampleWildcard): a
        //  count taken with a narrower pattern would answer a different
        //  question than the menu does.
        static constexpr const char* kWildcard = "*.wav;*.aiff;*.aif;*.flac;*.ogg;*.mp3";

        Json rows = Json::array();
        for (const auto& root : ErraSynthAudioProcessor::sampleRoots())
        {
            juce::Array<juce::File> found;
            root.dir.findChildFiles (found, juce::File::findFiles, true, kWildcard);

            Json row = Json::object();
            row["name"] = root.name.toStdString();
            row["dir"] = root.dir.getFullPathName().toStdString();
            row["files"] = found.size();
            rows.push_back (row);
        }

        Json b = Json::object();
        b["roots"] = rows;
        b["generatedDir"] = ErraSynthAudioProcessor::generatedAudioDir()
                                .getFullPathName().toStdString();
        return reply (b, envelope);
    }

    if (action == "zones")
    {
        //  The table as the engine holds it, which is the only honest way to
        //  check that a slice landed: `slice`'s own reply says what it *built*,
        //  and a writer that reports success while publishing nothing looks
        //  identical from that side. This reads back through the same accessors
        //  the zone map uses, so it cannot disagree with what the editor shows.
        Json rows = Json::array();

        const bool ran = onMessageThread ([this, &rows]
            {
                vital::Sample* sample = processor.engine().getSample();
                if (sample == nullptr)
                    return;

                for (int z = 0; z < sample->zoneCount(); ++z)
                {
                    const vital::Sample::Zone& zone = sample->zone (z);

                    Json row = Json::object();
                    row["index"] = z;
                    // Single-sample presets store the clip name on the bank.
                    // The legacy decoder leaves the row label at its initial value.
                    const auto bankName = sample->getName();
                    row["name"] = sample->zoneCount() == 1 && !bankName.empty()
                                  && (zone.name.empty() || zone.name == "White Noise")
                                ? bankName : zone.name;
                    row["low"] = zone.low_key;
                    row["high"] = zone.high_key;
                    row["root"] = zone.root;
                    row["gain"] = zone.gain;
                    row["length"] = sample->zoneSampleLength (z);
                    row["rate"] = sample->zoneSampleRate (z);
                    rows.push_back (row);
                }
            });

        if (! ran)
            return fail ("the message thread did not answer within 15 s");

        Json b = Json::object();
        b["count"] = (int) rows.size();
        b["zones"] = rows;

        //  The table's republish counter. It is what distinguishes "one publish
        //  for the whole kit" from "one per row": N rows in and +1 here is S0
        //  working, +N is the setter loop S0 replaced.
        int bankVersion = -1;
        int sampleVersion = -1;
        const bool read2 = onMessageThread ([this, &bankVersion, &sampleVersion]
            {
                if (vital::Sample* sample = processor.engine().getSample())
                {
                    bankVersion = sample->getBankVersion();
                    sampleVersion = sample->getVersion();
                }
            });

        if (read2)
        {
            b["bankVersion"] = bankVersion;
            b["sampleVersion"] = sampleVersion;
        }

        return reply (b, envelope);
    }

    if (action == "slice")
    {
        if (! request.count ("path") || ! request["path"].is_string())
            return fail ("missing 'path'");

        const juce::String given = juce::String (request["path"].get<std::string>()).unquoted();
        const juce::File file = juce::File::isAbsolutePath (given)
                              ? juce::File (given)
                              : juce::File::getCurrentWorkingDirectory().getChildFile (given);

        if (! file.existsAsFile())
            return fail ("no such file: " + given);

        //  Where the first piece lands. C1 (36) is the drum-kit convention and
        //  leaves the upper half of the keyboard for the user's own zones; a
        //  caller that wants a kit somewhere else names it.
        int firstKey = request.value ("firstKey", 36);
        int maxKeys = request.value ("maxKeys", 64);

        //  A probe sweeps this, so it is read as a plain number and clamped by the
        //  processor rather than rejected here.
        const float sensitivity = (float) request.value ("sensitivity", 0.4);

        //  The same second press the page offers as "cut anyway (64)". Off by
        //  default here too: a caller that passes nothing gets the guard's
        //  answer, so the port and the page refuse the same material.
        const bool force = request.value ("force", false);

        //  One key per sound, which is what the page does by default. A probe
        //  that wants the raw one-hit-one-key table passes onePerSound=false;
        //  keeping the default the same on both doors is the point, so a probe
        //  measures what the user gets.
        const bool onePerSound = request.value ("onePerSound", true);
        const float soundMergeDb = (float) request.value ("soundMergeDb", 4.5);

        ErraSynthAudioProcessor::SliceKitReport report;

        const bool ran = onMessageThread ([this, &report, &file, firstKey, maxKeys, sensitivity,
                                           force, onePerSound, soundMergeDb]
            {
                report = processor.sliceSampleToKit (file, firstKey, maxKeys, sensitivity,
                                                     force, onePerSound, soundMergeDb);
            }, 30000);

        if (! ran)
            return fail ("the message thread did not answer within 30 s");

        Json b = Json::object();
        b["ok"] = report.ok;
        b["pieces"] = report.pieces;
        b["firstKey"] = report.firstKey;
        b["lastKey"] = report.lastKey;
        b["onsetsFound"] = report.onsetsFound;
        b["droppedOver"] = report.droppedOver;
        b["sounds"] = report.sounds;
        b["foldedHits"] = report.foldedHits;
        b["forced"] = report.forced;
        b["forcePieces"] = report.forcePieces;
        b["replacedZones"] = report.replacedZones;
        b["milliseconds"] = report.milliseconds;
        b["seconds"] = report.seconds;
        b["sampleRate"] = report.sampleRate;
        b["channels"] = report.channels;
        b["file"] = file.getFileName().toStdString();

        //  The detector's numbers, always - including on a failure, which is the
        //  only case where they matter.
        Json detector = Json::object();
        detector["frames"] = report.frames;
        detector["p50"] = report.fluxP50;
        detector["p90"] = report.fluxP90;
        detector["peak"] = report.fluxPeak;
        detector["margin"] = report.threshold;
        detector["aboveLine"] = report.aboveLine;
        detector["localMaxima"] = report.localMaxima;
        detector["density"] = report.density;
        b["detector"] = detector;

        if (report.detail.isNotEmpty())
            b["detail"] = report.detail.toStdString();

        if (! report.ok)
        {
            //  fail() drops the body, so the detector's numbers ride in the
            //  message: on a file that produced no kit they are the whole answer.
            return fail (report.message
                         + "  [frames " + juce::String (report.frames)
                         + " p50 " + juce::String (report.fluxP50, 5)
                         + " p90 " + juce::String (report.fluxP90, 5)
                         + " margin " + juce::String (report.threshold, 5)
                         + " above " + juce::String (report.aboveLine)
                         + " maxima " + juce::String (report.localMaxima)
                         + " density " + juce::String (report.density, 2) + "/s]"
                         //  The offer, for a caller that wants to retry with
                         //  force=1: on a refusal `fail()` drops the body, so the
                         //  count has to ride here or the port cannot say what
                         //  pressing force would produce.
                         + "  [force would cut " + juce::String (report.forcePieces)
                         + " keys]");
        }

        b["message"] = report.message.toStdString();
        return reply (b, envelope);
    }

    return fail ("unknown sample action: " + juce::String (action)
                 + " (info, selftest, slice)");
}
