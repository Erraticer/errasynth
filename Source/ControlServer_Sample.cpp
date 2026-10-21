// // The sample side of the control port.
//
//   sample action=info path=...    measure a recording before it becomes a patch
//   sample action=selftest         the analyser's own acceptance line
//
//   `analyze` renders a note and measures the patch that results. This is the
//   other direction: it measures a *file*, which is what the MATCH page needs
//   before there is any patch to render. The two share the descriptor
//   definitions on purpose (see SampleAnalyzer.h) so the targets shown next to
//   a recording are the same yardstick a render will later be held to.
//
//   Nothing here touches engine state, so unlike analyze it does not need the
//   message thread, the callback lock or a suspend: it reads a file and does
//   arithmetic on the caller's own thread. What it *does* need is a bounded
//   amount of work - a half-hour file is capped in SampleAnalyzer before the
//   FFT sees it.
//
//   Deliberately absent: any way to write the table. Cutting and loading is
//   `library action=wavetable_load`, which already exists and already goes
//   through the message thread for the swap. A second path to the same state is
//   how the two drift apart.
//
// One of the control server's command families; see ControlServer.cpp for the
// router.

#include "ControlServer.h"
#include "ControlServerInternal.h"
#include "PluginProcessor.h"
#include "SampleAnalyzer.h"

using Json = nlohmann::json;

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

    return fail ("unknown sample action: " + juce::String (action)
                 + " (info, selftest)");
}
