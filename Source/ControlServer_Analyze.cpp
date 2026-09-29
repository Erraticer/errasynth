// // The analysis refusal, and the render it disables.
//
//   analyze/render and the preset scan batch are disabled: their render loops
//   ran on the message thread and froze the whole UI for as long as the render
//   lasted (processing suspended, so silent too). The refusal below is what
//   answers those commands today.
//
//   The implementation they used to run is kept under #if 0 - not deleted -
//   because it is the shape a worker-thread version needs, and the note in it
//   says as much. While the refusal is in place nothing under it compiles, so
//   it cannot be reached by accident either.
//
// One of the control server's command families; see ControlServer.cpp for the
// router and for why this one has to sit where it does.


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

juce::String ControlServer::handleAnalyze (const Json& request, const Json& envelope)
{
    const std::string cmd = request.value ("cmd", std::string());

    if (cmd == "analyze" || cmd == "render"
        || (cmd == "preset" && request.value ("action", std::string()) == "scan"))
        return fail ("analysis tools are disabled (they froze the UI; need a worker thread)");

    return {};

#if 0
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
        return reply (analysis, envelope);
    }
#endif

    return {};
}
