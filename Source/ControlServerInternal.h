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

#include <atomic>
#include <cmath>
#include <memory>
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
    //
    // There is a third spelling, and it is the one that actually cost a turn:
    // a caller that reads "Reverb Mix" off a control reply and re-types it as
    // an identifier writes "reverb_mix", which is neither the engine name nor
    // the display name. foldIdentifier() below is what makes that land on
    // reverb_dry_wet. It refuses when two controls fold to the same string:
    // guessing between them would silently change the wrong control.
    std::string resolveControlName (ErraSynthAudioProcessor& p, const juce::String& input);

    // Lower case, and every run of anything that is not a letter or a digit
    // dropped: "Reverb Mix", "reverb_mix", "reverbMix" and "REVERBDryWet" all
    // fold to something comparable. Not a lookup by itself - only the tie
    // breaking above and the suggestion lists below use it.
    juce::String foldIdentifier (const juce::String& text);

    // Edit distance, for callers that rank their own candidate lists (the
    // modulation matrix orders its connections by this). Case and underscores
    // do not count as mistakes - fold both sides first.
    int nameDistance (const juce::String& a, const juce::String& b);

    // Up to `limit` of `candidates` that are a plausible misspelling of
    // `asked`, formatted "a, b, c"; empty when nothing is close enough to be
    // worth suggesting. Distance is measured folded, so case and underscores
    // do not count as three mistakes.
    juce::String nearestNames (const juce::String& asked,
                               const std::vector<juce::String>& candidates,
                               int limit = 3);

    // A "no such name" reply with its suggestions already attached:
    //   unknown control: reverb_mik; did you mean: reverb_dry_wet, ...
    // Every rejection that is really a name miss should be built with this
    // rather than by concatenation, because a rejection that names nothing
    // close costs the caller a whole extra round trip to find out.
    std::string unknownName (const juce::String& head, const juce::String& asked,
                             const std::vector<juce::String>& candidates);

    // Every control name the port accepts, engine names only - what
    // unknownName() reports from.
    std::vector<juce::String> controlNameList (ErraSynthAudioProcessor& p);

    // Filenames under `dir` (extension stripped) that `asked` is a plausible
    // misspelling of. This is the suggestion half of "no such preset" and
    // "no such wavetable": a caller guessing a path is the one failure that
    // cannot be described, only answered.
    juce::String filesNear (const juce::File& dir, const juce::String& asked, int limit = 3);

    const vital::ValueDetails* detailsFor (const std::string& name);

    // The enum labels of an indexed parameter, or a null Json for anything else.
    Json enumLabels (const vital::ValueDetails& d);

    // A caller may name an enum value instead of numbering it.
    bool valueFromLabel (const vital::ValueDetails& d, const juce::String& label, float& out);

    // One control as a client sees it: name, display name, range, default,
    // units, description, enum labels, current value.
    Json describe (ErraSynthAudioProcessor& p, const std::string& name);

    // Twelve of the controls are measured in semitones because the engine's
    // cutoff is a note number, not a frequency: the filter/eq/delay/chorus
    // cutoffs, the four reverb shelves, and the phaser and flanger centres.
    // The number is correct and unusable - a caller who wants 900 Hz has to
    // know that note 69 is 440 Hz, and nothing in the reply says so. A model
    // left to work that out spent two extra turns re-reading the docs to find
    // the reference it had only guessed at. So the reply states the frequency
    // too, from the one place that knows how the numbering works.
    //
    // The unit alone cannot decide this, because "semitones" is also the unit
    // of a distance: a transpose, a bend range, a mod depth. The name decides:
    // a cutoff or a centre is a place, everything else is a gap. Returns 0 for
    // a control that is not a frequency, which is every other case.
    double semitoneFrequencyHz (const std::string& name, const juce::String& units, float value);

    // The single write path. False means the processor rejected the name;
    // `applied` is the value that actually landed, after clamping.
    bool writeControl (ErraSynthAudioProcessor& p, const std::string& name, float value, float& applied);

    Json modulationSummary (const std::string& source, const std::string& destination, int index);

    // An import records what it had to approximate as strings; several replies
    // (import, analyze, library's preset_read) want them as a JSON array.
    Json stringArrayJson (const std::vector<juce::String>& v);

    // ==================== where a write may land ====================
    //  Empty when the file is a kind this server writes, inside a folder the
    //  user owns; otherwise the sentence to send back saying why not. Reads are
    //  not covered: no command returns a file's bytes, so a read is an oracle
    //  about one file rather than a copy of it.
    //
    //  Every command that takes a caller-chosen path and writes it goes through
    //  here - save, export, analyze's wav dump, generate's output, diagnostics
    //  collect, page snapshot. See the definition in ControlServer.cpp for the
    //  two rules (extension, then location) and why both are needed.
    juce::String writePathProblem (const juce::File& file);

    bool writePathAllowed (const juce::File& file);

    // ==================== where a request may be sent ====================
    //  Empty when the address may be used; otherwise the sentence to send back.
    //  `fromRequest` says whether this endpoint came in with the request (a
    //  one-off the caller made up) or out of SETTINGS (the user's own choice).
    //  The two are not judged the same - see the definition for the argument.
    //
    //  Every scheme but http/https is refused either way, including file:, which
    //  URL::createInputStream would serve by reading the disk.
    juce::String endpointProblem (const juce::String& endpoint, bool fromRequest);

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
        // Local editor commands (including AI undo) already own this queue.
        // Waiting for a posted callback here would block its only consumer.
        if (juce::MessageManager::existsAndIsCurrentThread())
        {
            try { fn(); return true; }
            catch (...) { return false; }
        }

        // Callers borrow stack variables. Cancel queued work on timeout.
        // Once started it must finish before those references can expire.
        struct Dispatch
        {
            std::atomic<bool> claimed { false };
            juce::WaitableEvent done;
            bool success = false;
        };
        auto job = std::make_shared<Dispatch>();
        if (! juce::MessageManager::callAsync ([fn, job]() mutable {
            if (job->claimed.exchange (true)) return;
            try { fn(); job->success = true; }
            catch (...) { job->success = false; }
            job->done.signal();
        })) return false;
        // A host can destroy the instance from the message thread itself.
        // Observe the connection's stop signal even when that queue is stalled.
        auto* worker = juce::Thread::getCurrentThread();
        const auto deadline = juce::Time::getMillisecondCounterHiRes() + timeoutMs;
        while (! (worker && worker->threadShouldExit()))
        {
            const auto left = deadline - juce::Time::getMillisecondCounterHiRes();
            if (left <= 0) break;
            if (job->done.wait (juce::jlimit (1, 10, (int) std::ceil (left))))
                return job->success;
        }
        if (! job->claimed.exchange (true)) return false;
        job->done.wait();
        return job->success;
    }
}
