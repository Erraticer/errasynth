#pragma once

// Helpers shared by the control server's command handlers.
//
// These used to be an anonymous namespace at the top of ControlServer.cpp, next
// to a dispatch() that held every command in one 1400-line body. The command
// families now live in their own translation units (ControlServer_Read.cpp and
// friends), so the helpers have to be visible to all of them: declared here,
// defined once in ControlServer.cpp. None of them is a template, so there is no
// ODR exposure and no cost.
//
// One rule is encoded by these helpers and is worth stating once, because the
// whole split depends on it: a control is written only through
// ErraSynthAudioProcessor::setControlValue and read back from the engine's
// control map. writeControl() below is that single path, and the editor reaches
// the same one through the processor, so clamping and host notification cannot
// drift into a second copy somewhere.

#include <juce_core/juce_core.h>

#include "json/json.h"              // the nlohmann json already vendored with vital
#include "synth_parameters.h"
#include "synth_types.h"

#include <string>
#include <vector>

class ErraSynthAudioProcessor;

namespace errasynth_control
{
    using Json = nlohmann::json;

    int currentProcessId();

    // The live control map: engine name -> value. A name that is not in here
    // does not exist as far as the port is concerned, which is why every
    // lookup below asks hasControl() first rather than trusting the table.
    vital::control_map& controlsOf (ErraSynthAudioProcessor& p);

    bool hasControl (ErraSynthAudioProcessor& p, const std::string& name);

    // Accepts the engine name ("filter_1_cutoff") or the display name
    // ("Filter 1 Cutoff"), because the AI tools pass back whatever the model
    // wrote. An empty result means "no such control" and is what the failure
    // replies report.
    std::string resolveControlName (ErraSynthAudioProcessor& p, const juce::String& input);

    const vital::ValueDetails* detailsFor (const std::string& name);

    // The enum labels of an indexed parameter, or a null Json for anything else.
    Json enumLabels (const vital::ValueDetails& d);

    // A caller may name an enum value instead of numbering it.
    bool valueFromLabel (const vital::ValueDetails& d, const juce::String& label, float& out);

    // One control as a client sees it: name, display name, range, default,
    // units, description, enum labels, current value.
    Json describe (ErraSynthAudioProcessor& p, const std::string& name);

    // The single write path. False means the processor rejected the name;
    // `applied` is the value that actually landed, after clamping.
    bool writeControl (ErraSynthAudioProcessor& p, const std::string& name, float value, float& applied);

    Json modulationSummary (const std::string& source, const std::string& destination, int index);

    // An import records what it had to approximate as strings; several replies
    // (import, analyze, library's preset_read) want them as a JSON array.
    Json stringArrayJson (const std::vector<juce::String>& v);

    // Run `fn` on the message thread and wait for it. Copied, not referenced,
    // so a timeout leaves nothing dangling: the queued callable owns its own
    // copy of the work.
    //
    // The service loop runs on its own thread and every editor component lives
    // on the message thread, so anything that touches a page - reading its
    // labels, pressing its buttons - has to be marshalled through here. It
    // started life in ControlServer_Pattern.cpp and moved here when `match`
    // needed the same thing; one copy, because two would eventually disagree
    // about what a timeout means.
    template <typename Fn>
    bool onMessageThread (Fn fn, int timeoutMs = 15000)
    {
        juce::WaitableEvent done;
        juce::MessageManager::callAsync ([fn, &done]() mutable { fn(); done.signal(); });
        return done.wait (timeoutMs);
    }
}
