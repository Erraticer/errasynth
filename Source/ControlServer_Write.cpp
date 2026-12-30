// // Writing state: set (one control), setMany (a batch, reported per
// item rather than failing wholesale), and reset (back to the
// parameter defaults). All three go through the same single write
// path as the editor.
//
// One of the control server's command families. This used to be a section of a
// single dispatch() that held every command in one 1400-line body; it now lives
// in its own translation unit, and the router in ControlServer.cpp decides when
// it is asked. The helpers it calls (resolveControlName, writeControl, ...) are
// shared through ControlServerInternal.h.

#include "ControlServer.h"
#include "BridgeParameterEdit.h"
#include "ControlServerInternal.h"
#include "ControlParameterUnits.h"
#include <set>
#include <limits>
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
#include <map>
#include <cmath>
#include <cstdlib>
#include <cstring>

using namespace errasynth_control;

// Only for validated, resolved preview controls. Never infer an arbitrary
// switch from an underscore or confuse a voice filter with the FX filter.
static std::string previewSwitch (const std::string& name)
{
   #if ! ERRA_FX_ONLY
    for (const std::string prefix : {"filter_1_", "filter_2_"})
        if (name.compare (0, prefix.size(), prefix) == 0)
        {
            const auto key = name.substr (prefix.size());
            if (key == "cutoff" || key == "resonance" || key == "drive" || key == "mix"
                || key == "model" || key == "style" || key == "blend")
                return prefix + "on";
        }
   #endif
    for (const auto* effect : serum_tables::kVitalEffects)
    {
        const std::string prefix = std::string (effect) + "_";
        if (name.compare (0, prefix.size(), prefix) == 0 && name != prefix + "on")
            return prefix + "on";
    }
    return {};
}

// Store the resolved numbers the user saw. Re-parsing a second request
// could change a unit, a label, an alias or even the target set.
struct ControlServer::ParameterPreview
{
    struct Read
    {
        std::string name;
        float before;
        ErraSynthAudioProcessor::PresetStamp stamp;
    };
    static constexpr int lifetimeSeconds = 300;
    static constexpr size_t maxPlans = 8;
    const std::string id = juce::Uuid().toString().toStdString();
    const double expires = juce::Time::getMillisecondCounterHiRes() + 1000.0 * lifetimeSeconds;
    std::vector<ParameterChange> changes;
    std::vector<Read> reads;

    std::vector<std::string> conflicts (ErraSynthAudioProcessor& p) const
    {
        std::vector<std::string> names;
        const auto& controls = controlsOf (p);
        for (const auto& r : reads)
        {
            const auto it = controls.find (r.name);
            if (it == controls.end() || ! it->second || it->second->value() != r.before
                || p.hostEditPending (r.name) || ! (p.presetStamp (r.name) == r.stamp))
                names.push_back (r.name);
        }
        return names;
    }
};

juce::String ControlServer::handleWrite (const Json& request, const Json& envelope, DirectWrites* direct)
{
    const std::string cmd = request.value ("cmd", std::string());

    // ---- undo / redo ----
    //  The same stack the editor's Ctrl+Z drives. It lives here rather than in a
    //  family of its own because it is a write: it puts the engine back into an
    //  earlier state. `undoInfo` answers without moving anything, which is what a
    //  probe needs to see the cursor rather than be told it worked.
    if (cmd == "undo" || cmd == "redo" || cmd == "undoInfo")
    {
        const bool wantUndo = (cmd == "undo");
        const bool wantRedo = (cmd == "redo");

        // The editor and its settle timer own the history on the message
        // thread. Move the cursor and read its result in one dispatch.
        bool moved = false, writing = false, pending = false;
        Json out;
        if (! onMessageThread ([&] {
            std::vector<std::string> preserved;
            moved = wantUndo ? processor.undo (&preserved) : wantRedo ? processor.redo (&preserved) : false;
            if (moved && ! preserved.empty()) out["preserved"] = preserved;
            writing = ! moved && (wantUndo || wantRedo) && processor.presetWriteRefusedAt() != 0;
            pending = ! moved && (wantUndo || wantRedo) && processor.historyHostPending();
            out["changed"]  = moved;
            out["canUndo"]  = processor.canUndo();
            out["canRedo"]  = processor.canRedo();
            out["depth"]    = processor.undoDepth();
            out["position"] = processor.undoPosition();
        })) return fail ("history operation did not complete; inspect undoInfo before retrying");

        if (cmd == "undoInfo")
            return ok (out);

        if (writing)
        {
            out["ok"] = false;
            out["code"] = "AUTOMATION_WRITING";
            out["error"] = processor.presetWriteReason().toStdString();
            return reply (out, envelope);
        }
        if (pending)
        {
            out["ok"] = false;
            out["code"] = "HOST_EDIT_PENDING";
            out["error"] = "Pending host edit. Resume audio processing, read back, then retry. History unchanged.";
            return reply (out, envelope);
        }
        if (! moved)
            return fail (wantUndo ? "nothing to undo" : "nothing to redo");

        return ok (out);
    }

    // ---- writes ----
    // Compare the first observed value with the final applied value per key.
    // This includes partial successes, duplicate aliases and strict rollback.
    const auto write = [&] (const std::string& key, float target, float& out)
    {
        if (! direct) return writeControl (processor, key, target, out);
        const auto& controls = controlsOf (processor);
        const auto it = controls.find (key);
        if (it == controls.end() || ! it->second) return false;
        const float before = it->second->value();
        auto& values = direct->try_emplace (key, before, before).first->second;
        if (! writeControl (processor, key, target, out)) return false;
        values.second = out;
        return true;
    };
    if (cmd == "set")
    {
        const juce::String asked = juce::String (request.value ("name", std::string()));
        const std::string name = resolveControlName (processor, asked);
        if (name.empty())
            return fail (unknownName ("unknown control", asked,
                                      controlNameList (processor)));

        float value = 0.0f;
        if (request.count ("label"))
        {
            const juce::String label = juce::String (request["label"].get<std::string>());
            const vital::ValueDetails* d = detailsFor (name);
            if (d == nullptr || ! valueFromLabel (*d, label, value))
            {
                // The labels are the answer, so hand them over. An enum has a
                // dozen at most, and a caller that wrote "pingpong" for
                // "Ping Pong" needs to see the spelling rather than be invited
                // to guess again - a guess is what got it here.
                juce::String msg = "no such value label for " + juce::String (name)
                                     + ": " + label;
                const Json labels = d != nullptr ? enumLabels (*d) : Json();
                if (labels.is_array() && ! labels.empty())
                {
                    msg << "; the labels are: ";
                    int shown = 0;
                    for (auto& l : labels)
                    {
                        if (shown >= 10) { msg << ", ..."; break; }
                        msg << (shown ? ", " : "") << juce::String (l.get<std::string>());
                        ++shown;
                    }
                }
                else
                {
                    msg << " (it has no value labels - set it with `value`)";
                }
                return fail (msg.toStdString());
            }
        }
        else if (request.count ("value"))
        {
            const Json& v = request["value"];
            if (v.is_number())
                value = v.get<float>();
            else if (v.is_string())
            {
                // accept a number in a string, or an enum label
                const juce::String text (v.get<std::string>());
                const vital::ValueDetails* d = detailsFor (name);
                if (d != nullptr && valueFromLabel (*d, text, value))
                { }
                else if (text.containsOnly ("0123456789+-.eE"))
                    value = text.getFloatValue();
                else
                    return fail ("value must be a number or a known label");
            }
            else if (v.is_boolean())
                value = v.get<bool>() ? 1.0f : 0.0f;
            else
                return fail ("value must be a number, string or boolean");
        }
        else
            return fail ("missing 'value'");

        float applied = 0.0f;
        if (! write (name, value, applied))
            return fail ("could not write " + juce::String (name));

        Json b;
        b["name"] = name;
        b["value"] = applied;

        // The frequency, when the control names one. "81.38999" is what the
        // conversion from 900 Hz actually lands on, and it is not a number a
        // caller can check its own arithmetic against - so the reply says what
        // it means, and the round trip that would have gone back to `get` to
        // work it out does not have to happen.
        if (const vital::ValueDetails* d = detailsFor (name))
            if (const double hz = semitoneFrequencyHz (name, juce::String (d->display_units), applied);
                hz > 0.0)
                b["hz"] = hz;

        return reply (b, envelope);
    }

    if (cmd == "applyParameterPreview")
    {
        if (! processor.supportsPresetEdit())
            return fail ("guarded preset edits require a VST3 or standalone instrument", "UNSUPPORTED");
        for (auto it = request.begin(); it != request.end(); ++it)
            if (it.key() != "cmd" && it.key() != "previewId" && it.key() != "token" && it.key() != "allowStoppedAudio"
                && it.key() != "expectedInstanceId" && it.key() != "id")
                return fail ("pass the original previewId. Do not resend values.", "BAD_ARGUMENT");
        if (request.count ("allowStoppedAudio") && ! request["allowStoppedAudio"].is_boolean())
            return fail ("allowStoppedAudio must be a boolean", "BAD_ARGUMENT");
        const bool vst = processor.wrapperType == juce::AudioProcessor::wrapperType_VST3;
        const bool stoppedEdit = request.value ("allowStoppedAudio", false);
        if (stoppedEdit && ! vst)
            return fail ("the stopped edit option is for VST3 instruments only", "UNSUPPORTED");
        if (! request.count ("previewId") || ! request["previewId"].is_string()
            || request["previewId"].get_ref<const std::string&>().size() != 32)
            return fail ("expected a previewId from previewParameters", "BAD_ARGUMENT");

        const auto id = request["previewId"].get<std::string>();
        Json out {{"ok", false}, {"applied", Json::object()}, {"presetEdit", true}};

        // A paused transport may still process audio. An old block count,
        // even one newer than the preview, says nothing about delivery now.
        // Observe the existing sample clock only during this apply request.
        const bool canWait = ! juce::MessageManager::existsAndIsCurrentThread();
        const auto clock = processor.audioClockResets();
        const auto start = processor.audioSampleClock();
        // Allow one 8192-frame buffer at 44.1 kHz plus scheduling margin.
        const auto deadline = juce::Time::getMillisecondCounterHiRes() + 240.0;
        const auto observable = [&] {
            // All three reads are atomic. JUCE's suspended flag is not.
            return processor.audioPrepared() && ! processor.isNonRealtime()
                && processor.audioClockResets() == clock;
        };
        const auto progressed = [&] {
            return processor.audioSampleClock() > start && observable();
        };
        bool observe = false;
        const auto apply = [&] {
            const auto it = std::find_if (parameterPreviews.begin(), parameterPreviews.end(),
                [&] (const auto& preview) { return preview->id == id; });
            if (it == parameterPreviews.end() || juce::Time::getMillisecondCounterHiRes() >= (*it)->expires)
            {
                if (it != parameterPreviews.end()) parameterPreviews.erase (it);
                out["code"] = "PREVIEW_UNAVAILABLE";
                out["error"] = "Preview unavailable on this instance. Read back before making a new preview.";
                return;
            }

            const auto plan = *it;
            if (processor.rejectPresetDuringWrite())
            {
                parameterPreviews.erase (it);
                out["code"] = "AUTOMATION_WRITING";
                out["error"] = "Stop writing automation, then read back and make a new preview.";
                return;
            }
            std::vector<std::string> conflicts;
            const auto current = [&] {
                conflicts = plan->conflicts (processor);
                return conflicts.empty();
            };
            if (vst && ! stoppedEdit && ! progressed()
                && std::any_of (plan->changes.begin(), plan->changes.end(),
                               [] (const auto& c) { return c.before != c.target; })
                && current())
            {
                if (! observe && canWait && observable())
                    observe = true;
                else
                {
                    out["code"] = "PREVIEW_NEEDS_AUDIO";
                    out["error"] = "No new host audio observed. Nothing written. Resume audio processing and confirm "
                                   "the same preview before it expires. Do not retry or bypass automatically.";
                }
                return; // No queued write, no new lifetime, no history entry.
            }
            parameterPreviews.erase (it);
            const auto failure = conflicts.empty() ? processor.editPresetParameters (plan->changes, current) : std::string();
            if (! conflicts.empty())
            {
                out["code"] = "STALE_PREVIEW";
                out["conflicts"] = conflicts;
                out["error"] = "No controls written. Changed or pending: "
                    + Json (conflicts).dump() + ". Keep the user's edits. Read back and make a new preview.";
                return;
            }
            if (! failure.empty())
            {
                out["error"] = failure;
                return;
            }
            out["ok"] = true;
            ParameterCheck check;
            for (const auto& change : plan->changes)
            {
                out["applied"][change.name] = change.actual;
                if (change.actual != change.before)
                    check.expected.emplace (change.name, change.actual);
                else
                    out["unchanged"].push_back (change.name);
            }
            if (! check.expected.empty())
            {
                check.reset = processor.audioClockResets();
                check.samples = processor.audioSampleClock();
                out["checkId"] = check.id;
                out["checkExpiresInSeconds"] = ParameterCheck::lifetimeSeconds;
                out["readbackHint"] = "Use get with checkId alone after audio resumes and before saving. "
                                      "Check current values only. Later host input can still change them.";
                if (parameterChecks.size() >= 8) parameterChecks.erase (parameterChecks.begin());
                parameterChecks.push_back (std::move (check));
            }
        };
        const auto attempt = [&]() -> juce::String {
            const juce::ScopedTryLock reservation (patchCommandLock);
            if (! reservation.isLocked())
                return fail ("another patch edit or render is in progress; read back before retrying", "PATCH_BUSY");
            if (! onMessageThread (apply))
                return fail ("preview application not confirmed. Read back before retrying.");
            return {};
        };
        if (auto error = attempt(); error.isNotEmpty()) return error;
        if (observe)
        {
            // Only a request worker waits. No patch, message or callback lock
            // is held. The second visit must re-find and validate the plan.
            const auto cancelled = [&] { return threadShouldExit() || juce::Thread::currentThreadShouldExit(); };
            while (! cancelled() && observable() && processor.audioSampleClock() <= start
                   && juce::Time::getMillisecondCounterHiRes() < deadline)
                juce::Thread::sleep (1);
            if (cancelled()) return fail ("preview cancelled before application");
            if (auto error = attempt(); error.isNotEmpty()) return error;
        }
        return reply (out, envelope);
    }

    // A separate verb makes preview fail closed even on older servers.
    const bool preview = cmd == "previewParameters";
    if (preview && request.count ("presetEdit") && ! request["presetEdit"].is_boolean())
        return fail ("presetEdit must be a boolean");
    const bool presetEdit = cmd == "setPresetParameters" || (preview && request.value ("presetEdit", false));
    if (cmd == "setMany" || cmd == "setManyStrict" || presetEdit || preview)
    {
        if (presetEdit && ! processor.supportsPresetEdit())
            return fail ("setPresetParameters requires a VST3 or standalone instrument", "UNSUPPORTED");
        Json applied = Json::object();
        Json appliedHz = Json::object();
        Json errors = Json::array();

        // A distinct command prevents an older server silently ignoring strict mode.
        const bool strict = preview || presetEdit || cmd == "setManyStrict";
        if (strict && (! request.count ("values") || ! request["values"].is_object()
                       || request["values"].empty() || request.count ("pairs")))
            return fail (cmd + " needs a nonempty values object only");
        std::map<std::string, float> pending;
        std::set<std::string> explicitRates;
        Json proposed = Json::object(), off = Json::object();
        const auto plan = preview && presetEdit ? std::make_shared<ParameterPreview>() : nullptr;

        auto one = [&] (const juce::String& askedName, const Json& v)
        {
            const std::string name = resolveControlName (processor, askedName);
            if (name.empty())
            {
                errors.push_back (unknownName ("unknown control", askedName,
                                               controlNameList (processor)));
                return;
            }

            // A bad value is an error, not a zero. The old form was
            // `v.is_number() ? v.get<float>() : String(...).getFloatValue()`,
            // which turned null, an object, an array and a non-numeric string
            // alike into "" -> 0.0f and then wrote it. A caller sending
            // {"osc_2_level": null} silently got silence instead of a message,
            // and one malformed entry in a batch could write a 0 over a real
            // setting. Same three cases as cmd "set", so the two agree.
            float value = 0.0f;
            if (strict && v.is_object())
            {
                const auto* d = detailsFor (name);
                const auto kind = d ? parameterUnit (name, *d) : ParamUnit::none;
                double raw = 0;
                if (! parsePhysical (kind, v, raw))
                {
                    errors.push_back ("invalid physical value for " + name
                        + " (envelope: ms or s, free LFO/cutoff: hz, volume: db)");
                    return;
                }
                // The engine stores floats. Allow an endpoint's unit round trip
                // even if the double inverse differs by a fraction of one ULP.
                if (std::abs (raw) > std::numeric_limits<float>::max())
                {
                    errors.push_back ("physical value out of range: " + name);
                    return;
                }
                value = static_cast<float> (raw);
                if (kind == ParamUnit::rate) explicitRates.insert (name);
            }
            else if (v.is_number())
                value = v.get<float>();
            else if (v.is_string())
            {
                const juce::String text (v.get<std::string>());
                const vital::ValueDetails* d = detailsFor (name);
                if (d != nullptr && valueFromLabel (*d, text, value))
                { }
                else if (strict)
                {
                    errors.push_back ("use a JSON number or a known label: " + name);
                    return;
                }
                else if (text.containsOnly ("0123456789+-.eE"))
                    value = text.getFloatValue();
                else
                {
                    errors.push_back ((juce::String ("value must be a number or a known label: ")
                                       + askedName).toStdString());
                    return;
                }
            }
            else if (v.is_boolean())
                value = v.get<bool>() ? 1.0f : 0.0f;
            else
            {
                errors.push_back ((juce::String ("value must be a number, string or boolean: ")
                                   + askedName).toStdString());
                return;
            }

            if (strict)
            {
                const auto* d = detailsFor (name);
                const double raw = v.is_number() ? v.get<double>() : value;
                if (! d || ! std::isfinite (raw) || raw < d->min || raw > d->max)
                    errors.push_back ("unknown range or value out of range: " + name);
                else if (d->value_scale == vital::ValueDetails::kIndexed && raw != std::round (raw))
                    errors.push_back ("use an integer or known label: " + name);
                else if (! pending.emplace (name, value).second)
                    errors.push_back ("duplicate control: " + name);
                return;
            }
            float out = 0.0f;
            if (! write (name, value, out))
                errors.push_back ((juce::String ("could not write ") + askedName).toStdString());
            else
            {
                applied[name] = out;

                // The batch is how a whole idea is written - oscillator, filter
                // and envelope in one call - so it is the form that most often
                // carries a cutoff, and leaving the frequency out of it would
                // put the conversion back in the caller's hands exactly where
                // the prompt sends it.
                if (const vital::ValueDetails* d = detailsFor (name))
                    if (const double hz = semitoneFrequencyHz (name, juce::String (d->display_units), out);
                        hz > 0.0)
                        appliedHz[name] = hz;
            }
        };

        // A malformed pair is a per-item error too. It used to fail the whole
        // command, which is worse than it sounds: the entries before it had
        // already been written, so the caller got an error and a half-applied
        // patch. Now every item is attempted and every bad one is named.
        if (request.count ("values") && request["values"].is_object())
            for (auto it = request["values"].begin(); it != request["values"].end(); ++it)
                one (juce::String (it.key()), it.value());
        else if (request.count ("pairs") && request["pairs"].is_array())
        {
            int position = 0;
            for (auto& pair : request["pairs"])
            {
                if (! pair.is_array() || pair.size() != 2 || ! pair[0].is_string())
                    errors.push_back ("pairs[" + std::to_string (position)
                                      + "]: expected [name, value]");
                else
                    one (juce::String (pair[0].get<std::string>()), pair[1]);
                ++position;
            }
        }
        else
            return fail ("setMany needs 'values' or 'pairs'");

        if (strict && (errors.empty() || preview))
        {
            std::string failure;
            bool writing = false;
            if (! onMessageThread ([&] {
                const bool withTempo = direct && pending.count ("beats_per_minute") != 0;
                const auto bpmBefore = withTempo ? processor.uiBpm() : 0.0;
                auto& controls = controlsOf (processor);
                std::vector<ParameterChange> changes;
                for (const auto& kv : pending)
                {
                    const auto it = controls.find (kv.first);
                    if (it == controls.end() || ! it->second)
                        errors.push_back ("unavailable control: " + kv.first);
                    else
                    {
                        if (plan && processor.hostEditPending (kv.first))
                            errors.push_back ("Pending host edit for " + kv.first
                                + ". Let the host process audio and read back before editing.");
                        if (explicitRates.count (kv.first))
                        {
                            const auto key = rateSyncKey (kv.first);
                            const auto sync = controls.find (key);
                            const auto next = pending.find (key);
                            // A frequency in Hz also reads the free/synced mode.
                            if (plan && next == pending.end())
                                plan->reads.push_back ({key, 0.0f, processor.presetStamp (key)});
                            const bool free = next != pending.end() ? next->second == 0.0f
                                : sync != controls.end() && sync->second && sync->second->value() == 0.0f;
                            if (! free)
                            {
                                errors.push_back ("set " + key + "=0 in this batch to use Hz: " + kv.first);
                                continue;
                            }
                        }
                        if (plan)
                            plan->reads.push_back ({kv.first, 0, processor.presetStamp (kv.first)});
                        const float before = it->second->value();
                        if (plan)
                        {
                            plan->reads.back().before = before;
                            plan->changes.push_back ({kv.first, before, kv.second, 0});
                        }
                        if (preview)
                        {
                            Json diff {{"before", before}, {"after", kv.second}};
                            const auto kind = parameterUnit (kv.first, *detailsFor (kv.first));
                            if (kind != ParamUnit::none)
                            {
                                diff["beforePhysical"] = physicalValue (kind, before);
                                diff["afterPhysical"] = physicalValue (kind, kv.second);
                            }
                            proposed[kv.first] = diff;

                            // Advisory snapshot only. Do not add incidental switches
                            // to the edit, its conflict set or its readback targets.
                            if (before != kv.second)
                            {
                                const auto gate = previewSwitch (kv.first);
                                const auto live = controls.find (gate);
                                if (! gate.empty() && live != controls.end() && live->second)
                                {
                                    const auto planned = pending.find (gate);
                                    const auto value = planned != pending.end() ? planned->second : live->second->value();
                                    if (value == 0.0f) off[gate].push_back (kv.first);
                                }
                            }
                        }
                        else
                            changes.push_back ({kv.first, before, kv.second, 0});
                    }
                }
                if (plan && errors.empty())
                {
                    for (const auto& name : plan->conflicts (processor))
                        errors.push_back ("changed or pending during preview: " + name);
                    if (errors.empty())
                    {
                        if (parameterPreviews.size() >= ParameterPreview::maxPlans)
                            parameterPreviews.erase (parameterPreviews.begin());
                        parameterPreviews.push_back (plan);
                    }
                }
                if (preview || ! errors.empty()) return;
                if (presetEdit)
                {
                    if ((writing = processor.rejectPresetDuringWrite())) return;
                    failure = processor.editPresetParameters (changes);
                }
                else
                {
                    const bool checkClock = direct && processor.canCheckBridgeClock();
                    if (checkClock && withTempo && changes.size() == 1
                        && changes.front().before != changes.front().target)
                    {
                        const auto& c = changes.front();
                        processor.editBridgeTempo (c.before, c.target, bpmBefore, [&] {
                            failure = writeParameters (changes, write);
                            const auto observed = direct->find (c.name);
                            return failure.empty() && observed != direct->end()
                                && observed->second.first == c.before && c.actual == c.target;
                        });
                    }
                    else
                    {
                        failure = editParameters (processor, changes, write);
                        if (checkClock && failure.empty() && ! changes.empty())
                        {
                            const auto bpmAfter = withTempo ? processor.uiBpm() : 0.0;
                            const auto unchanged = [&] (const auto& c) {
                                if (! withTempo) return c.before == c.target && c.actual == c.before;
                                const auto observed = direct->find (c.name);
                                return observed != direct->end()
                                    && unchangedForClockCheck (c, observed->second.first, bpmBefore, bpmAfter);
                            };
                            if (std::all_of (changes.begin(), changes.end(), unchanged))
                                processor.noteUnchangedBridgeBatch (withTempo);
                        }
                    }
                }
                if (failure.empty())
                    for (const auto& item : changes)
                        applied[item.name] = item.actual;
            })) return fail ("strict batch did not complete; read back before retrying");
            if (writing)
                return reply (Json{{"ok", false}, {"code", "AUTOMATION_WRITING"},
                                   {"error", processor.presetWriteReason().toStdString()}}, envelope);
            if (! failure.empty()) return fail (failure);
        }

        Json b;
        b["applied"] = applied;
        if (presetEdit) b["presetEdit"] = true;
        if (! appliedHz.empty()) b["hz"] = appliedHz;
        if (preview)
        {
            b["dryRun"] = true;
            b["valid"] = errors.empty();
            b["changes"] = proposed;
            if (errors.empty() && ! off.empty())
                b["controlContext"] = {
                    {"offAfter", std::move (off)},
                    {"hint", "Explain that these modules would be off as previewed. Applying keeps the listed values, "
                             "but the changes may not be audible. Check the switches again and verify by ear. "
                             "Do not enable them automatically."}
                };
            if (plan && errors.empty())
            {
                b["previewId"] = plan->id;
                b["expiresInSeconds"] = ParameterPreview::lifetimeSeconds;
            }
        }
        if (! errors.empty()) b["errors"] = errors;
        return reply (b, envelope);
    }

    if (cmd == "reset")
    {
        const juce::String prefix = juce::String (request.value ("prefix", std::string()));
        const juce::String single = juce::String (request.value ("name", std::string()));
        int count = 0;

        // A name that does not resolve used to fall through the loop and come
        // back as `{"reset": 0}` - a successful reset of nothing, which reads
        // exactly like a successful reset.
        std::string only;
        if (single.isNotEmpty())
        {
            only = resolveControlName (processor, single);
            if (only.empty())
                return fail (unknownName ("unknown control", single,
                                          controlNameList (processor)));
        }

        for (auto& c : controlsOf (processor))
        {
            const vital::ValueDetails* d = detailsFor (c.first);
            if (d == nullptr)
                continue;
            if (single.isNotEmpty() && c.first != only)
                continue;
            if (single.isEmpty() && prefix.isNotEmpty() && ! juce::String (c.first).startsWith (prefix))
                continue;

            float out = 0.0f;
            if (write (c.first, d->default_value, out))
                ++count;
        }

        // Same rule for a prefix that matched nothing: `reset prefix=filtre_`
        // answering "done" is how a typo survives a whole mixing session.
        if (count == 0 && (single.isNotEmpty() || prefix.isNotEmpty()))
        {
            std::vector<juce::String> pool;
            const auto add = [&pool] (const juce::String& s)
            {
                if (s.isEmpty())
                    return;
                for (const auto& have : pool)
                    if (have == s)
                        return;
                pool.push_back (s);
            };

            for (auto& c : controlsOf (processor))
                if (detailsFor (c.first) != nullptr)
                    add (juce::String (c.first));

            if (single.isEmpty())
            {
                // A prefix is not a whole name, so the candidates for one are
                // the prefixes themselves: "filtre_" is two letters from
                // "filter_", and no full control name is anywhere near it.
                const std::vector<juce::String> names = pool;
                for (const auto& n : names)
                {
                    const int cut = n.indexOfChar ('_');
                    if (cut > 0)
                        add (n.substring (0, cut + 1));
                    const int cut2 = cut > 0 ? n.indexOfChar (cut + 1, '_') : -1;
                    if (cut2 > 0)
                        add (n.substring (0, cut2 + 1));
                }
            }

            return fail (unknownName ("nothing was reset - no control matches",
                                      single.isNotEmpty() ? single : prefix, pool));
        }

        Json b;
        b["reset"] = count;
        // Neither a name nor a prefix means "every control", which is a much
        // bigger thing than a caller who forgot an argument usually intends.
        // The behaviour is unchanged - the reply now says which scope it was,
        // so a reset of sixteen controls and a reset of the whole patch do not
        // look the same in a transcript.
        if (prefix.isEmpty() && single.isEmpty())
            b["scope"] = "all";
        return reply (b, envelope);
    }

    return {};
}
