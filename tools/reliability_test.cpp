#include "PluginProcessor.h"
#include "ControlServer.h"
#include "Audio/RollPhrase.h"
#include <cstdio>
#include <cstring>
#include <limits>
#include <thread>
#include "ControlServerInternal.h"
#include "BridgeWaveEdit.h"
#include "BridgeLfoEdit.h"
#include "BridgeParameterEdit.h"
#include "line_generator.h"
#include "FxpVitalConverter.h"
#include "Audio/WaveFrameEdit.h"

#include "Audio/AudioAnalyzer.h"
#include "Audio/PhraseLevels.h"
#include "sample_source.h"
#include "sound_engine.h"
#include "modulation_connection_processor.h"
#include "SamplePreview.h"
#include "usermod/wasm_module_chain.h"
#include "synth_oscillator.h"
#include "fourier_transform.h"

template<int Width>
struct TestGroup
{
    static constexpr int kSize = Width;
    float values[Width];
    void set (int i, float v) { values[i] = v; }
    float operator[] (int i) const { return values[i]; }
};

template<class Group>
bool harmonicTailTest()
{
    for (int last = 0; last < vital::WaveFrame::kWaveformSize / 2; ++last)
    {
        Group group;
        const int width = (int) Group::kSize;
        const int start = (2 * last / width) * width;
        for (int i = 0; i < width; ++i) group.set (i, (float) (i + 1));
        vital::clearHarmonicTail (group, last);
        for (int i = 0; i < width; ++i)
            if (group[i] != ((start + i) / 2 <= last ? (float) (i + 1) : 0.0f)) return false;
    }
    return true;
}

#define CHECK(x) do { if (!(x)) { std::fprintf (stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

int main()
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    {
        using namespace errasynth_control;
        const ParameterChange tempo { "beats_per_minute", 2.f, 2.f, 2.f };
        CHECK (unchangedForClockCheck (tempo, 2.f, 120., 120.));
        CHECK (! unchangedForClockCheck (tempo, 2.f, 0., 0.));
        CHECK (! unchangedForClockCheck (tempo, 2.f, 120., std::numeric_limits<double>::quiet_NaN()));
        CHECK (! unchangedForClockCheck (tempo, 2.f, 126., 126.));
        CHECK (! unchangedForClockCheck (tempo, 2.f, 120., 126.));
        CHECK (! unchangedForClockCheck (tempo, 2.f, 126., 120.));
        CHECK (! unchangedForClockCheck (tempo, 1.75f, 120., 120.));
        // The host restored 120 before readback, but 105 was explicitly requested.
        CHECK (! unchangedForClockCheck ({tempo.name, 2.f, 1.75f, 2.f}, 2.f, 120., 120.));
        CHECK (! unchangedForClockCheck ({tempo.name, 1.75f, 2.f, 2.f}, 1.75f, 120., 120.));
        CHECK (! unchangedForClockCheck ({tempo.name, 2.f, 2.f, 1.75f}, 2.f, 120., 120.));
        CHECK (unchangedForClockCheck ({"filter_1_cutoff", 99.f, 99.f, 99.f}, 99.f, 0., 0.));
        CHECK (! unchangedForClockCheck ({"filter_1_cutoff", 99.f, 99.f, 99.f}, 40.f, 120., 120.));
        CHECK (! unchangedForClockCheck ({"filter_1_cutoff", 99.f, 63.f, 63.f}, 99.f, 120., 120.));
        std::puts ("PASS strict batch distinguishes a repeated host tempo from real and intervening edits");
    }
    {
        // Reproduce a host tempo drift without a DAW. The control and saved
        // history agreed at 126; a later block updated only the engine to 120.
        struct TempoHead final : juce::AudioPlayHead
        {
            double bpm = 126;
            std::function<void()> onPosition;
            juce::Optional<PositionInfo> getPosition() const override
            {
                if (onPosition) onPosition();
                PositionInfo pos;
                pos.setBpm (bpm);
                pos.setIsPlaying (false);
                return pos;
            }
        } head;
        using P = juce::AudioProcessor;
        P::setTypeOfNextNewPlugin (P::wrapperType_VST3);
        auto p = std::make_unique<ErraSynthAudioProcessor>();
        P::setTypeOfNextNewPlugin (P::wrapperType_Undefined);
        p->setPlayHead (&head);
        p->setRateAndBufferSizeDetails (48000, 128);
        p->prepareToPlay (48000, 128);
        const auto value = [&] (const char* key) { return p->engine().getControls().at (key)->value(); };
        const auto settle = [] { juce::MessageManager::getInstance()->runDispatchLoopUntil (300); };
        const auto tick = [&] {
            juce::AudioBuffer<float> audio (2, 128);
            juce::MidiBuffer midi;
            audio.clear();
            p->processBlock (audio, midi);
        };
        const char* x = "filter_1_cutoff";
        const char* tempo = "beats_per_minute";
        tick();
        CHECK (p->setControlValue (x, 99));
        settle();
        CHECK (p->setControlValue (x, 63));
        settle();
        CHECK (p->undo());
        settle();
        tick();
        CHECK (value (x) == 99 && p->canRedo() && value (tempo) == 2.1f);
        const auto pos = p->undoPosition();
        head.bpm = 120;
        tick();
        CHECK (value (tempo) == 2 && p->undoPosition() == pos);
        std::vector<errasynth_control::ParameterChange> changes {{tempo, 2, 2.1f, 0}};
        int calls = 0;
        p->editBridgeTempo (2, 2.1f, 120, [&] {
            ++calls;
            return errasynth_control::writeParameters (changes, [&] (const auto& name, float v, float& actual) {
                return errasynth_control::writeControl (*p, name, v, actual);
            }).empty();
        });
        CHECK (calls == 1 && changes.front().actual == 2.1f);
        CHECK (! p->canRedo() && p->undoPosition() == pos + 1);
        settle();
        CHECK (p->undoPosition() == pos + 1 && p->undo());
        CHECK (value (x) == 99 && value (tempo) == 2 && p->undoPosition() == pos);
        settle();
        CHECK (p->redo() && value (x) == 99 && value (tempo) == 2.1f);
        tick();
        CHECK (value (x) == 99 && value (tempo) == 2);
        settle();
        CHECK (p->undo() && value (x) == 99);
        settle();
        CHECK (p->canRedo() && p->undoPosition() == pos);
        // The engine really read 105 before the next block took over. The
        // previous redo must not return after the clock put 120 back.
        float readBack = 0;
        p->editBridgeTempo (2, 1.75f, 120, [&] {
            ++calls;
            if (! errasynth_control::writeControl (*p, tempo, 1.75f, readBack)) return false;
            tick();
            return readBack == 1.75f;
        });
        CHECK (calls == 2 && readBack == 1.75f && value (tempo) == 2.f);
        CHECK (! p->canRedo() && p->undoPosition() == pos + 1);
        settle();
        CHECK (p->undo() && value (x) == 99 && value (tempo) == 2.f);
        settle();
        CHECK (p->redo() && value (x) == 99 && value (tempo) == 1.75f);
        settle();
        CHECK (p->undo());
        settle();
        CHECK (value (tempo) == 2 && p->canRedo() && p->undoPosition() == pos);
        // Begin the block before the write. Release just the mock playhead
        // after the readback. No test hook or wait in the plugin itself.
        juce::WaitableEvent querying, complete;
        bool signalled = false;
        head.onPosition = [&] {
            querying.signal();
            signalled = complete.wait (3000);
        };
        std::thread processing ([&] {
            const juce::ScopedLock lock (p->getCallbackLock());
            tick();
        });
        const bool started = querying.wait (3000);
        const auto inFlight = p->audioSampleClock();
        p->editBridgeTempo (2, 1.5f, 120, [&] {
            ++calls;
            const bool ok = errasynth_control::writeControl (*p, tempo, 1.5f, readBack);
            complete.signal();
            processing.join();
            return ok && readBack == 1.5f;
        });
        head.onPosition = {};
        CHECK (started && signalled && calls == 3 && readBack == 1.5f);
        CHECK (value (tempo) == 2 && inFlight == p->audioSampleClock());
        settle();
        CHECK (! p->canRedo() && p->undoPosition() == pos + 1);
        CHECK (p->undo() && value (x) == 99 && value (tempo) == 2);
        settle();
        CHECK (p->redo() && value (x) == 99 && value (tempo) == 1.5f);
        std::puts ("PASS an in-flight host clock cannot restore the earlier redo branch");
        settle();
        head.bpm = 126;
        tick();
        CHECK (p->setControlValue (x, 71));
        settle();
        const auto ordinary = p->undoPosition();
        CHECK (! p->canRedo() && value (x) == 71 && value (tempo) == 2.1f);
        head.bpm = 120;
        tick();
        changes = {{tempo, 2, 2, 0}};
        CHECK (errasynth_control::editParameters (*p, changes, [&] (const auto& name, float v, float& actual) {
            return errasynth_control::writeControl (*p, name, v, actual);
        }).empty());
        CHECK (errasynth_control::unchangedForClockCheck (changes.front(), 2, 120, 120));
        p->noteUnchangedBridgeBatch (true);
        settle();
        CHECK (p->undoPosition() == ordinary && ! p->canRedo() && value (x) == 71);
        CHECK (p->undo() && value (x) == 99);
        std::puts ("PASS a repeated host tempo adds no fake step after an ordinary cutoff edit");
        settle();
        // Fail before touching a control. The attempted writer runs just
        // once and the previous redo is still reachable.
        p->editBridgeTempo (value (tempo), 2.3f, 120, [&] { ++calls; return false; });
        settle();
        CHECK (calls == 4 && p->canRedo() && p->undoPosition() == ordinary - 1);
        CHECK (p->redo() && value (x) == 71);
        std::puts ("PASS rejected tempo transaction does not claim a write or consume redo");
        settle();
        head.bpm = 126;
        tick();
        changes = {{x, 71, 85, 0}};
        CHECK (p->editPresetParameters (changes).empty() && value (x) == 85);
        settle();
        const auto targeted = p->undoPosition();
        head.bpm = 120;
        tick();
        p->editBridgeTempo (2, 2.1f, 120, [&] {
            ++calls;
            return errasynth_control::writeControl (*p, tempo, 2.1f, readBack) && readBack == 2.1f;
        });
        settle();
        CHECK (calls == 5 && value (x) == 85 && value (tempo) == 2.1f);
        CHECK (p->undoPosition() == targeted + 1 && ! p->canRedo());
        CHECK (p->undo() && value (x) == 85 && value (tempo) == 2);
        settle();
        CHECK (p->undo() && value (x) == 71 && value (tempo) == 2);
        CHECK (p->redo() && value (x) == 85 && value (tempo) == 2);
        CHECK (p->redo() && value (x) == 85 && value (tempo) == 2.1f);
        std::puts ("PASS a subsequent tempo gesture keeps the preceding targeted preset edit separate");
        settle();
        // The user takes over the previous AI lane at the same value and
        // automates an unrelated filter. Neither lane belongs to the clock.
        const char* y = "filter_2_cutoff";
        p->engine().hostInputs.repeatedHostPoint (p->findBridge (x)->getParameterIndex());
        p->parameterChanged (y, 40);
        CHECK (value (x) == 85 && value (y) == 40);
        std::vector<std::string> kept;
        CHECK (p->undo (&kept) && kept.empty() && value (x) == 85 && value (y) == 40 && value (tempo) == 2);
        settle();
        CHECK (p->undo (&kept) && kept.size() == 1 && kept.front() == x);
        CHECK (value (x) == 85 && value (y) == 40 && value (tempo) == 2);
        kept.clear();
        CHECK (p->redo (&kept) && kept.size() == 1 && kept.front() == x);
        kept.clear();
        CHECK (p->redo (&kept) && kept.empty());
        CHECK (value (x) == 85 && value (y) == 40 && value (tempo) == 2.1f);
        std::puts ("PASS tempo undo keeps later host automation and same-value ownership of an AI edit");
        p->setPlayHead (nullptr);
        p->releaseResources();
        std::puts ("PASS strict speed-only return never undoes the preceding cutoff");
    }
    {
        // PROJECT timing must match the roll, including swing, wheel points,
        // the unplayed end of a bar and the explicitly requested release tail.
        using namespace erra_analysis;
        errasynth::NotePattern p;
        p.length = 384;
        p.swing = .5f;
        p.count = 1;
        p.notes[0] = {24, 64, .75f, 24};
        CHECK (p.wheel.add (0, 0) && p.wheel.add (960, 127));
        PhrasePlan plan;
        RollPhrase roll;
        auto prepare = [&] (PhraseJson spec) { return roll.prepare (plan, spec, 48000, 2, &p, 120, nullptr); };
        const PhraseJson project {{"source", "project"}, {"tailSeconds", .5}};
        CHECK (! prepare (PhraseJson::object()).empty());
        CHECK (! prepare ({{"source", "demo"}}).empty());
        CHECK (! prepare ({{"source", "project"}, {"notes", PhraseJson::array()}}).empty());
        CHECK (prepare (project).empty());
        CHECK (plan.frames == 120000 && plan.lastOff == 13500 && plan.firstNote == 64 && plan.firstVelocity == 95);
        CHECK (roll.events.size() == 4 && roll.events[0].status == 176 && roll.events[1].frame == 7500
               && roll.events[2].frame == 13500 && roll.events[3].frame == 24000 && roll.events[3].value == 127);
        CHECK (roll.report.at ("cc1") == 2 && roll.report.at ("swingTicks") == 6);
        p.notes[1] = p.notes[0];
        p.count = 2;
        CHECK (! prepare (project).empty());
        p.count = 1;
        CHECK (prepare (project).empty() && roll.events.size() == 4);
        std::puts ("PASS PROJECT isolated performance: swing, CC1, velocity, rest, tail, invalid input and reuse");
    }
    {
        using P = juce::AudioProcessor;
        using Json = nlohmann::json;
        P::setTypeOfNextNewPlugin (P::wrapperType_VST3);
        auto p = std::make_unique<ErraSynthAudioProcessor>();
        P::setTypeOfNextNewPlugin (P::wrapperType_Undefined);
        p->setRateAndBufferSizeDetails (48000, 128);
        p->prepareToPlay (48000, 128);
        ControlServer server (*p);
        const auto send = [&] (const Json& request) {
            return Json::parse (server.dispatchLocal (juce::String (request.dump())).toStdString());
        };
        const std::string x = "filter_1_cutoff", y = "filter_2_cutoff";
        const auto read = [&] (const std::string& key) { return p->engine().getControls().at (key)->value(); };
        const auto oldX = read (x), oldY = read (y);
        const Json preview {{"cmd", "previewParameters"}, {"presetEdit", true}, {"values", {{x, 63}, {y, 85}}}};
        CHECK (send ({{"cmd", "set"}, {"name", x}, {"value", 44}, {"dryRun", true}}).at ("code") == "BAD_ARGUMENT");
        CHECK (send ({{"cmd", "reset"}, {"name", y}, {"audition", {}}}).at ("code") == "BAD_ARGUMENT");
        CHECK (send ({{"cmd", "setManyStrict"}, {"values", {{x, 44}}}, {"presetEdit", true}}).at ("code") == "BAD_ARGUMENT");
        const auto first = send (preview);
        CHECK (first.at ("valid") && first.at ("applied").empty() && first.at ("expiresInSeconds") == 300);
        CHECK (read (x) == oldX && read (y) == oldY);
        Json apply {{"cmd", "applyParameterPreview"}, {"previewId", first.at ("previewId")}};
        CHECK (send ({{"cmd", "applyParameterPreview"}, {"previewId", first.at ("previewId")}, {"values", {{x, 42}}}}).at ("code") == "BAD_ARGUMENT");
        CHECK (p->setControlValue (x, 40));
        const auto stale = send (apply);
        CHECK (stale.at ("code") == "STALE_PREVIEW" && stale.at ("applied").empty());
        CHECK (read (x) == 40 && read (y) == oldY);
        CHECK (send (apply).at ("code") == "PREVIEW_UNAVAILABLE");
        apply["previewId"] = send (preview).at ("previewId");
        const auto beforeDepth = p->undoDepth(), beforePosition = p->undoPosition();
        const auto beforeEpoch = p->previewEditEpoch();
        CHECK (send ({{"cmd", "set"}, {"name", x}, {"value", 42}, {"allowStoppedAudio", true}}).at ("code") == "BAD_ARGUMENT");
        auto invalid = apply;
        invalid["allowStoppedAudio"] = "true";
        CHECK (send (invalid).at ("code") == "BAD_ARGUMENT");
        const auto hold = send (apply);
        CHECK (hold.at ("code") == "PREVIEW_NEEDS_AUDIO" && ! hold.at ("ok")
               && hold.at ("applied").empty() && ! hold.count ("checkId"));
        apply["allowStoppedAudio"] = false;
        CHECK (send (apply) == hold && read (x) == 40 && read (y) == oldY);
        CHECK (beforeDepth == p->undoDepth() && beforePosition == p->undoPosition() && beforeEpoch == p->previewEditEpoch());
        const auto same = send ({{"cmd", "previewParameters"}, {"presetEdit", true}, {"values", {{x, 40}}}});
        const auto noop = send ({{"cmd", "applyParameterPreview"}, {"previewId", same.at ("previewId")}});
        CHECK (noop.at ("ok") && ! noop.count ("checkId") && noop.at ("unchanged") == Json::array ({x}));
        CHECK (beforeDepth == p->undoDepth() && beforePosition == p->undoPosition());
        apply["allowStoppedAudio"] = true;
        const auto receipt = send (apply);
        CHECK (receipt.at ("ok") == true && read (x) == 63 && read (y) == 85);
        std::puts ("PASS preview audio: nonblocking UI, no writes or history while held, same plan on explicit stopped edit");
        CHECK (send (apply).at ("code") == "PREVIEW_UNAVAILABLE");
        CHECK (stale.count ("checkId") == 0 && receipt.at ("checkExpiresInSeconds") == 300);
        const Json verify {{"cmd", "get"}, {"checkId", receipt.at ("checkId")}};
        CHECK (send ({{"cmd", "get"}, {"checkId", apply.at ("previewId")}}).at ("code") == "CHECK_UNAVAILABLE");
        CHECK (send ({{"cmd", "get"}, {"checkId", verify.at ("checkId")}, {"name", x}}).at ("code") == "BAD_ARGUMENT");
        const auto depth = p->undoDepth(), position = p->undoPosition();
        const auto epoch = p->previewEditEpoch();
        CHECK (send (verify).at ("state") == "awaiting_audio");
        juce::AudioBuffer<float> block (2, 128);
        juce::MidiBuffer midi;
        const auto advance = [&] { block.clear(); p->processBlock (block, midi); };
        advance();
        const auto match = send (verify);
        CHECK (match.at ("state") == "matches_now" && match.at ("differences").empty());
        CHECK (match == send (verify));
        auto& input = p->engine().hostInputs;
        input.sent (p->findBridge (x)->getParameterIndex());
        const auto pending = send (verify);
        CHECK (pending.at ("state") == "pending" && pending.at ("pending") == Json::array ({x}));
        input.endInput (input.beginInput());
        CHECK (send (verify) == match);
        CHECK (depth == p->undoDepth() && position == p->undoPosition() && epoch == p->previewEditEpoch());
        CHECK (p->undo() && read (x) == 40 && read (y) == oldY);
        const auto changed = send (verify);
        CHECK (changed.at ("state") == "changed" && changed.at ("differences").at (x).at ("expected") == 63);
        CHECK (changed.at ("differences").at (x).at ("current") == 40 && read (x) == 40 && read (y) == oldY);
        std::puts ("PASS guarded preview: no eager writes, no replacement payload, conflict rollback, one use and grouped undo");
        std::puts ("PASS read-only receipt: separate ID, stopped audio, repeat, pending host input and changed values after undo");

        const std::string gate = "filter_2_on";
        const auto gateBefore = read (gate);
        const auto inspect = [&] (const Json& values) {
            return send ({{"cmd", "previewParameters"}, {"presetEdit", true}, {"values", values}});
        };
        const auto contextPosition = p->undoPosition();
        const auto off = inspect ({{gate, 0}, {y, 85}});
        CHECK (off.at ("valid") && off.at ("applied").empty());
        CHECK (off.at ("controlContext").at ("offAfter").at (gate) == Json::array ({y}));
        CHECK (inspect ({{gate, 1}, {y, 85}}).count ("controlContext") == 0);
        CHECK (inspect ({{gate, 0}, {y, oldY}}).count ("controlContext") == 0);
        CHECK (inspect ({{gate, 0}, {y, 85}, {"not_a_control", 1}}).count ("controlContext") == 0);
        const auto implicitGate = inspect ({{y, 85}});
        CHECK (implicitGate.at ("changes").size() == 1 && implicitGate.at ("changes").count (y) == 1);
        CHECK ((implicitGate.count ("controlContext") != 0) == (gateBefore == 0));
        CHECK (p->undoPosition() == contextPosition && read (gate) == gateBefore && read (y) == oldY);
        std::puts ("PASS preview of disabled controls: planned switch, no implicit changes, no-op and invalid batch");
    }
    {
        struct Watch final : juce::AudioProcessorListener
        {
            int points = 0, dirty = 0, programs = 0;
            void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override { ++points; }
            void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails& d) override
            {
                dirty += d.nonParameterStateChanged;
                programs += d.programChanged;
            }
        } watch;
        using P = juce::AudioProcessor;
        auto make = [] {
            P::setTypeOfNextNewPlugin (P::wrapperType_VST3);
            auto p = std::make_unique<ErraSynthAudioProcessor>();
            P::setTypeOfNextNewPlugin (P::wrapperType_Undefined);
            p->setRateAndBufferSizeDetails (48000, 128);
            p->prepareToPlay (48000, 128);
            return p;
        };
        auto a = make(), b = make();
        const std::string x = "filter_1_cutoff", y = "filter_2_cutoff";
        a->addListener (&watch);
        const auto read = [&] (const std::string& name) { return a->engine().getControls().at (name)->value(); };
        const auto before = read (x), oldY = read (y);
        auto& input = a->engine().hostInputs;
        const auto index = a->findBridge (x)->getParameterIndex();
        // Mark the same ticket as a successful VST3 performEdit, on the
        // message thread. The native host suite exercises the actual callback.
        CHECK (before != 63 && a->setControlValue (x, 63));
        input.sent (index);
        const auto epoch = a->previewEditEpoch();
        const auto depth = a->undoDepth(), position = a->undoPosition();
        CHECK (! a->undoFromEditor() && a->historyHostPending() && a->historyNotice().isNotEmpty());
        CHECK (read (x) == 63 && read (y) == oldY && a->previewEditEpoch() == epoch);
        CHECK (a->undoDepth() == depth && a->undoPosition() == position);
        CHECK (! watch.dirty && ! watch.programs && ! watch.points);
        juce::MessageManager::getInstance()->runDispatchLoopUntil (320);
        const auto stableDepth = a->undoDepth(), stablePosition = a->undoPosition();
        const auto points = watch.points, dirty = watch.dirty;
        juce::MemoryBlock left, right;
        a->getStateInformation (left);
        CHECK (! a->undo() && ! a->undoFromEditor());
        a->getStateInformation (right);
        CHECK (left == right && a->undoDepth() == stableDepth && a->undoPosition() == stablePosition);
        CHECK (watch.points == points && watch.dirty == dirty && ! watch.programs && a->previewEditEpoch() == epoch);
        CHECK (b->setControlValue (x, 77) && b->undoFromEditor() && ! b->historyHostPending());
        CHECK (read (x) == 63 && a->setControlValue (y, 70));
        juce::MessageManager::getInstance()->runDispatchLoopUntil (300);
        CHECK (a->undoFromEditor() && read (x) == 63 && read (y) == oldY);
        CHECK (! a->undoFromEditor() && read (x) == 63);
        input.endInput (input.beginInput());
        CHECK (a->undoFromEditor() && read (x) == before && ! a->historyHostPending());
        CHECK (a->redo() && read (x) == 63 && read (y) == oldY);
        a->removeListener (&watch);
        std::printf ("PASS pending history: unsettled and settled, saved bytes %zu, notifications, second instance, Y-only snapshot, retry\n", left.getSize());
    }
    {
        struct Watch final : juce::AudioProcessorListener
        {
            int points = 0, dirty = 0, programs = 0;
            void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override { ++points; }
            void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails& d) override
            {
                dirty += d.nonParameterStateChanged;
                programs += d.programChanged;
            }
        } watch;
        using P = juce::AudioProcessor;
        P::setTypeOfNextNewPlugin (P::wrapperType_VST3);
        auto p = std::make_unique<ErraSynthAudioProcessor>();
        P::setTypeOfNextNewPlugin (P::wrapperType_Undefined);
        p->setRateAndBufferSizeDetails (48000, 128);
        p->prepareToPlay (48000, 128);
        CHECK (p->supportsPresetEdit());
        auto read = [&] (const std::string& key) { return p->engine().getControls().at (key)->value(); };
        std::vector<errasynth_control::ParameterChange> edits;
        for (const auto* key : { "filter_1_cutoff", "mod_wheel", "pitch_wheel" })
            edits.push_back ({key, read (key), edits.empty() ? 63.f : .5f, 0});
        p->addListener (&watch);
        p->beginUndoGesture();
        CHECK (! p->editPresetParameters (edits).empty());
        for (const auto& e : edits) CHECK (read (e.name) == e.before);
        p->endUndoGesture();
        CHECK (p->editPresetParameters (edits).empty());
        for (const auto& e : edits) CHECK (read (e.name) == e.target && e.actual == e.target);
        auto repeated = edits;
        for (auto& e : repeated) e.before = e.target;
        const auto position = p->undoPosition();
        CHECK (p->editPresetParameters (repeated).empty() && p->undoPosition() == position);
        CHECK (watch.dirty == 1 && p->undo());
        juce::MessageManager::getInstance()->runDispatchLoopUntil (25);
        juce::AudioBuffer<float> buffer (2, 128);
        juce::MidiBuffer midi;
        buffer.clear();
        p->processBlock (buffer, midi);
        for (const auto& e : edits) CHECK (read (e.name) == e.before);
        CHECK (p->redo());
        juce::MessageManager::getInstance()->runDispatchLoopUntil (25);
        p->processBlock (buffer, midi);
        for (const auto& e : edits) CHECK (read (e.name) == e.target);
        CHECK (watch.points == 0 && watch.programs == 0 && watch.dirty == 3);
        // A later host edit to another control must survive both directions.
        const std::string y = "filter_2_cutoff";
        auto* other = p->findBridge (y);
        CHECK (other);
        other->setValue (other->convertToPluginValue (40.f));
        CHECK (read (y) == 40.f);
        CHECK (p->undo() && read (y) == 40.f && read (edits[0].name) == edits[0].before);
        CHECK (p->redo() && read (y) == 40.f && read (edits[0].name) == 63.f);
        auto* same = p->findBridge (edits[0].name);
        auto* wheel = p->findBridge ("mod_wheel");
        CHECK (same && wheel);
        same->setValue (same->convertToPluginValue (63.f));
        wheel->setValue (wheel->convertToPluginValue (.25f));
        std::vector<std::string> preserved;
        CHECK (p->undo (&preserved));
        CHECK (preserved.size() == 2 && preserved[0] == "filter_1_cutoff" && preserved[1] == "mod_wheel");
        CHECK (read ("pitch_wheel") == edits.back().before && read ("mod_wheel") == .25f
               && read ("filter_1_cutoff") == 63.f && read (y) == 40.f);
        CHECK (p->redoFromEditor() && read ("mod_wheel") == .25f && read ("pitch_wheel") == .5f);
        CHECK (p->undoFromEditor() && read ("mod_wheel") == .25f && read ("pitch_wheel") == edits.back().before);
        CHECK (p->redo() && read ("pitch_wheel") == .5f);
        CHECK (watch.points == 0 && watch.programs == 0);
        // The host has moved since the last history entry. Writing the old
        // snapshot value again must still create an undoable transition.
        same->setValue (same->convertToPluginValue (43.f));
        std::vector<errasynth_control::ParameterChange> back {{ "filter_1_cutoff", 43.f, 63.f, 0 }};
        const int prior = p->undoPosition();
        CHECK (p->editPresetParameters (back).empty() && p->undoPosition() == prior + 1);
        CHECK (p->undo() && read ("filter_1_cutoff") == 43.f);
        CHECK (p->redo() && read ("filter_1_cutoff") == 63.f);
        // The VST3 wrapper drops value notifications for equal inputs. Such a
        // point still belongs to the host, including in a zero-sample flush.
        auto& inputs = erra::hostInputsFor (*p);
        inputs.repeatedHostPoint (same->getParameterIndex());
        preserved.clear();
        CHECK (p->undo (&preserved) && preserved.size() == 1
               && preserved.front() == "filter_1_cutoff" && read ("filter_1_cutoff") == 63.f);
        CHECK (p->redo() && read ("filter_1_cutoff") == 63.f);
        std::vector<errasynth_control::ParameterChange> pair {{ "filter_1_cutoff", 63.f, 52.f, 0 },
                                                               { "mod_wheel", .25f, .75f, 0 }};
        CHECK (p->editPresetParameters (pair).empty());
        inputs.repeatedHostPoint (wheel->getParameterIndex());
        preserved.clear();
        CHECK (p->undo (&preserved) && preserved.size() == 1 && preserved.front() == "mod_wheel");
        CHECK (read ("filter_1_cutoff") == 63.f && read ("mod_wheel") == .75f);
        CHECK (watch.points == 0 && watch.programs == 0);
        // A gesture sent during this block can still be queued in the host.
        // Refuse the entire batch until a later input pass. No wall-clock timeout.
        auto pass = inputs.beginInput();
        inputs.sent (wheel->getParameterIndex());
        inputs.endInput (pass);
        CHECK (p->hostEditPending ("mod_wheel") && ! p->hostEditPending ("filter_1_cutoff"));
        const auto leftAt = p->undoPosition();
        pair[1].before = .75f;
        pair[1].target = .35f;
        CHECK (! p->editPresetParameters (pair).empty() && p->undoPosition() == leftAt);
        CHECK (read ("filter_1_cutoff") == 63.f && read ("mod_wheel") == .75f);
        inputs.endInput (inputs.beginInput());
        CHECK (! p->hostEditPending ("mod_wheel") && p->editPresetParameters (pair).empty());
        CHECK (p->undo() && read ("filter_1_cutoff") == 63.f && read ("mod_wheel") == .75f);
        std::puts ("PASS pending controller edit rejects whole batch until the next host input pass");
        std::puts ("PASS equal VST3 input owns only its lane without emitting an automation point");
        std::puts ("PASS targeted preset history preserves new host values, matching points and alternate lanes");
        CHECK (p->setControlValue ("filter_1_cutoff", 87.f));
        juce::MessageManager::getInstance()->runDispatchLoopUntil (25);
        CHECK (watch.points == 1);
        p->removeListener (&watch);
        p->releaseResources();
        std::puts ("PASS VST3 preset edit, undo and redo without automation, ordinary write still delivered");
    }
    {
        // Issue #2. Keep five identical instruments alive, including their
        // empty racks. An unregistered rack used to copy only the first half
        // of every 2x block, then bypass the decimator.
        constexpr int rate = 44100, block = 1024;
        std::array<std::unique_ptr<ErraSynthAudioProcessor>, 5> instruments;
        juce::MemoryBlock preset;
        for (auto& instrument : instruments)
        {
            instrument = std::make_unique<ErraSynthAudioProcessor>();
            auto& p = *instrument;
            p.setNonRealtime (true);
            p.setRateAndBufferSizeDetails (rate, block);
            p.prepareToPlay (rate, block);
            if (! preset.getSize())
            {
                CHECK (p.setControlValue ("oversampling", 1.f));
                CHECK (p.setControlValue ("filter_1_on", 1.f));
                CHECK (p.setControlValue ("filter_1_cutoff", 70.f));
                CHECK (p.setControlValue ("filter_1_resonance", .1f));
                CHECK (p.setControlValue ("osc_1_random_phase", 0.f));
                p.getStateInformation (preset);
                CHECK (preset.getSize() > 0);
            }
            p.setStateInformation (preset.getData(), (int) preset.getSize());
        }

        for (auto& instrument : instruments)
        {
            juce::AudioBuffer<float> audio (2, block);
            juce::MidiBuffer midi;
            midi.addEvent (juce::MidiMessage::noteOn (1, 57, (juce::uint8) 51), 0);
            double boundary = 0., inside = 0.;
            float previous = 0.f;
            for (int n = 0; n < 64; ++n)
            {
                audio.clear();
                instrument->processBlock (audio, midi);
                midi.clear();
                for (int i = 0; i < block; ++i)
                {
                    const float x = audio.getSample (0, i);
                    if (n >= 20)
                        (i % 128 == 0 ? boundary : inside) += std::abs (x - previous);
                    previous = x;
                }
            }
            CHECK (inside > 0.01 && boundary * 127 < 2.0 * inside);
            auto* rack = vital::findUserModuleRack (instrument->engine().getEngine());
            CHECK (rack && rack->getSampleRate() == 2 * rate && rack->getOversampleAmount() == 2);
            instrument->releaseResources();
        }
        std::puts ("PASS five simultaneous 2x instruments keep rack clocks and continuous 128-frame boundaries");
    }
    CHECK (harmonicTailTest<TestGroup<4>>());
    CHECK (harmonicTailTest<TestGroup<8>>());
    CHECK (harmonicTailTest<vital::poly_float>());
    std::puts ("PASS harmonic cutoff 0..1023, real and imaginary lanes, widths 4/8 and native SIMD");
    {
        for (int frames : { 1, 64, 128, 129, 250, 256, 511, 1024, 4097 })
        {
            juce::MidiBuffer input;
            for (int at : { -1, 0, 1, 127, 128, 129, 255, 256, frames - 1, frames, frames + 1 })
            {
                input.addEvent (juce::MidiMessage::noteOff (1, 60), at);
                input.addEvent (juce::MidiMessage::noteOn (1, 60, 0.8f), at);
            }
            for (int i = 0; i < 2048; ++i)
                input.addEvent (juce::MidiMessage::controllerEvent (1, 7, i % 128), i * frames / 2048);
            errasynth::MidiChunkCursor cursor (input);
            for (int start = 0; start < frames; start += 128)
            {
                const int size = std::min (128, frames - start);
                std::vector<std::pair<const juce::uint8*, int>> reference, actual;
                for (auto e : input)
                    if (e.samplePosition >= start && e.samplePosition < start + size)
                        reference.emplace_back (e.data, e.samplePosition - start);
                cursor.dispatch (start, size, [&] (auto e, int pos) { actual.emplace_back (e.data, pos); });
                CHECK (reference == actual);
            }
        }
        std::puts ("PASS single-pass MIDI matches full scans at boundaries and simultaneous events");
    }
    {
        errasynth::CallbackMeter meter;
        { errasynth::CallbackMeter::Block off (meter, 48, 48000); }
        CHECK (! meter.read().enabled && meter.read().count == 0);
        const auto firstEpoch = meter.start();
        { errasynth::CallbackMeter::Block empty (meter, 0, 48000); }
        CHECK (meter.read().count == 0);
        // Exact budget is not an overrun.
        meter.record (firstEpoch, 48, 48000, 1000000, 4, 27, false);
        meter.record (firstEpoch, 96, 48000, 2500000, 8, 54, true);
        auto r = meter.read();
        CHECK (r.count == 2 && r.budgetNs == 3000000 && r.elapsedNs == 3500000);
        CHECK (r.over == 1 && r.p50 == 100 && r.p99 == 125 && r.peakVoices == 8);
        CHECK (r.growths == 1 && r.maxMidiBytes == 54);
        { errasynth::CallbackMeter::Block pending (meter, 64, 44100); meter.stop(); }
        CHECK (! meter.read().enabled && meter.read().count == 2);
        const auto nextEpoch = meter.start();
        CHECK (meter.start (true) == 0);
        meter.stop (firstEpoch);
        CHECK (meter.read().enabled && meter.read().epoch == nextEpoch);
        CHECK (meter.read().count == 0);
        std::atomic<bool> done { false };
        std::thread producer ([&] {
            for (int i = 0; i < 50000; ++i)
                meter.record (nextEpoch, 48, 48000, 250000, 3, 0, false);
            done.store (true);
        });
        bool valid = true;
        while (! done.load())
        {
            auto snap = meter.read();
            valid &= snap.elapsedNs == snap.count * 250000 && snap.over == 0;
            std::this_thread::yield();
        }
        producer.join();
        for (int i = 0; i < 2048; ++i)
            meter.record (nextEpoch, 48, 48000, 500000, 2, 0, false);
        r = meter.read();
        CHECK (valid && r.count == 52048 && r.window == 2048 && r.p50 == 50 && r.p99 == 50);
        CHECK (r.peakVoices == 3 && r.lastVoices == 2);
        std::puts ("PASS callback budgets, epochs, concurrent reports and rolling percentiles");
    }

    for (bool stereo : { false, true })
    {
        using Sample = vital::Sample;
        Sample sample;
        constexpr int length = 1031;
        std::vector<float> left (length, 0.25f), right (length, -0.5f);
        if (stereo)
            sample.loadSample (left.data(), right.data(), length, 48000);
        else
            sample.loadSample (left.data(), length, 48000);
        const Sample::BankRead bank (sample);
        CHECK (bank->data.size() == 1 && bank->data[0]);
        const auto& pcm = *bank->data[0];
        CHECK (pcm.stereo == stereo);
        CHECK (stereo || (pcm.right_buffers.empty() && pcm.right_loop_buffers.empty()));
        for (bool rightChannel : { false, true })
        {
            const bool useRight = rightChannel && stereo;
            const auto& play = useRight ? pcm.right_buffers : pcm.left_buffers;
            const auto& loop = useRight ? pcm.right_loop_buffers : pcm.left_loop_buffers;
            CHECK (loop.size() > 1 && loop.size() + Sample::kUpsampleTimes == play.size());
            for (int i = 0; i < (int) play.size(); ++i)
            {
                const auto* normal = Sample::zoneBuffer (pcm, i, rightChannel, false);
                const auto* wrapped = Sample::zoneBuffer (pcm, i, rightChannel, true);
                CHECK (normal != nullptr && wrapped != nullptr && normal == play[i].get());
                if (i < Sample::kUpsampleTimes)
                    CHECK (wrapped == normal);
                else
                    CHECK (wrapped != normal && wrapped == loop[i - Sample::kUpsampleTimes].get());
            }
            // Native one-shot padding is silent. Loop padding wraps at both ends.
            for (int offset : { Sample::kBufferSamples - 1, length + Sample::kBufferSamples })
            {
                CHECK (play[Sample::kUpsampleTimes][offset] == 0.0f);
                CHECK (loop[0][offset] == (useRight ? -0.5f : 0.25f));
            }
        }
    }
    std::puts ("PASS shared upsampled PCM, distinct native padding and loop mip routing");
    // Long bypass starts *after* the voice is gone. The first echo may still
    // be in the future, so a silent block alone cannot mark the chain idle.
    for (bool delay : { false, true })
    {
        auto synth = std::make_unique<ErraSynthAudioProcessor>();
        synth->setRateAndBufferSizeDetails (48000, 257);
        synth->prepareToPlay (48000, 257);
        CHECK (synth->setControlValue ("osc_1_random_phase", 0.f));
        CHECK (synth->setControlValue ("env_1_release", .1f));
        CHECK (synth->setControlValue (delay ? "delay_on" : "reverb_on", 1.f));
        CHECK (synth->setControlValue (delay ? "delay_dry_wet" : "reverb_dry_wet", .8f));
        CHECK (synth->setControlValue ("delay_sync", 0.f));
        CHECK (synth->setControlValue ("delay_frequency", 1.f));
        CHECK (synth->setControlValue ("reverb_decay_time", 1.f));
        juce::MidiBuffer midi;
        juce::AudioBuffer<float> audio (2, 257);
        auto block = [&] (bool direct = false) {
            audio.clear();
            if (direct) synth->processBlockBypassed (audio, midi);
            else synth->processBlock (audio, midi);
            midi.clear();
            return audio.getMagnitude (0, 257);
        };
        for (int i = 0; i < 100; ++i) block();
        midi.addEvent (juce::MidiMessage::noteOn (1, 57, .5f), 0);
        for (int i = 0; i < 16; ++i) block();
        midi.addEvent (juce::MidiMessage::noteOff (1, 57), 0);
        for (int i = 0; i < 48; ++i) block();
        CHECK (synth->engine().getEngine()->getNumActiveVoices() == 0);
        if (delay) synth->getBypassParameter()->setValueNotifyingHost (1.f);
        for (int i = 0; i < 6 * 48000; i += 257) CHECK (block (! delay) == 0.f);
        if (delay) synth->getBypassParameter()->setValueNotifyingHost (0.f);
        for (int i = 0; i < 48000; i += 257) CHECK (block() < 1.e-6f);
        midi.addEvent (juce::MidiMessage::noteOn (1, 57, .5f), 0);
        block();
        CHECK (block() > 1.e-5f);
        synth->releaseResources();
    }
    std::puts ("PASS idle instrument bypass retires delay and reverb history");

    {
        using Sample = vital::Sample;
        const bool sharing = juce::SystemStats::getEnvironmentVariable ("ERRA_SYNTH_SHARED_SAMPLES", {}) != "0";
        constexpr int length = 16385;
        std::vector<float> left (length, 0.125f), right (length, -0.375f);
        Sample source;
        source.loadSample (left.data(), right.data(), length, 48000);
        CHECK (source.splitZone (0, 64) == 1);
        const auto doc = source.stateToJson();
        auto data = [] (Sample& s, int index = 0) { return Sample::BankRead (s)->data[index]; };
        std::weak_ptr<Sample::SampleData> lifetime;
        {
            Sample a, b;
            std::thread worker ([&] { a.jsonToState (doc); });
            b.jsonToState (doc);
            worker.join();
            CHECK ((data (a) == data (b)) == sharing);
            CHECK ((data (b) == data (b, 1)) == sharing);
            // An unrelated single-zone import must never enter the shared index.
            auto single = doc;
            single["zones"].erase (1);
            Sample isolated, second;
            isolated.jsonToState (single);
            second.jsonToState (single);
            CHECK (isolated.zoneCount() == 1 && data (isolated) != data (second));
            CHECK (data (isolated) != data (b));
            lifetime = data (b);
            const auto baseline = b.stateToJson();
            auto undo = osundo::SampleState::capture (a, nullptr);
            a.setZoneRoot (0, 40);
            a.setZoneGain (0, 0.25f);
            Sample::Edit trim;
            trim.in = 0.25f;
            a.setZoneEdit (0, trim);
            CHECK (a.zone (0).root == 40 && a.zone (0).gain == 0.25f && a.zone (0).edit.in == 0.25f);
            CHECK (b.stateToJson() == baseline);
            a.setZoneSample (0, left.data(), length, 44100);
            CHECK (data (a) != data (b) && ! data (a)->stereo);
            auto saved = undo->prepare (a);
            CHECK (saved);
            a.applyForAnalysis (std::move (saved));
            CHECK (a.stateToJson() == baseline && b.stateToJson() == baseline);

            // Change just one unprobed value on the right. Identical names,
            // lengths and sparse hashes must never make different PCM alias.
            right[1] = 0.25f;
            source.setZoneSample (0, left.data(), right.data(), length, 48000);
            a.jsonToState (source.stateToJson());
            CHECK (data (a) != data (b) && (data (a, 1) == data (b)) == sharing);
            CHECK (data (a)->right_buffers[Sample::kUpsampleTimes][Sample::kBufferSamples + 1] > 0.0f);
            CHECK (b.stateToJson() == baseline);
            auto otherRate = doc;
            otherRate["zones"][0]["sample_rate"] = 44100;
            a.jsonToState (otherRate);
            CHECK (data (a)->sample_rate == 44100 && data (a) != data (b));
            auto invalid = doc;
            invalid["zones"][1].erase ("samples");
            bool rejected = false;
            try { a.jsonToState (invalid); }
            catch (...) { rejected = true; }
            CHECK (rejected && data (a)->sample_rate == 44100 && b.stateToJson() == baseline);
        }
        CHECK (lifetime.expired());
        std::puts (sharing ? "PASS shared zone identity, collision, isolation, rollback and release"
                           : "PASS explicitly unshared zones, isolation, rollback and release");
    }

    {
        using Sample = vital::Sample;
        using State = osundo::SampleState;
        Sample sample;
        constexpr int length = 32769;
        std::vector<float> left (length), right (length);
        for (int i = 0; i < length; ++i)
        {
            left[i] = (float) i * 0.0000131f;
            right[i] = 1.125f - (float) i * 0.0000073f;
        }
        sample.loadSample (left.data(), right.data(), length, 48000);
        CHECK (sample.splitZone (0, 64) == 1);
        CHECK (sample.addZone (Sample::Zone()) == 2);
        sample.setName ("float test");
        const auto first = State::capture (sample, nullptr);
        CHECK (first->clips[0] == first->clips[1] && ! first->clips[2]);
        CHECK (first->clips[0]->bytes() >= 2 * sizeof (float) * length);
        CHECK (State::capture (sample, first) == first && ! first->prepare (sample));
        sample.setName ("renamed");
        CHECK (State::capture (sample, first) != first);
        sample.setZoneGain (0, 0.5f);
        sample.setZoneRoot (1, 67);
        Sample::Edit edit;
        edit.in = 0.3f;
        edit.curve_out = -0.5f;
        sample.setZoneEdit (1, edit);
        const auto changed = State::capture (sample, first);
        CHECK (changed != first && changed->clips == first->clips);
        CHECK (first->zones[0].gain == 1.0f && first->zones[1].edit.in == 0.0f);
        auto weak = std::weak_ptr<Sample::SampleData> (first->clips[0]->current());
        sample.init();
        CHECK (weak.expired()); // History may not retain old playback pyramids.
        auto restored = changed->prepare (sample);
        CHECK (restored && restored->data[0] == restored->data[1]);
        sample.applyForAnalysis (std::move (restored));
        sample.setName (changed->name);
        CHECK (sample.zoneSampleLength (2) == 0 && sample.zone (1).root == 67);
        CHECK (sample.zone (0).gain == 0.5f && sample.zone (1).edit.curve_out == -0.5f);
        CHECK (std::memcmp (sample.selectedSamples (false), left.data(), length * sizeof (float)) == 0);
        CHECK (std::memcmp (sample.selectedSamples (true), right.data(), length * sizeof (float)) == 0);
        CHECK (! changed->prepare (sample));
        auto pcm = changed->clips[0]->current();
        auto metadata = first->prepare (sample);
        CHECK (metadata && metadata->data[0] == pcm);
        std::puts ("PASS shared stereo undo, float precision, empty zones, metadata and pyramid release");
    }
    {
        // The full signed PCM16 range must round-trip bit for bit. 64 entries
        // with one clip are charged only once, even across a redo branch.
        constexpr int length = 65536;
        std::vector<int16_t> words (length);
        std::vector<float> audio (length);
        for (int i = 0; i < length; ++i) words[i] = (int16_t) (i - 32768);
        vital::utils::pcmToFloatData (audio.data(), words.data(), length);
        vital::Sample sample;
        sample.loadSample (audio.data(), length, 44100);
        osundo::History history;
        osundo::Snapshot step;
        step.sample = osundo::SampleState::capture (sample, nullptr);
        CHECK (step.sample->clips[0]->bytes() < 3 * length);
        history.reset (step);
        for (int i = 1; i < 72; ++i)
        {
            step.engine = juce::String (i);
            CHECK (history.commit (step) && ! history.commit (step));
        }
        CHECK (history.depth() == 64 && history.undo() && history.canRedo());
        step.engine = "branch";
        CHECK (history.commit (step) && ! history.canRedo() && history.depth() == 64);
        sample.init();
        sample.applyForAnalysis (step.sample->prepare (sample));
        CHECK (std::memcmp (sample.selectedSamples (false), audio.data(), length * sizeof (float)) == 0);
        std::puts ("PASS packed undo full PCM16 range, cursor cap and branch truncation");
    }
    {
        vital::Sample offline;
        std::weak_ptr<vital::Sample::SampleData> held;
        {
            vital::Sample live;
            std::vector<float> pcm (48000, 0.25f);
            live.loadSample (pcm.data(), (int) pcm.size(), 48000);
            live.setZoneGain (0, 0.5f);
            CHECK (live.splitZone (0, 64) == 1);
            live.setZoneGain (1, 0.2f);
            auto bank = live.captureForAnalysis();
            CHECK (bank->data[0] == bank->data[1]);
            held = bank->data[0];
            CHECK (bank->data[0].use_count() >= 2);
            live.setZoneGain (0, 0.75f);
            CHECK (bank->zones[0].gain == 0.5f);
            live.loadSample (pcm.data(), 24000, 48000);
            offline.applyForAnalysis (std::move (bank));
        }
        CHECK (! held.expired() && offline.zoneSampleLength (0) == 48000);
        CHECK (offline.zoneCount() == 2 && offline.zone (0).gain == 0.5f);
        CHECK (offline.zone (1).low_key == 64 && offline.zone (1).gain == 0.2f);
        {
            const vital::Sample::BankRead playback (offline);
            CHECK (playback->key_to_zone[63] == 0 && playback->key_to_zone[64] == 1);
        }
        vital::Sample other;
        offline.applyForAnalysis (other.captureForAnalysis());
        CHECK (held.expired());
        std::puts ("PASS shared PCM lifetime, independent zone edits and release");
    }
    {
        using Read = vital::Sample::BankRead;
        vital::Sample sample;
        std::vector<float> pcm (512, 0.25f);
        sample.loadSample (pcm.data(), (int) pcm.size(), 48000);
        errasynth::SamplePreview preview;
        preview.setSource (sample.selectedSamples (false), sample.originalLength(), sample.sampleRate());
        preview.start();
        std::weak_ptr<vital::Sample::SampleData> old;
        {
            const Read first (sample);
            old = first->data[0];
            {
                const Read second (sample);
                sample.loadSample (pcm.data(), 256, 44100);
                CHECK (second->data[0]->length == 512 && ! old.expired());
            }
            for (int i = 0; i < 256; ++i) sample.setZoneRoot (0, i % 128);
            CHECK (first->data[0]->sample_rate == 48000 && ! old.expired());
        }
        // Even the last reader must leave destruction to a subsequent writer.
        CHECK (! old.expired());
        sample.setZoneRoot (0, 61);
        CHECK (old.expired());
        float out[128] {};
        preview.render (out, nullptr, 128, 48000);
        CHECK (preview.lastPeak() > 0.01f);
        std::puts ("PASS nested readers, deferred PCM release and preview after bank reclamation");

        std::vector<std::unique_ptr<Read>> pins;
        for (int i = 0; i < 63; ++i)
        {
            pins.emplace_back (std::make_unique<Read> (sample));
            sample.setZoneRoot (0, i);
        }
        const int version = sample.getBankVersion();
        bool rejected = false;
        try { sample.setZoneRoot (0, 87); }
        catch (const std::runtime_error&) { rejected = true; }
        CHECK (rejected && sample.getBankVersion() == version);
        {
            const Read current (sample);
            pins[19].reset();
            sample.setZoneRoot (0, 88);
            CHECK (current->zones[0].root == 62 && sample.zone (0).root == 88);
            CHECK ((*pins[20])->zones[0].root == 19);
        }
        pins.clear();
        sample.setZoneRoot (0, 90);
        CHECK (sample.zone (0).root == 90);
        std::puts ("PASS full retirement set refuses safely and recovers without touching open slot");
    }
    {
        vital::Sample sample;
        std::vector<float> pcm (512, 0.25f);
        sample.loadSample (pcm.data(), 512, 48000);
        const std::string a (256, 'a'), b (512, 'b');
        sample.setName (a);
        std::atomic<int> ready { 0 }, bad { 0 };
        std::atomic<bool> start { false };
        std::vector<std::thread> readers;
        for (int t = 0; t < 4; ++t)
            readers.emplace_back ([&] {
                ++ready;
                while (! start.load()) std::this_thread::yield();
                for (int i = 0; i < 40000; ++i)
                {
                    const vital::Sample::BankRead view (sample);
                    const auto* data = view->data[0].get();
                    const auto length = data->length;
                    if ((i & 255) == 0) std::this_thread::yield();
                    if (view->key_to_zone[60] != 0 || view->data[0].get() != data
                        || ! ((length == 512 && data->sample_rate == 48000)
                           || (length == 256 && data->sample_rate == 44100))
                        || view->zones[0].play_end != length)
                        ++bad;
                }
            });
        readers.emplace_back ([&] {
            ++ready;
            while (! start.load()) std::this_thread::yield();
            for (int i = 0; i < 256; ++i)
            {
                const auto copy = sample.captureForAnalysis();
                const auto state = sample.stateToJson();
                if (copy->data[0]->length != copy->zones[0].play_end
                    || (state.at ("name") != a && state.at ("name") != b))
                    ++bad;
            }
        });
        while (ready.load() != 5) std::this_thread::yield();
        start = true;
        for (int i = 0; i < 512; ++i)
        {
            sample.setName (i % 2 ? a : b);
            sample.loadSample (pcm.data(), i % 2 ? 512 : 256, i % 2 ? 48000 : 44100);
        }
        for (auto& reader : readers) reader.join();
        CHECK (bad.load() == 0);
        std::puts ("PASS four concurrent bank readers, analysis and state capture during 512 replacements");
    }
    // A bypassed instrument must hear releases without replaying attacks.
    // Check the parameter and JUCE entry points with the real voice queue.
    for (bool direct : { false, true })
    {
        using Midi = juce::MidiMessage;
        auto p = std::make_unique<ErraSynthAudioProcessor>();
        p->setRateAndBufferSizeDetails (48000, 257);
        p->prepareToPlay (48000, 257);
        CHECK (p->setControlValue ("mpe_enabled", 0.f));
        auto& engine = *p->engine().getEngine();
        auto* bypass = p->getBypassParameter();
        CHECK (bypass != nullptr);
        juce::AudioBuffer<float> audio (2, 257);
        juce::MidiBuffer midi;
        auto block = [&] (bool muted) {
            audio.clear();
            if (muted) audio.setSample (1, 256, 1.f);
            if (direct && muted) p->processBlockBypassed (audio, midi);
            else p->processBlock (audio, midi);
            midi.clear();
            return audio.getMagnitude (0, 257);
        };
        for (int cc : { 0, 64, 66, 120, 123 })
        {
            midi.addEvent (Midi::noteOn (2, 57, .5f), 0);
            block (false);
            CHECK (block (false) > 1.e-5f);
            if (cc == 64 || cc == 66)
            {
                midi.addEvent (Midi::controllerEvent (2, cc, 127), 0);
                block (false);
                midi.addEvent (Midi::noteOff (2, 57), 0);
                block (false);
            }
            if (! direct) bypass->setValueNotifyingHost (1.f);
            midi.addEvent (Midi::noteOn (3, 64, .5f), 1);
            midi.addEvent (cc ? Midi::controllerEvent (2, cc, 0) : Midi::noteOff (2, 57), 256);
            CHECK (block (true) == 0.f);
            CHECK (engine.getNumPressedNotes() == 0);
            if (cc == 0 || cc == 123)
                CHECK (! p->engine().getKeyboardState()->isNoteOn (2, 57));
            for (int i = 0; i < 100; ++i) CHECK (block (true) == 0.f);
            CHECK (engine.getNumActiveVoices() == 0);
            if (! direct) bypass->setValueNotifyingHost (0.f);
            CHECK (block (false) < 1.e-6f);
        }
        midi.addEvent (Midi::noteOn (2, 57, .5f), 0);
        midi.addEvent (Midi::noteOn (3, 57, .5f), 1);
        block (false);
        if (! direct) bypass->setValueNotifyingHost (1.f);
        midi.addEvent (Midi::noteOn (2, 57, (juce::uint8) 0), 128);
        CHECK (block (true) == 0.f && engine.getNumPressedNotes() == 1);
        for (int i = 0; i < 100; ++i) CHECK (block (true) == 0.f);
        std::vector<float> preview (2048, .5f);
        p->previewTranscribeSegment (preview.data(), (int) preview.size(), 48000.);
        p->engine().getKeyboardState()->noteOn (4, 65, .5f);
        CHECK (block (true) == 0.f && p->samplePreviewPhase() < 0.f);
        if (! direct) bypass->setValueNotifyingHost (0.f);
        CHECK (block (false) > 1.e-5f && engine.getNumActiveVoices() == 1);
        midi.addEvent (Midi::noteOff (3, 57), 0);
        for (int i = 0; i < 100; ++i) block (false);
        CHECK (engine.getNumActiveVoices() == 0);
        p->releaseResources();
    }
    std::puts ("PASS bypass release, pedals, panic, preview and independent held keys");
    // A killed SIMD neighbour can still have a non-zero envelope the next
    // time its group runs. Compare actual audio, not just the voice count.
    {
        using Midi = juce::MidiMessage;
        auto attack = [] (bool panic, bool bypass, bool mpe, int pitch) {
            auto p = std::make_unique<ErraSynthAudioProcessor>();
            p->setRateAndBufferSizeDetails (48000, 256);
            p->prepareToPlay (48000, 256);
            p->setControlValue ("osc_1_random_phase", 0.f);
            p->setControlValue ("mpe_enabled", mpe ? 1.f : 0.f);
            juce::AudioBuffer<float> audio (2, 256);
            juce::MidiBuffer midi;
            auto block = [&] (bool muted) {
                audio.clear();
                if (muted) p->processBlockBypassed (audio, midi);
                else p->processBlock (audio, midi);
                midi.clear();
            };
            for (int i = 0; i < 32; ++i) block (false);
            if (panic) midi.addEvent (Midi::noteOn (2, 57, .5f), 0);
            for (int i = 0; i < 32; ++i) block (false);
            if (panic)
                for (int i = 0; i < 2; ++i)
                    midi.addEvent (Midi::allSoundOff (2), 255);
            block (bypass);
            midi.addEvent (Midi::noteOn (mpe ? 3 : 2, pitch, .5f), 0);
            block (false);
            const float peak = audio.getMagnitude (0, 256);
            p->releaseResources();
            return peak;
        };
        for (bool mpe : { false, true })
        {
            const int pitch = mpe ? 60 : 57;
            const float reference = attack (false, false, mpe, pitch);
            CHECK (reference > 1.e-5f);
            for (bool bypass : { false, true })
                CHECK (std::abs (attack (true, bypass, mpe, pitch) - reference) < .0001f);
        }
        std::puts ("PASS repeated CC120 leaves no retired voice in the next attack");
    }
    // A host can probe the instrument with a regular note on the MPE
    // master and follow it with All Notes Off rather than a Note Off.
    // A cleared key count alone does not prove that the voice was released.
    {
        using Midi = juce::MidiMessage;
        for (bool upper : { false, true })
        {
            auto synth = std::make_unique<ErraSynthAudioProcessor>();
            synth->setRateAndBufferSizeDetails (44100, 2048);
            synth->prepareToPlay (44100, 2048);
            CHECK (synth->setControlValue ("mpe_enabled", 1.f));
            auto& engine = *synth->engine().getEngine();
            juce::AudioBuffer<float> audio (2, 2048);
            juce::MidiBuffer midi;
            auto render = [&] {
                audio.clear();
                synth->processBlock (audio, midi);
                midi.clear();
            };
            if (upper)
            {
                // RPN 6 creates a five-member upper zone.
                midi.addEvent (Midi::controllerEvent (16, 101, 0), 0);
                midi.addEvent (Midi::controllerEvent (16, 100, 6), 1);
                midi.addEvent (Midi::controllerEvent (16, 6, 5), 2);
            }
            render();
            const int master = upper ? 16 : 1;
            midi.addEvent (Midi::noteOn (master, 60, 1.f), 0);
            if (upper)
            {
                midi.addEvent (Midi::noteOn (14, 67, 1.f), 1);
                midi.addEvent (Midi::noteOn (2, 52, 1.f), 2);
            }
            render();
            CHECK (engine.getNumActiveVoices() == (upper ? 3 : 1));
            midi.addEvent (Midi::controllerEvent (master, 123, 0), upper ? 443 : 0);
            for (int i = 0; i < 24; ++i) render();
            CHECK (engine.getNumActiveVoices() == (upper ? 1 : 0));
            CHECK (engine.getNumPressedNotes() == (upper ? 1 : 0));
            if (upper)
            {
                midi.addEvent (Midi::noteOff (2, 52), 0);
                for (int i = 0; i < 24; ++i) render();

                // The same pitch on another channel survives a member CC123.
                midi.addEvent (Midi::controllerEvent (1, 64, 127), 0);
                midi.addEvent (Midi::noteOn (2, 60, 1.f), 1);
                midi.addEvent (Midi::noteOn (14, 60, 1.f), 2);
                render();
                midi.addEvent (Midi::controllerEvent (14, 123, 0), 0);
                render();
                CHECK (engine.getNumPressedNotes() == 1);
                midi.addEvent (Midi::noteOff (2, 60), 0);
                for (int i = 0; i < 12; ++i) render();
                CHECK (engine.getNumPressedNotes() == 0 && engine.getNumActiveVoices() == 1);
                midi.addEvent (Midi::controllerEvent (1, 64, 0), 0);
                for (int i = 0; i < 12; ++i) render();
                CHECK (engine.getNumActiveVoices() == 0);

                // With one voice, the held bass exists only in the key queue.
                CHECK (synth->setControlValue ("polyphony", 1.f));
                render();
                midi.addEvent (Midi::noteOn (2, 55, 1.f), 0);
                render();
                midi.addEvent (Midi::noteOn (3, 67, 1.f), 0);
                for (int i = 0; i < 12; ++i) render();
                CHECK (engine.getNumActiveVoices() == 1 && engine.getLastActiveNote() == 67.f);
                midi.addEvent (Midi::controllerEvent (16, 123, 0), 0);
                render();
                CHECK (engine.getNumPressedNotes() == 2);
                midi.addEvent (Midi::noteOff (3, 67), 0);
                for (int i = 0; i < 12; ++i) render();
                CHECK (engine.getLastActiveNote() == 55.f && audio.getMagnitude (0, 2048) > 1.0e-5f);
                midi.addEvent (Midi::noteOff (2, 55), 0);
                for (int i = 0; i < 12; ++i) render();

                // A delayed Note Off for a released upper voice must not
                // steal the lower voice that just started on the same key.
                midi.addEvent (Midi::noteOn (14, 60, 1.f), 0);
                render();
                midi.addEvent (Midi::controllerEvent (16, 123, 0), 0);
                midi.addEvent (Midi::noteOn (2, 60, 1.f), 1);
                midi.addEvent (Midi::noteOff (14, 60), 2);
                for (int i = 0; i < 12; ++i) render();
                CHECK (engine.getNumPressedNotes() == 1 && engine.getLastActiveNote() == 60.f);
                midi.addEvent (Midi::noteOff (2, 60), 0);
                for (int i = 0; i < 12; ++i) render();
                CHECK (engine.getNumPressedNotes() == 0);
            }
            CHECK (engine.getNumActiveVoices() == 0 && audio.getMagnitude (0, 2048) < 1.0e-6f);
            synth->releaseResources();
        }
        std::puts ("PASS MPE master CC123 releases host probe and zone members, preserves other zone audio");
    }
    // Ordinary keyboards can play on an active MPE master. Check audio
    // after key-up and after pedal-up, including the opposite zone.
    {
        using Midi = juce::MidiMessage;
        struct PedalCase { bool mpe, split; int pedal, note; bool hold; };
        const PedalCase cases[] {
            { false, false, 1, 1, true }, { false, false, 1, 2, false },
            { true, false, 1, 1, true }, { true, false, 1, 2, true },
            { true, true, 1, 1, true }, { true, true, 1, 2, true },
            { true, true, 16, 16, true }, { true, true, 16, 14, true },
            { true, true, 1, 14, false }, { true, true, 1, 16, false },
            { true, true, 16, 2, false }, { true, true, 16, 1, false },
            { true, true, 2, 2, true }, { true, true, 2, 1, false },
            { true, true, 14, 14, true }, { true, true, 14, 16, false }
        };
        bool pedalOk = true;
        for (const auto& c : cases)
        {
            auto synth = std::make_unique<ErraSynthAudioProcessor>();
            synth->setRateAndBufferSizeDetails (48000, 512);
            synth->prepareToPlay (48000, 512);
            CHECK (synth->setControlValue ("mpe_enabled", c.mpe ? 1.f : 0.f));
            auto& engine = *synth->engine().getEngine();
            juce::AudioBuffer<float> audio (2, 512);
            juce::MidiBuffer midi;
            auto render = [&] (int blocks)
            {
                while (blocks-- > 0)
                {
                    audio.clear();
                    synth->processBlock (audio, midi);
                    midi.clear();
                }
            };
            if (c.split)
            {
                midi.addEvent (Midi::controllerEvent (16, 101, 0), 0);
                midi.addEvent (Midi::controllerEvent (16, 100, 6), 1);
                midi.addEvent (Midi::controllerEvent (16, 6, 5), 2);
            }
            render (2);
            midi.addEvent (Midi::noteOn (c.note, 60, 1.f), 0);
            render (8);
            CHECK (audio.getMagnitude (0, 512) > 1.e-5f);
            midi.addEvent (Midi::controllerEvent (c.pedal, 64, 127), 7);
            render (1);
            midi.addEvent (Midi::noteOff (c.note, 60), 11);
            render (64);
            CHECK (engine.getNumPressedNotes() == 0);
            const int voices = engine.getNumActiveVoices();
            const float peak = audio.getMagnitude (0, 512);
            // Releasing a different zone must not cancel our pedal.
            if (c.split && (c.pedal == 1 || c.pedal == 16))
                midi.addEvent (Midi::controllerEvent (17 - c.pedal, 64, 0), 13);
            render (64);
            const int other = engine.getNumActiveVoices();
            midi.addEvent (Midi::controllerEvent (c.pedal, 64, 0), 443);
            render (64);
            const int after = engine.getNumActiveVoices();
            const float tail = audio.getMagnitude (0, 512);
            const bool ok = voices == (c.hold ? 1 : 0) && other == voices
                         && (c.hold ? peak > 1.e-5f : peak < 1.e-6f)
                         && after == 0 && tail < 1.e-6f;
            std::printf ("CC64 mpe=%d split=%d pedal=%d note=%d expect=%d held=%d peak=%.8g other=%d up=%d tail=%.8g %s\n",
                         c.mpe, c.split, c.pedal, c.note, c.hold, voices, peak, other, after, tail, ok ? "ok" : "mismatch");
            pedalOk &= ok;
            if (c.split && c.note == c.pedal && (c.pedal == 1 || c.pedal == 16))
            {
                // Both pedals down, then release them in both orders. A
                // master and one member in each zone must sound together.
                midi.addEvent (Midi::controllerEvent (1, 64, 64), 0);
                midi.addEvent (Midi::controllerEvent (16, 64, 64), 1);
                for (int ch : { 1, 2, 14, 16 })
                    midi.addEvent (Midi::noteOn (ch, 48 + ch, 1.f), 8 + ch);
                render (8);
                for (int ch : { 1, 2, 14, 16 })
                    midi.addEvent (Midi::noteOff (ch, 48 + ch), ch);
                render (64);
                const int both = engine.getNumActiveVoices();
                midi.addEvent (Midi::controllerEvent (c.pedal, 64, 63), 111);
                render (64);
                const int one = engine.getNumActiveVoices();
                const float onePeak = audio.getMagnitude (0, 512);
                midi.addEvent (Midi::controllerEvent (17 - c.pedal, 64, 63), 227);
                render (64);
                const int none = engine.getNumActiveVoices();
                std::printf ("CC64 dual firstUp=%d both=%d one=%d none=%d peak=%.8g\n",
                             c.pedal, both, one, none, onePeak);
                pedalOk &= both == 4 && one == 2 && none == 0 && onePeak > 1.e-5f
                        && audio.getMagnitude (0, 512) < 1.e-6f;
            }
            synth->releaseResources();
        }
        CHECK (pedalOk);
        std::puts ("PASS CC64 ordinary keyboard, active masters, members, zone isolation and pedal release");
    }
    // A CC64 up must also reach targets from before a mode/zone change.
    // A CC121 resets the original pedal even when no CC64 up arrives.
    {
        using Midi = juce::MidiMessage;
        enum Action { disableMpe, shrink, handover, overlap, reset, resetThenStop, stop, panic };
        struct Scenario { int src, ch; Action action; };
        for (const Scenario c : { Scenario { 1, 2, disableMpe }, { 16, 14, disableMpe },
                                  { 16, 14, shrink }, { 1, 14, handover },
                                  { 1, 2, overlap }, { 2, 2, overlap },
                                  { 1, 2, reset }, { 2, 2, reset }, { 16, 14, reset },
                                  { 1, 2, resetThenStop }, { 2, 2, resetThenStop },
                                  { 1, 2, stop }, { 2, 2, stop }, { 1, 2, panic }, { 2, 2, panic } })
        {
            auto synth = std::make_unique<ErraSynthAudioProcessor>();
            synth->setRateAndBufferSizeDetails (48000, 256);
            synth->prepareToPlay (48000, 256);
            CHECK (synth->setControlValue ("mpe_enabled", 1.f));
            juce::AudioBuffer<float> audio (2, 256);
            juce::MidiBuffer events;
            auto render = [&] (int count)
            {
                while (count-- > 0)
                {
                    audio.clear();
                    synth->processBlock (audio, events);
                    events.clear();
                }
            };
            auto cc = [&] (int ch, int number, int value)
            {
                events.addEvent (Midi::controllerEvent (ch, number, value), 7);
                render (1);
            };
            auto upper = [&] (int size) { cc (16, 101, 0); cc (16, 100, 6); cc (16, 6, size); };
            auto on = [&] (int note) { events.addEvent (Midi::noteOn (c.ch, note, 1.f), 11); render (16); };
            auto off = [&] (int note) { events.addEvent (Midi::noteOff (c.ch, note), 19); render (128); };
            auto voices = [&] { return synth->engine().getEngine()->getNumActiveVoices(); };
            auto quiet = [&] { return voices() == 0 && audio.getMagnitude (0, 256) < 1.e-6f; };
            const int other = c.src == 1 ? 2 : 1;

            if (c.src == 16) upper (5);
            on (57);
            cc (c.src, 64, 127);
            if (c.action == overlap) cc (other, 64, 127);
            off (57);
            CHECK (voices() == 1);
            if (c.action == disableMpe) CHECK (synth->setControlValue ("mpe_enabled", 0.f));
            if (c.action == shrink) upper (1);
            if (c.action == handover) { upper (5); cc (16, 64, 127); }
            if (c.action == reset || c.action == resetThenStop) cc (c.src, 121, 0);
            if (c.action == resetThenStop || c.action == stop) cc (c.src, 123, 0);
            if (c.action == panic) cc (c.src, 120, 0);
            if (c.action == disableMpe || c.action == shrink || c.action == handover || c.action == overlap)
                cc (c.src, 64, 0);
            render (128);
            if (c.action == handover)
            {
                CHECK (voices() == 1);
                cc (16, 64, 0);
                render (128);
            }
            CHECK (quiet());
            on (60);
            off (60);
            // CC120/123 silence the old notes but keep a physically held pedal.
            if (c.action == stop || c.action == panic) { CHECK (voices() == 1); }
            else { CHECK (quiet()); }
            if (c.action == stop || c.action == panic || c.action == reset || c.action == resetThenStop)
            {
                const int pedal = c.src == 16 ? 14 : other;
                cc (pedal, 64, 127);
                cc (pedal, 64, 0);
                render (128);
                CHECK (quiet());
            }
            on (62);
            off (62);
            CHECK (quiet());
            synth->releaseResources();
        }
        std::puts ("PASS CC64 historical targets, overlap, CC121 reset and CC120/123 pedal continuity");
    }
    bool reached = false, dispatched = true;
    std::thread worker ([&] {
        dispatched = errasynth_control::onMessageThread ([&] { reached = true; }, 10);
    });
    worker.join();
    juce::MessageManager::getInstance()->runDispatchLoopUntil (40);
    CHECK (! dispatched && ! reached);
    std::puts ("PASS timed out callback skipped after queue resumes");
    {
        errasynth::AudioTap tap;
        tap.prepare (512, 2);
        tap.addListener();
        constexpr int block = 37, total = 20000 * block;
        std::atomic<bool> invalid { false };
        std::atomic<int> ready { 0 };
        auto read = [&] (int size)
        {
            float samples[256] {};
            int64_t cursor = 0, skipped = 0;
            ++ready;
            while (cursor < total)
            {
                const auto before = cursor;
                int64_t lost = 0;
                int n = tap.readInterleaved (cursor, 2, samples, size, lost);
                if (cursor != before + lost + n) invalid = true;
                for (int i = 0; i < n; ++i)
                {
                    const float expected = (float) (before + lost + i + 1);
                    if (samples[i*2] != expected || samples[i*2+1] != -expected) invalid = true;
                }
                skipped += lost;
                if (! n) std::this_thread::yield();
            }
            std::printf ("reader %d, skipped %lld\n", size, (long long) skipped);
        };
        std::thread slow (read, 7), fast (read, 127);
        while (ready.load() < 2) std::this_thread::yield();
        float l[block], r[block];
        const float* channels[] { l, r };
        for (int i = 0; i < total; i += block)
        {
            for (int j = 0; j < block; ++j) { l[j] = (float) (i+j+1); r[j] = -l[j]; }
            tap.write (channels, 2, block);
        }
        slow.join();
        fast.join();
        CHECK (! invalid);
        const auto gen = tap.generation();
        tap.prepare (8, 1);
        CHECK (tap.generation() != gen && tap.written() == 0);
        tap.write (channels, 1, block);
        int64_t cursor = 0, lost = 0;
        float result[32];
        CHECK (tap.readInterleaved (cursor, 2, result, 16, lost) == 16);
        CHECK (lost == 21 && result[0] == l[21] && result[31] == l[36]);
        std::puts ("PASS two readers, wrap, format change, oversized block");
    }
    {
        using erra_analysis::rawPhraseLevel;
        CHECK (rawPhraseLevel (std::numeric_limits<float>::quiet_NaN()).is_null());
        CHECK (rawPhraseLevel (std::numeric_limits<float>::infinity()).is_null());
        CHECK (rawPhraseLevel (0).at ("samplePeakDbFS").is_null());
        CHECK (! rawPhraseLevel (.5f).count ("suggestedCutDb"));
        CHECK (rawPhraseLevel (.9f).at ("suggestedCutDb") == 1.1);
        const auto full = rawPhraseLevel (1);
        CHECK (full.at ("samplePeakDbFS") == 0 && full.at ("overFullScale") == false);
        CHECK (full.at ("suggestedCutDb") == 2 && rawPhraseLevel (2).at ("suggestedCutDb") == 8.1);
        CHECK (rawPhraseLevel (std::nextafter (1.f, 2.f)).at ("overFullScale") == true);
        std::puts ("PASS raw phrase peaks and advisory headroom");
    }
    juce::AudioBuffer<float> signal (2, 48000);
    auto analyse = [&] { return juce::JSON::parse (erra_analysis::analysisToJson (signal, 48000, 1, 60, 1)); };
    signal.clear();
    CHECK ((bool) analyse()["silent"]);
    for (int ms : { 10, 50, 80, 100, 1000 })
    {
        signal.clear();
        for (int i = 0; i < ms * 48; ++i)
        {
            signal.setSample (0, i, 0.5f);
            signal.setSample (1, i, -0.5f);
        }
        auto result = analyse();
        CHECK (! (bool) result["silent"]);
        CHECK ((double) result["fullPeak"] == 0.5);
        CHECK (std::abs ((double) result["fullRms"] - 0.5 * std::sqrt (ms / 1000.0)) < 1e-6);
        CHECK ((double) result["settledRms"] == (ms == 1000 ? 0.5 : 0.0));
        CHECK ((double) result["stereoWidth"] == 1.0);
    }
    std::puts ("PASS silence, anti-phase and transient levels");
    // At 120 bpm and 48 kHz, a one-tick note lasts 250 samples.
    for (int block : { 64, 128, 250, 256, 512, 1024 })
    {
        errasynth::NoteSequencer seq;
        errasynth::NotePattern pattern;
        pattern.count = 1;
        pattern.notes[0].pitch = 60;
        pattern.notes[0].start = 0;
        pattern.notes[0].length = 1;
        seq.publish (pattern);
        int ons = 0, offs = 0, end = -1;
        for (int start = 0; start < 2048; start += block)
        {
            juce::MidiBuffer events;
            seq.process (events, block, start / 24000.0, (start + block) / 24000.0, true);
            for (auto event : events)
            {
                auto msg = event.getMessage();
                if (msg.isNoteOn()) ++ons;
                if (msg.isNoteOff()) { ++offs; end = start + event.samplePosition; }
            }
        }
        std::printf ("block=%d on=%d off=%d end=%d\n", block, ons, offs, end);
        CHECK (ons == 1 && offs == 1 && std::abs (end - 250) <= 1);
    }
    for (int length : { 1, 2, 3 })
    {
        errasynth::NoteSequencer seq;
        errasynth::NotePattern pattern;
        pattern.count = 2;
        for (int i = 0; i < 2; ++i)
        {
            pattern.notes[i].start = i ? 0 : 2; // reversed entry order
            pattern.notes[i].pitch = 64;
            pattern.notes[i].length = length;
        }
        seq.publish (pattern);
        juce::MidiBuffer events;
        seq.process (events, 2048, 0, 2048 / 24000.0, true);
        std::string sequence;
        for (auto event : events)
        {
            if (event.getMessage().isNoteOn()) sequence += '+';
            if (event.getMessage().isNoteOff()) sequence += '-';
        }
        CHECK (sequence == (length == 3 ? "++-" : "+-+-"));
    }
    std::puts ("PASS same-pitch gaps, boundaries and overlaps");
    {
        errasynth::InstrumentMidi scratch;
        scratch.prepare();
        juce::MidiBuffer host;
        host.addEvent (juce::MidiMessage::noteOn (1, 33, 0.7f), 7);
        const auto* initial = scratch.beginBlock (host).data.getRawDataPointer();
        errasynth::NotePattern pat;
        pat.count = errasynth::NotePattern::kMaxNotes;
        for (int i = 0; i < pat.count; ++i)
        {
            pat.notes[i].start = i / 128;
            pat.notes[i].length = 1;
            pat.notes[i].pitch = i % 128;
        }
        errasynth::NoteSequencer seq;
        seq.publish (pat);
        for (int i = 0; i < 8; ++i)
        {
            auto& events = scratch.beginBlock (host);
            seq.process (events, 4800, 0, 0.2, true);
            CHECK (events.getNumEvents() >= 4097 && host.getNumEvents() == 1);
            CHECK (events.data.getRawDataPointer() == initial);
        }
        std::puts ("PASS 2048-note MIDI bursts without scratch relocation or host mutation");
    }
    {
        // The worker publishes the editable graph and its rendered data in one
        // handoff. Compare with the old loader's second render, including an
        // edit after the worker and the displaced graph have both gone away.
        auto live = std::make_unique<vital::Wavetable> (vital::kNumOscillatorWaveFrames);
        auto editor = std::make_unique<WavetableCreator> (live.get());
        editor->init();
        const auto oldState = editor->stateToJson();
        auto reference = std::make_unique<vital::Wavetable> (vital::kNumOscillatorWaveFrames);
        auto legacy = std::make_unique<WavetableCreator> (reference.get());
        legacy->initPredefinedWaves();
        legacy->setAuthor ("test");
        legacy->setName ("Editable");
        const auto converted = legacy->stateToJson();
        legacy->jsonToState (converted);
        legacy->render();
        auto matches = [&]
        {
            auto* a = live->getAllData();
            auto* b = reference->getAllData();
            auto same = [a] (const auto& left, const auto& right)
            {
                return std::memcmp (left.get(), right.get(), sizeof (left[0]) * (size_t) a->num_frames) == 0;
            };
            return a->num_frames == b->num_frames && a->sample_rate == b->sample_rate
                && a->frequency_ratio == b->frequency_ratio && editor->stateToJson() == legacy->stateToJson()
                && same (a->wave_data, b->wave_data) && same (a->frequency_amplitudes, b->frequency_amplitudes)
                && same (a->normalized_frequencies, b->normalized_frequencies) && same (a->phases, b->phases);
        };
        for (int pass = 0; pass < 2; ++pass)
        {
            const auto version = live->getVersion();
            const auto* previous = live->getAllData();
            auto scratch = std::make_unique<vital::Wavetable> (vital::kNumOscillatorWaveFrames);
            auto ready = std::make_unique<WavetableCreator> (scratch.get());
            std::thread worker ([&]
            {
                vital::FFT<vital::WaveFrame::kWaveformBits>::ScopedScratch isolated;
                ready->jsonToState (converted);
            });
            worker.join();
            const auto* next = scratch->getAllData();
            editor->swapPrepared (*ready);
            CHECK (editor->getWavetable() == live.get() && live->getAllData() == next);
            CHECK (live->getVersion() != version && scratch->getAllData() == previous);
            CHECK (pass || ready->stateToJson() == oldState);
            CHECK (matches());
        }
        editor->setFullNormalize (true);
        legacy->setFullNormalize (true);
        editor->render();
        legacy->render();
        CHECK (matches());
        std::puts ("PASS prepared wavetable handoff, same-size refresh, full frame data and subsequent editing");
    }
    {
        auto trial = std::make_unique<ErraSynthAudioProcessor>();
        trial->setRateAndBufferSizeDetails (48000, 128);
        trial->prepareToPlay (48000, 128);
        const auto initial = trial->engine().getPresetName();
        // No library required. Even completed workers cannot publish while
        // this message-thread turn is still replacing their requests.
        int cancelled = 0, failed = 0, loaded = 0;
        auto done = [&] (bool ok, bool stale) { ++(stale ? cancelled : ok ? loaded : failed); };
        juce::TemporaryFile bad (".SerumPreset");
        CHECK (bad.getFile().replaceWithText ("invalid"));
        for (int i = 0; i < 8; ++i) trial->requestSerum2 (bad.getFile(), done);
        CHECK (cancelled == 7 && loaded == 0 && failed == 0);
        for (int i = 0; i < 200 && ! failed; ++i)
            juce::MessageManager::getInstance()->runDispatchLoopUntil (10);
        CHECK (failed == 1 && loaded == 0 && initial == trial->engine().getPresetName());
        trial->requestSerum2 (bad.getFile(), done);
        trial->setControlValue ("osc_1_level", 0.25f);
        for (int i = 0; i < 200 && cancelled == 7; ++i)
            juce::MessageManager::getInstance()->runDispatchLoopUntil (10);
        CHECK (cancelled == 8 && failed == 1 && loaded == 0);
        trial->requestSerum2 (bad.getFile(), done);
        trial.reset();
        CHECK (cancelled == 9 && failed == 1 && loaded == 0);
        std::puts ("PASS staged import supersession, failure, intervening edit and shutdown");
    }
    {
        // Minimal Serum 2 fixture with one LFO routed to oscillator warp.
        // A single raw zstd block avoids a compressor or factory preset dependency.
        using Json = nlohmann::json;
        Json preset;
        auto& osc = preset["Oscillator0"];
        osc["plainParams"] = "default";
        osc["WTOsc0"]["plainParams"] = { { "kParamWarp", 0.8 }, { "kParamWarpMenu", "kSync" } };
        preset["ModSlot0"] = { { "source", { 6, 0 } }, { "destModuleTypeString", "WTOsc" },
                               { "destModuleID", 0 }, { "destModuleParamName", "kParamWarp" },
                               { "plainParams", { { "kParamAmount", 40 } } } };
        const auto payload = Json::to_cbor (preset);
        const int size = (int) payload.size();
        juce::MemoryOutputStream file;
        file.write ("XferJson", 9);
        file.writeInt64 (2);
        file.write ("{}", 2);
        file.writeInt (size);
        file.writeInt (2);
        file.writeInt ((int) 0xfd2fb528u);
        file.writeByte ((char) 0xa0);  // single segment, 4-byte content size
        file.writeInt (size);
        const int lastRawBlock = (size << 3) | 1;
        for (int shift = 0; shift < 24; shift += 8)
            file.writeByte ((char) (lastRawBlock >> shift));
        file.write (payload.data(), payload.size());
        juce::TemporaryFile patch (".SerumPreset");
        CHECK (patch.getFile().replaceWithData (file.getData(), file.getDataSize()));
        auto trial = std::make_unique<ErraSynthAudioProcessor>();
        trial->setRateAndBufferSizeDetails (48000, 128);
        trial->prepareToPlay (48000, 128);
        CHECK (trial->importSerum2 (patch.getFile()));
        // Inspect the actual processor before the first processBlock. Route
        // names alone are also visible while the connection is still queued.
        auto& bank = trial->engine().getModulationBank();
        bool active = false;
        for (int i = 0; i < (int) bank.numConnections(); ++i)
        {
            auto* route = bank.atIndex (i);
            if (route->source_name == "lfo_1" && route->destination_name == "osc_1_distortion_amount")
                active = route->modulation_processor->enabled();
        }
        CHECK (active);
        std::puts ("PASS Serum 2 modulation active before first audio block");
    }
    {
        // A muted oscillator must never start at the init patch's level.
        // Check the rendered output as well as the target and the smoother.
        auto source = std::make_unique<ErraSynthAudioProcessor>();
        source->setRateAndBufferSizeDetails (48000, 64);
        source->prepareToPlay (48000, 64);
        CHECK (source->setControlValue ("osc_1_on", 1.f));
        CHECK (source->setControlValue ("osc_1_level", 0.f));
        CHECK (source->setControlValue ("osc_1_random_phase", 0.f));
        CHECK (source->setControlValue ("env_1_attack", 0.f));
        CHECK (source->setControlValue ("filter_1_cutoff", 75.f));
        juce::TemporaryFile preset (".errasynth");
        CHECK (source->savePreset (preset.getFile()));
        juce::MemoryBlock state;
        source->getStateInformation (state);
        CHECK (state.getSize() > 0);
        for (int mode : { 0, 1, 2 })
        {
            auto trial = std::make_unique<ErraSynthAudioProcessor>();
            auto restore = [&] { trial->setStateInformation (state.getData(), (int) state.getSize()); };
            if (mode == 2) restore();
            trial->setRateAndBufferSizeDetails (48000, 64);
            trial->prepareToPlay (48000, 64);
            if (mode == 1) restore();
            if (mode == 0) CHECK (trial->importPreset (preset.getFile()));
            auto& controls = trial->engine().getControls();
            auto* level = controls.at ("osc_1_level");
            CHECK (level->value() == 0.f);
            juce::MidiBuffer midi;
            midi.addEvent (juce::MidiMessage::noteOn (1, 60, 0.8f), 0);
            juce::AudioBuffer<float> audio (2, 64);
            auto render = [&] {
                audio.clear();
                trial->processBlock (audio, midi);
                midi.clear();
            };
            for (int block = 0; block < 8; ++block)
            {
                render();
                CHECK (audio.getMagnitude (0, 64) < 1.e-6f);
            }
            CHECK (controls.at ("filter_1_cutoff")->output()->buffer[0][0] == 75.f);
            auto* lane = trial->findBridge ("osc_1_level");
            CHECK (lane);
            lane->setValue (0.8f);
            render();
            const auto moving = level->output()->buffer[0][0];
            CHECK (moving > 0.f && moving < level->value());
            for (int block = 0; block < 32; ++block) render();
            CHECK (audio.getMagnitude (0, 64) > 1.e-5f);
        }
        std::puts ("PASS silent oscillator on immediate import and both host restores, live automation still ramps");
    }
    auto processor = std::make_unique<ErraSynthAudioProcessor>();
    auto& p = *processor;
    p.setRateAndBufferSizeDetails (48000, 512);
    p.prepareToPlay (48000, 512);
    {
        juce::TemporaryFile dump (".wav");
        juce::AudioBuffer<float> rendered;
        CHECK (p.renderLoadedNote (0.25, 60, 0.8f, dump.getFile(), rendered));
        CHECK (! p.isSuspended() && rendered.getNumSamples() == 12000);
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatReader> reader (
            wav.createReaderFor (dump.getFile().createInputStream().release(), true));
        CHECK (reader && reader->lengthInSamples == 12000 && reader->sampleRate == 48000);
        p.suspendProcessing (true);
        CHECK (! p.renderLoadedNote (0.1, 60, 0.8f, dump.getFile().getChildFile ("invalid.wav"), rendered));
        CHECK (p.isSuspended() && dump.getFile().existsAsFile());
        p.suspendProcessing (false);
        std::puts ("PASS WAV export, failure handling and prior suspension");
    }
    auto save = [&] { juce::MemoryBlock data; p.getStateInformation (data); return data; };
    auto load = [&] (const juce::MemoryBlock& data) {
        p.setStateInformation (data.getData(), (int) data.getSize());
    };
    auto* creator = p.engine().getWavetableCreator (0);
    CHECK (creator != nullptr);
    {
        auto& controls = errasynth_control::controlsOf (p);
        std::vector<errasynth_control::ParameterChange> edits;
        for (auto key : { "osc_1_wave_frame", "osc_2_wave_frame" })
            edits.push_back ({key, controls.at (key)->value(), 97, 0});
        for (bool throws : { false, true })
        {
            int calls = 0;
            auto failure = errasynth_control::editParameters (p, edits,
                [&] (const std::string& key, float v, float& out) {
                    const bool ok = errasynth_control::writeControl (p, key, v, out);
                    if (++calls != 2) return ok;
                    if (throws) throw 1;
                    return false;
                });
            CHECK (calls == 4 && failure.find ("restored") != std::string::npos);
            for (const auto& item : edits)
                CHECK (controls.at (item.name)->value() == item.before);
        }
        std::puts ("PASS strict batch rollback after false return and exception");
    }
    {
        auto* line = p.engine().getLfoSource (0);
        CHECK (line != nullptr);
        auto previous = line->stateToJson();
        auto changed = previous;
        changed["name"] = "interrupted";
        auto error = errasynth_control::editLfo (p, *line, [&] {
            line->jsonToState (changed);
            throw 1;
        });
        CHECK (error.find ("restored previous") != std::string::npos);
        CHECK (previous == line->stateToJson());
        std::puts ("PASS interrupted LFO edit rollback");
    }
    {
        const auto clean = save();
        juce::TemporaryFile originalWav (".wav");
        juce::AudioBuffer<float> audio;
        CHECK (p.renderLoadedNote (0.25, 64, 0.8f, originalWav.getFile(), audio));
        CHECK (audio.getMagnitude (0, audio.getNumSamples()) > 0.001f);
        CHECK (p.loadSampleFile (originalWav.getFile(), "Embedded048").isEmpty());
        nlohmann::json table;
        CHECK (fxp2vital::wavetableToJson (originalWav.getFile(), "Table048", table));
        creator->jsonToState (table);
        const auto sampleState = p.engine().getSample()->stateToJson();
        const auto waveState = creator->stateToJson();
        const auto imported = save();
        load (clean);
        CHECK (creator->stateToJson() != waveState && p.engine().getSample()->stateToJson() != sampleState);
        CHECK (originalWav.getFile().deleteFile());
        load (imported);
        CHECK (creator->stateToJson() == waveState);
        auto reloaded = p.engine().getSample()->stateToJson();
        auto expected = sampleState;
        for (auto key : { "samples", "samples_stereo" })
        {
            juce::MemoryOutputStream a, b;
            CHECK (juce::Base64::convertFromBase64 (a, expected.at (key).get<std::string>()));
            CHECK (juce::Base64::convertFromBase64 (b, reloaded.at (key).get<std::string>()));
            CHECK (a.getDataSize() == b.getDataSize() && a.getDataSize() == 2u * audio.getNumSamples());
            juce::MemoryInputStream left (a.getData(), a.getDataSize(), false);
            juce::MemoryInputStream right (b.getData(), b.getDataSize(), false);
            int peakError = 0;
            while (! left.isExhausted())
                peakError = std::max (peakError, std::abs (left.readShort() - right.readShort()));
            std::printf ("%s peak PCM difference %d\n", key, peakError);
            CHECK (peakError <= 1); // Re-encoding float PCM truncates toward zero.
            expected.erase (key);
            reloaded.erase (key);
        }
        CHECK (expected == reloaded);
        load (clean);
        std::puts ("PASS embedded sample and wavetable without original WAV");
    }
    const auto before = creator->stateToJson();
    for (bool paused : { false, true })
    {
        p.suspendProcessing (paused);
        auto error = errasynth_control::editWave (p, *creator, [&] {
            creator->setName ("interrupted edit");
            throw 1;
        });
        CHECK (error.find ("restored previous") != std::string::npos);
        CHECK (p.isSuspended() == paused && creator->stateToJson() == before);
    }
    p.suspendProcessing (false);
    std::puts ("PASS interrupted wave edit rollback and suspension");
    auto start = save();
    CHECK (start.getSize() > 0);
    load (start);
    start = save(); // baseline after initial engine normalisation
    const int original = p.notePattern().length;
    p.beginUndoGesture();
    p.notePattern().length = original / 2;
    p.endUndoGesture();
    p.commitUndoPoint();
    CHECK (p.canUndo());
    auto edited = save();
    const int pos = p.undoPosition();
    auto broken = edited;
    static_cast<char*> (broken.getData())[0] = '!';
    load (broken);
    CHECK (save() == edited && p.undoPosition() == pos && p.canUndo());
    broken = edited;
    broken.setSize (broken.getSize() - 1);
    load (broken);
    CHECK (save() == edited && p.canUndo());
    CHECK (p.undo() && p.notePattern().length == original);
    CHECK (p.redo() && p.notePattern().length == original / 2);
    std::puts ("PASS failed restores and undo/redo");
    for (int i = 0; i < 100; ++i)
    {
        const auto& expected = (i % 2 == 0 ? start : edited);
        load (expected);
        CHECK (save() == expected);
        CHECK (! p.canUndo() && ! p.canRedo() && ! p.isSuspended());
    }
    auto project = [] (const juce::String& engine, const juce::String& rack) {
        juce::MemoryOutputStream out;
        out.writeString (engine);
        out.writeString (rack);
        return out.getMemoryBlock();
    };
    juce::MemoryInputStream input (edited, false);
    const auto engine = input.readString();
    const auto wasm = juce::File (__FILE__).getParentDirectory().getParentDirectory()
                      .getChildFile ("faust/out/lofi_tape/lofi_tape.wasm");
    CHECK (wasm.existsAsFile());
    {
        // Use UTF-8 for each input independently, including the companion JSON.
        const auto suffix = juce::String::fromUTF8 ("-\xe8\xaf\x95\xe7\x94\xa8");
        juce::TemporaryFile binary (suffix + ".wasm"), metadata (suffix + ".json");
        const auto sidecar = wasm.withFileExtension ("json");
        CHECK (wasm.copyFileTo (binary.getFile()));
        CHECK (sidecar.copyFileTo (metadata.getFile()));
        for (bool unicodeWasm : { false, true })
        {
            const auto& bin = unicodeWasm ? binary.getFile() : wasm;
            const auto& meta = unicodeWasm ? sidecar : metadata.getFile();
            auto module = std::make_unique<errasynth::UserModuleHost>();
            CHECK (module->loadFromFile (bin.getFullPathName().toStdString(),
                                         meta.getFullPathName().toStdString()));
            CHECK (module->sourcePath() == bin.getFullPathName().toStdString());
        }
       #if JUCE_WINDOWS
        const auto w = wasm.getFullPathName().toStdString();
        const auto j = sidecar.getFullPathName().toStdString();
        auto host = std::make_unique<errasynth::UserModuleHost>();
        CHECK (host->loadFromFile (w, j));
        for (const std::string& bad : { std::string ("\0x", 2), std::string ("\xff"),
                                       std::string ("\xe2\x82"), std::string ("\xed\xa0\x80"),
                                       std::string ("\xc0\xaf") })
        {
            for (bool badWasm : { false, true })
            {
                // A bad path must neither escape as an exception nor resolve
                // to the valid prefix and replace an already loaded module.
                try
                {
                    CHECK (! host->loadFromFile (badWasm ? w + bad : w, badWasm ? j : j + bad));
                }
                catch (const std::exception&) { CHECK (false); }
                CHECK (! host->lastError().empty() && host->sourcePath() == w);
            }
        }
        CHECK (host->loadFromFile (w, j));
       #endif
        std::puts ("PASS Unicode module and metadata paths");
    }
    const auto rack = juce::String ("{\"version\":1,\"modules\":[{\"path\":")
                    + juce::JSON::toString (juce::var (wasm.getFullPathName())) + "}]}";
    load (project (engine, rack));
    p.notePattern().length = original;
    p.commitUndoPoint();
    const auto withRack = save();
    juce::MemoryInputStream checkRack (withRack, false);
    checkRack.readString();
    CHECK (checkRack.readString().contains ("lofi_tape"));
    load (project ("{", ""));
    CHECK (save() == withRack && p.canUndo());
    load (project (engine, "{"));
    CHECK (save() == withRack && p.canUndo());
    auto truncatedPattern = project (engine, "");
    const char incomplete[] = "2;len=384;swing=0.000;n=2;0,60,0.800,24;";
    truncatedPattern.append (incomplete, sizeof incomplete);
    load (truncatedPattern);
    CHECK (save() == withRack && p.canUndo());
    p.suspendProcessing (true);
    auto future = juce::JSON::parse (engine);
    future.getDynamicObject()->setProperty ("synth_version", "999999.9.9");
    load (project (juce::JSON::toString (future), ""));
    CHECK (save() == withRack && p.canUndo() && p.isSuspended());
    p.suspendProcessing (false);
    std::puts ("PASS live WASM rack retained after rejected states");
    const auto absent = wasm.getSiblingFile ("__missing_048__.wasm").getFullPathName();
    const auto mixed = juce::String (R"({"version":1,"modules":[{"path":)")
        + juce::JSON::toString (juce::var (absent))
        + R"(,"name":"Lost","slot":3,"params":{"/test":0.375},"extra":42},{"path":)"
        + juce::JSON::toString (juce::var (wasm.getFullPathName())) + R"(,"slot":1}]})";
    load (project (engine, mixed));
    auto pending = p.missingUserModules();
    CHECK (pending.size() == 1 && pending.front().slot == 3);
    const auto partial = save();
    load (project (engine, ""));
    CHECK (p.missingUserModules().empty());
    load (partial);
    pending = p.missingUserModules();
    CHECK (pending.size() == 1 && pending.front().position == 0);
    CHECK (pending.front().params.size() == 1 && pending.front().params.front().second == 0.375f);
    CHECK (pending.front().savedEntry.contains (R"("extra":42)") && save() == partial);
    CHECK (p.relocateMissingUserModule (absent, wasm).startsWith ("relocated"));
    CHECK (p.missingUserModules().empty());
    const auto fixed = save();
    juce::MemoryInputStream fixedStream (fixed, false);
    fixedStream.readString();
    const auto fixedRack = fixedStream.readString();
    CHECK (! fixedRack.contains ("__missing_048__"));
    CHECK (fixedRack.contains (R"("slot":3)") && fixedRack.contains (R"("slot":1)"));
    CHECK (fixedRack.indexOf (R"("slot":3)") < fixedRack.indexOf (R"("slot":1)"));
    load (partial);
    p.discardMissingUserModule (absent);
    const auto discarded = save();
    load (partial);
    CHECK (p.missingUserModules().size() == 1);
    load (discarded);
    CHECK (p.missingUserModules().empty());
    const auto twins = mixed.replace (juce::JSON::toString (juce::var (wasm.getFullPathName())),
                                      juce::JSON::toString (juce::var (absent)));
    load (project (engine, twins));
    CHECK (p.missingUserModules().size() == 2);
    p.discardMissingUserModule (absent, 1);
    CHECK (p.missingUserModules().size() == 1 && p.missingUserModules().front().slot == 3);
    CHECK (p.relocateMissingUserModule (absent, wasm, 1) == "no such missing module");
    std::puts ("PASS missing rack round-trip, relocation order, slot and discard");
    {
        auto* chain = p.getUserModuleChain();
        CHECK (chain);
        const auto lost = mixed.replace (R"("slot":3)", R"("slot":0)");
        auto add = [&] {
            auto host = std::make_unique<errasynth::UserModuleHost>();
            if (! host->loadFromFile (wasm.getFullPathName().toStdString(),
                                      wasm.withFileExtension ("json").getFullPathName().toStdString()))
                return -1;
            return chain->addModule (std::move (host));
        };
        auto play = [&] {
            juce::AudioBuffer<float> audio (2, 256);
            juce::MidiBuffer midi;
            midi.addEvent (juce::MidiMessage::noteOn (1, 60, 0.7f), 0);
            for (int i = 0; i < 8; ++i)
            {
                audio.clear();
                p.processBlock (audio, midi);
                midi.clear();
            }
        };
        const std::string dest = "user_mod_1_param_2";
        load (project (engine, lost));
        CHECK (p.setControlValue (dest, 0.77f));
        play();
        CHECK (add() >= 0);
        play();
        CHECK (chain->modules().back().second->slot() == 2);
        CHECK (p.relocateMissingUserModule (absent, wasm).startsWith ("relocated"));
        play();
        auto order = chain->modules();
        CHECK (order.size() == 3 && order[0].second->slot() == 0 && order[1].second->slot() == 1);
        CHECK (std::abs (order[0].second->parameterValue (1) - 0.77f) < 0.001f);
        CHECK (p.setControlValue (dest, 0.55f));
        play();
        CHECK (std::abs (order[0].second->parameterValue (1) - 0.55f) < 0.001f);
        CHECK (std::abs (order[2].second->parameterValue (1) - 0.4f) < 0.001f);

        // A pre-existing collision must not silently move the missing card
        // to a different automation lane or erase the live card's route.
        load (project (engine, lost.replace (R"("slot":1)", R"("slot":0)")));
        CHECK (p.connectModulation ("lfo_1", dest) > 0);
        CHECK (p.relocateMissingUserModule (absent, wasm).contains ("slot unavailable"));
        CHECK (p.missingUserModules().size() == 1 && chain->ownedModuleCount() == 1);
        p.discardMissingUserModule (absent);
        CHECK (p.disconnectModulation ("lfo_1", dest));

        load (project (engine, lost));
        const int slot = p.connectModulation ("lfo_1", dest);
        CHECK (slot > 0);
        CHECK (p.setControlValue ("modulation_" + std::to_string (slot) + "_bypass", 1.f));
        p.discardMissingUserModule (absent);
        CHECK (! p.disconnectModulation ("lfo_1", dest));
        CHECK (add() >= 0 && chain->modules().back().second->slot() == 0);
        std::puts ("PASS reserved automation slots, exact repair, collision and orphan route cleanup");

#if ERRA_EXPLICIT_SLOT_WRITES
        load (project (engine, lost));
        CHECK (p.setControlValue (dest, 0.f));
        play();
        const auto zero = save();
        CHECK (p.relocateMissingUserModule (absent, wasm).startsWith ("relocated"));
        play();
        CHECK (chain->modules().front().second->parameterValue (1) == 0.f);
        load (zero);
        CHECK (p.missingUserModules().front().savedEntry.contains (R"("extra":42)"));
        CHECK (p.relocateMissingUserModule (absent, wasm).startsWith ("relocated"));
        play();
        CHECK (chain->modules().front().second->parameterValue (1) == 0.f);
        juce::MemoryInputStream found (zero, false);
        const auto savedEngine = found.readString();
        const auto returned = found.readString().replace (juce::JSON::toString (juce::var (absent)),
                                                          juce::JSON::toString (juce::var (wasm.getFullPathName())));
        load (project (savedEngine, returned));
        play();
        CHECK (p.missingUserModules().empty());
        CHECK (chain->modules().front().second->parameterValue (1) == 0.f);
        std::puts ("PASS explicit zero while missing, manual and automatic module recovery");
#endif
    }
    p.releaseResources();
    std::puts ("PASS 100 alternating project restores");
    // Parameter slots stay with their modules across moves and host restarts.
    {
        auto chain = std::make_unique<errasynth::WasmModuleChain>();
        chain->prepare (48000, 256, 1);
        auto add = [&] (int slot, int index = -1)
        {
            auto module = std::make_unique<errasynth::UserModuleHost>();
            if (! module->loadFromFile (wasm.getFullPathName().toStdString(),
                                        wasm.withFileExtension ("json").getFullPathName().toStdString()))
                return -1;
            return chain->addModule (std::move (module), index, slot);
        };
        juce::AudioBuffer<float> dry (2, 128), wet (2, 128);
        dry.clear();
        dry.setSample (0, 0, 0.5f);
        auto tick = [&] { chain->process (dry.getArrayOfReadPointers(), wet.getArrayOfWritePointers(), 128); };
        const int first = add (0);
        CHECK (first >= 0);
        tick();
        const int second = add (2);
        CHECK (second >= 0);
        // One active module and one pending insertion at the rate change.
        chain->prepare (44100, 128, 1);
        tick();
        CHECK (chain->activeModuleIds() == std::vector<int> ({first, second}));
        CHECK (chain->moveModule (second, 0));
        tick();
        CHECK (chain->activeModuleIds() == std::vector<int> ({second, first}));
        chain->prepare (96000, 256, 1);
        chain->setParameter (0, 1, 0.67f);
        chain->setParameter (2, 1, 0.23f);
        tick();
        const auto modules = chain->modules();
        CHECK (modules.size() == 2 && modules[0].first == second && modules[1].first == first);
        CHECK (std::abs (modules[0].second->parameterValue (1) - 0.23f) < 0.001f);
        CHECK (std::abs (modules[1].second->parameterValue (1) - 0.67f) < 0.001f);
        CHECK (chain->removeModule (first));
        chain->prepare (48000, 128, 1);
        for (int i = 0; i < 24; ++i) tick();
        CHECK (chain->collectGarbage() == 1);
        CHECK (chain->activeModuleIds() == std::vector<int> {second});
        // The module cannot prepare above its maximum block size. Pass
        // through dry audio until the host provides a supported format.
        chain->prepare (48000, 8193, 1);
        CHECK (! chain->lastError().empty());
        wet.clear();
        tick();
        CHECK (wet.getSample (0, 0) == 0.5f);
        chain->prepare (48000, 128, 1);
        tick();
        CHECK (chain->activeModuleIds() == std::vector<int> {second});
        CHECK (chain->modules().front().second->isPrepared());
        CHECK (wet.getMagnitude (0, 0, 128) > 0.f);
        CHECK (std::memcmp (wet.getReadPointer (0), dry.getReadPointer (0), 128 * sizeof (float)) != 0);
        std::puts ("PASS rack restart, queued add, reorder, slot automation, removal and recovery");

        // Delay garbage collection as a busy editor would. The detached
        // leading card is still in the API list, but has left the audio list.
        const int a = add (1), b = add (3);
        CHECK (a >= 0 && b >= 0);
        for (int i = 0; i < 24; ++i) tick();
        CHECK (chain->removeModule (second));
        for (int i = 0; i < 24; ++i) tick();
        CHECK (chain->ownedModuleCount() == 3);
        CHECK (chain->activeModuleIds() == std::vector<int> ({a, b}));
        CHECK (chain->moveModule (b, 1));
        tick();
        CHECK (chain->activeModuleIds() == std::vector<int> ({b, a}));
        const int front = add (5, 1);
        CHECK (front >= 0);
        tick();
        CHECK (chain->activeModuleIds() == std::vector<int> ({front, b, a}));
        CHECK (chain->moveModule (front, 3));
        CHECK (chain->collectGarbage() == 1);
        const int reused = add (2, 1);
        CHECK (reused >= 0);
        chain->setParameter (2, 1, 0.81f);
        chain->setParameter (3, 1, 0.19f);
        tick();
        CHECK (chain->activeModuleIds() == std::vector<int> ({b, reused, a, front}));
        const auto ordered = chain->modules();
        CHECK (ordered.size() == 4 && ordered[0].first == b && ordered[1].first == reused
               && ordered[2].first == a && ordered[3].first == front);
        CHECK (std::abs (ordered[0].second->parameterValue (1) - 0.19f) < 0.001f);
        CHECK (std::abs (ordered[1].second->parameterValue (1) - 0.81f) < 0.001f);
        std::puts ("PASS audio order across delayed collection, move, insertion and slot reuse");

        CHECK (chain->removeModule (front));
        for (int i = 0; i < 24; ++i) tick();
        juce::WaitableEvent reading, collecting (true);
        std::atomic<bool> finished { false }, timedOut { false };
        std::vector<int> snapshot;
        std::thread reader ([&] {
            chain->visitOwnedModules ([&] (const errasynth::UserModuleHost& host) {
                reading.signal();
                if (! collecting.wait (3000)) timedOut.store (true);
                snapshot.push_back (host.id());
                if (snapshot.size() == 4) finished.store (true);
            });
        });
        const bool started = reading.wait (3000);
        tick(); // the audio thread must not wait for the project reader
        collecting.signal();
        const auto freed = chain->collectGarbage();
        const bool coherent = finished.load();
        reader.join();
        CHECK (started && ! timedOut.load() && coherent && freed == 1);
        CHECK (snapshot == std::vector<int> ({b, reused, a, front}));
        CHECK (chain->activeModuleIds() == std::vector<int> ({b, reused, a}));
        std::puts ("PASS concurrent project traversal, audio processing and deferred collection");
    }
    // A host can write automation before the queued module sees its first block.
    {
        auto synth = std::make_unique<ErraSynthAudioProcessor>();
        synth->setRateAndBufferSizeDetails (48000, 256);
        synth->prepareToPlay (48000, 256);
        auto host = std::make_unique<errasynth::UserModuleHost>();
        CHECK (host->loadFromFile (wasm.getFullPathName().toStdString(),
                                   wasm.withFileExtension ("json").getFullPathName().toStdString()));
        CHECK (synth->getUserModuleChain()->addModule (std::move (host), -1, 0) >= 0);
        auto* drive = synth->findBridge ("user_mod_1_param_2");
        CHECK (drive);
        auto renderModule = [&] (bool trigger = true)
        {
            juce::AudioBuffer<float> audio (2, 256);
            juce::MidiBuffer midi;
            if (trigger)
                midi.addEvent (juce::MidiMessage::noteOn (1, 60, 0.8f), 0);
            for (int block = 0; block < 16; ++block)
            {
                audio.clear();
                synth->processBlock (audio, midi);
                midi.clear();
            }
        };
        auto savedDrive = [&] (juce::MemoryBlock& state)
        {
            state.reset();
            synth->getStateInformation (state);
            juce::MemoryInputStream stream (state, false);
            stream.readString();
            const auto modules = juce::JSON::parse (stream.readString())["modules"];
            if (modules.size() != 1 || ! modules[0]["params"].hasProperty ("/LofiTape/drive"))
                return -1.f;
            return (float) modules[0]["params"]["/LofiTape/drive"];
        };
        auto liveDrive = [&]()
        {
            const auto rack = synth->getUserModuleChain()->modules();
            return rack.size() == 1 ? rack.front().second->pendingValue (1) : -1.f;
        };
        auto readDrive = [&] (juce::MemoryBlock& state)
        {
            renderModule();
            const float base = savedDrive (state);
            return std::abs (base - liveDrive()) < 0.001f ? base : -1.f;
        };
        juce::MemoryBlock saved, after;
        CHECK (std::abs (savedDrive (after) - 0.4f) < 0.001f);
#if ERRA_EXPLICIT_SLOT_WRITES
        // Unclaimed zero, explicitly automated zero and the last value of
        // the previous rack all share the same engine control.
        juce::MemoryBlock defaults, zero, direct;
        CHECK (std::abs (readDrive (defaults) - 0.4f) < 0.001f);
        drive->setValue (0.f);
        CHECK (std::abs (savedDrive (zero)) < 0.001f);
        CHECK (std::abs (readDrive (after)) < 0.001f);
        drive->setValue (0.76f);
        CHECK (std::abs (readDrive (after) - 0.76f) < 0.001f);
        auto restore = [&] (const juce::MemoryBlock& state)
        {
            synth->setStateInformation (state.getData(), (int) state.getSize());
        };
        restore (defaults);
        CHECK (std::abs (readDrive (after) - 0.4f) < 0.001f);
        CHECK (synth->setControlValue ("user_mod_1_param_2", 0.f));
        CHECK (std::abs (readDrive (after)) < 0.001f);
        restore (defaults);
        CHECK (std::abs (readDrive (after) - 0.4f) < 0.001f);
        restore (zero);
        CHECK (std::abs (readDrive (after)) < 0.001f);
        drive->setValue (0.76f);
        CHECK (std::abs (readDrive (after) - 0.76f) < 0.001f);
        restore (defaults);
        drive->setValue (0.76f);
        CHECK (std::abs (savedDrive (after) - 0.76f) < 0.001f);
        CHECK (std::abs (readDrive (after) - 0.76f) < 0.001f);
        restore (defaults);
        CHECK (std::abs (readDrive (after) - 0.4f) < 0.001f);
        synth->getUserModuleChain()->modules().front().second->setParameter (1, 0.64f);
        CHECK (std::abs (readDrive (direct) - 0.64f) < 0.001f);
        drive->setValue (0.27f);
        CHECK (std::abs (readDrive (after) - 0.27f) < 0.001f);
        restore (direct);
        CHECK (std::abs (readDrive (after) - 0.64f) < 0.001f);
        std::puts ("PASS explicit zero, unrendered writes, direct defaults and reused project slots");

        // The previous occupant had automation. A direct edit must survive a
        // round trip without changing the live control as a side effect of save.
        drive->setValue (0.92f);
        CHECK (std::abs (readDrive (after) - 0.92f) < 0.001f);
        auto* instance = synth->getUserModuleChain()->modules().front().second;
        instance->setParameter (1, 0.36f);
        instance->setParameter (0, 1.f); // bypass
        CHECK (std::abs (readDrive (direct) - 0.36f) < 0.001f);
        CHECK (std::abs (drive->getValue() - 0.92f) < 0.001f);
        restore (defaults);
        restore (direct);
        CHECK (std::abs (readDrive (after) - 0.36f) < 0.001f);
        CHECK (synth->getUserModuleChain()->modules().front().second->pendingValue (0) == 1.f);

        // An old project can have the up-to-date base in the engine and an
        // older address copy. Even a save before audio resumes must retain it.
        restore (defaults);
        juce::MemoryInputStream legacy (defaults, false);
        auto doc = nlohmann::json::parse (legacy.readString().toStdString());
        doc["settings"]["user_mod_1_param_2"] = 0.82f;
        const auto oldProject = project (juce::String (doc.dump()), legacy.readString());
        restore (oldProject);
        CHECK (std::abs (savedDrive (after) - 0.82f) < 0.001f);
        CHECK (std::abs (readDrive (after) - 0.82f) < 0.001f);
        restore (defaults);
        std::puts ("PASS direct module edit, bypass, and immediate resave of legacy automation");
#else
        std::puts ("SKIP explicit slot writes require the current Vital patch");
#endif
        drive->setValue (0.73f);
        CHECK (std::abs (readDrive (saved) - 0.73f) < 0.001f);
        for (int rate : { 44100, 96000, 48000 })
        {
            drive->setValue (0.12f);
            CHECK (std::abs (readDrive (after) - 0.12f) < 0.001f);
            synth->releaseResources();
            synth->setRateAndBufferSizeDetails (rate, 256);
            synth->prepareToPlay (rate, 256);
            // A project reload would silently replace a dropped module. Verify
            // that the original slot still follows the DAW before restoring.
            drive->setValue (0.57f);
            CHECK (std::abs (readDrive (after) - 0.57f) < 0.001f);
            CHECK (synth->getUserModuleChain()->activeModuleCount() == 1);
            synth->setStateInformation (saved.getData(), (int) saved.getSize());
            CHECK (std::abs (drive->getValue() - 0.73f) < 0.001f);
            CHECK (std::abs (readDrive (after) - 0.73f) < 0.001f);
        }
        synth->releaseResources();
        synth = std::make_unique<ErraSynthAudioProcessor>();
        synth->setStateInformation (saved.getData(), (int) saved.getSize());
        synth->setRateAndBufferSizeDetails (44100, 256);
        synth->prepareToPlay (44100, 256);
        drive = synth->findBridge ("user_mod_1_param_2");
        CHECK (drive != nullptr);
        drive->setValue (0.42f);
        CHECK (std::abs (readDrive (after) - 0.42f) < 0.001f);
        CHECK (synth->getUserModuleChain()->activeModuleCount() == 1);

        // Both snapshots own one module. At a host callback boundary we may
        // see the old or new rack, or processing suspended, never a dry gap.
        CHECK (! synth->isSuspended());
        std::atomic<bool> done { false }, observed { false }, gap { false };
        std::thread observer ([&] {
            while (! done.load())
            {
                {
                    const juce::ScopedLock lock (synth->getCallbackLock());
                    if (! synth->isSuspended() && synth->getUserModuleChain()->ownedModuleCount() != 1)
                        gap.store (true);
                    observed.store (true);
                }
                std::this_thread::yield();
            }
        });
        while (! observed.load()) std::this_thread::yield();
        for (int i = 0; i < 4; ++i)
        {
            const auto& snapshot = i % 2 ? after : saved;
            synth->setStateInformation (snapshot.getData(), (int) snapshot.getSize());
        }
        done.store (true);
        observer.join();
        CHECK (! gap.load() && ! synth->isSuspended());
        CHECK (std::abs (readDrive (after) - 0.42f) < 0.001f);
        std::puts ("PASS first-block module automation and rack restore across sample rates");

        // A playing LFO changes the DSP value, never the project base. An
        // unrelated undo must not replace a live module and lose its history.
        const std::string destination = "user_mod_1_param_2";
        const int link = synth->connectModulation ("lfo_1", destination);
        CHECK (link > 0);
        const auto prefix = "modulation_" + std::to_string (link);
        CHECK (synth->setControlValue (prefix + "_amount", 0.5f));
        CHECK (synth->setControlValue (prefix + "_bipolar", 0.f));
        auto moduleId = [&]()
        {
            const auto rack = synth->getUserModuleChain()->modules();
            return rack.size() == 1 ? rack.front().first : -1;
        };
        const auto id = moduleId();
        CHECK (id >= 0);
        renderModule();
        const float first = liveDrive();
        CHECK (std::abs (savedDrive (after) - 0.42f) < 0.001f);
        synth->commitUndoPoint();
        synth->beginUndoGesture();
        CHECK (synth->setControlValue ("osc_1_wave_frame", 37.f));
        synth->endUndoGesture();
        synth->commitUndoPoint();
        renderModule (false); // let the LFO advance without retriggering
        CHECK (std::abs (liveDrive() - first) > 0.001f);
        CHECK (std::abs (savedDrive (after) - 0.42f) < 0.001f);
        CHECK (synth->undo() && moduleId() == id);
        renderModule();
        CHECK (synth->redo() && moduleId() == id);
        renderModule();
        synth->disconnectModulation ("lfo_1", destination);
        CHECK (std::abs (savedDrive (after) - 0.42f) < 0.001f);
        CHECK (std::abs (readDrive (after) - 0.42f) < 0.001f);
        drive->setValue (0.f);
        CHECK (std::abs (savedDrive (after)) < 0.001f);
        CHECK (std::abs (readDrive (after)) < 0.001f);
        synth->releaseResources();
        std::puts ("PASS modulated module base, stable instance on unrelated undo/redo and disconnect");
    }
    // Hosts may restore the project or automate parameters before the first prepare.
    {
        auto early = std::make_unique<ErraSynthAudioProcessor>();
        auto* unison = early->findBridge ("osc_1_unison_voices");
        auto* chorus = early->findBridge ("chorus_on");
        CHECK (unison && chorus);
        unison->setValue (1.f);
        chorus->setValue (1.f);
        early->setRateAndBufferSizeDetails (48000, 256);
        early->prepareToPlay (48000, 256);
        CHECK (unison->getValue() == 1.f && chorus->getValue() == 1.f);
        early->engine().getWavetableCreator (0)->initPredefinedWaves();
        const auto frames = early->engine().getWavetable (0)->getAllData()->num_frames;
        CHECK (frames > 1);
        juce::MemoryBlock saved;
        early->getStateInformation (saved);
        early->releaseResources();
        early.reset();

        auto restored = std::make_unique<ErraSynthAudioProcessor>();
        restored->setStateInformation (saved.getData(), (int) saved.getSize());
        for (int rate : { 48000, 44100 })
        {
            restored->setRateAndBufferSizeDetails (rate, 128);
            restored->prepareToPlay (rate, 128);
            CHECK (restored->findBridge ("osc_1_unison_voices")->getValue() == 1.f);
            CHECK (restored->findBridge ("chorus_on")->getValue() == 1.f);
            CHECK (restored->engine().getWavetable (0)->getAllData()->num_frames == frames);
            restored->releaseResources();
        }
        std::puts ("PASS parameters and wavetable restored before first prepare survive rate changes");
    }
    {
        auto synth = std::make_unique<ErraSynthAudioProcessor>();
        synth->setRateAndBufferSizeDetails (48000, 128);
        synth->prepareToPlay (48000, 128);
        const int rack = synth->connectModulation ("lfo_1", "user_mod_1_param_2");
        const int kept = synth->connectModulation ("lfo_2", "delay_dry_wet");
        CHECK (rack > 0 && kept > rack);
        const auto amount = "modulation_" + std::to_string (kept) + "_amount";
        CHECK (synth->setControlValue (amount, -0.27f));
        for (bool embedded : {true, false})
        {
            juce::TemporaryFile preset (".errasynth");
            juce::String note;
            if (embedded)
                CHECK (preset.getFile().replaceWithText (synth->engine().stateToStringForFile ({}, note)));
            else
                CHECK (synth->savePreset (preset.getFile()));
            const auto doc = nlohmann::json::parse (preset.getFile().loadFileAsString().toStdString());
            const auto& links = doc.at ("settings").at ("modulations");
            CHECK (links.size() == vital::kMaxModulationConnections);
            CHECK (links[rack - 1]["source"] == "" && links[rack - 1]["destination"] == "");
            CHECK (links[kept - 1]["destination"] == "delay_dry_wet");
            auto other = std::make_unique<ErraSynthAudioProcessor>();
            other->setRateAndBufferSizeDetails (48000, 128);
            other->prepareToPlay (48000, 128);
            CHECK (other->importPreset (preset.getFile()));
            CHECK (other->engine().getConnectionIndex ("lfo_2", "delay_dry_wet") == kept - 1);
            CHECK (other->engine().getConnectionIndex ("lfo_1", "user_mod_1_param_2") < 0);
            CHECK (std::abs (other->engine().getControls().at (amount)->value() + 0.27f) < 1.e-5f);
            other->releaseResources();
        }
        CHECK (synth->engine().getConnectionIndex ("lfo_1", "user_mod_1_param_2") == rack - 1);
        synth->releaseResources();
        std::puts ("PASS module route stripped in place, native save and embedded snapshot reload");
    }
    {
        auto synth = std::make_unique<ErraSynthAudioProcessor>();
        synth->setRateAndBufferSizeDetails (48000, 128);
        synth->prepareToPlay (48000, 128);
        const std::string key = "osc_1_wave_frame";
        auto raw = [&] { return synth->engine().getControls().at (key)->value(); };
        juce::TemporaryFile preset (".errasynth");
        CHECK (synth->setControlValue (key, 93.f) && synth->savePreset (preset.getFile()));
        CHECK (synth->setControlValue (key, 15.f));
        juce::MessageManager::getInstance()->runDispatchLoopUntil (300);
        CHECK (synth->setControlValue (key, 48.f));
        CHECK (synth->importPreset (preset.getFile()) && raw() == 93.f);
        CHECK (synth->undo() && raw() == 48.f);
        CHECK (synth->undo() && raw() == 15.f);
        CHECK (synth->redo() && raw() == 48.f);
        juce::MessageManager::getInstance()->runDispatchLoopUntil (300);
        // An idle settle timer must not commit unrelated host automation.
        const auto position = synth->undoPosition();
        synth->findBridge (key)->setValue (0.5f);
        CHECK (raw() != 48.f);
        juce::MessageManager::getInstance()->runDispatchLoopUntil (350);
        CHECK (synth->undoPosition() == position && synth->canRedo());
        CHECK (synth->redo() && raw() == 93.f);
        // Automation since the last plugin edit must be in the live patch
        // restored by undo, including when the next import matches that old entry.
        auto* lane = synth->findBridge (key);
        juce::MessageManager::getInstance()->runDispatchLoopUntil (350);
        lane->setValue (lane->convertToPluginValue (39.f));
        CHECK (raw() == 39.f);
        const int previous = synth->undoPosition();
        CHECK (synth->importPreset (preset.getFile()) && raw() == 93.f);
        CHECK (synth->undoPosition() == previous + 1);
        CHECK (synth->undo() && raw() == 39.f);
        CHECK (synth->redo() && raw() == 93.f);
        std::puts ("PASS preset undo captures live host automation before import");
        synth->releaseResources();
        std::puts ("PASS rapid edit then preset undo/redo and idle automation after settle");
    }
    // A host can restore a snapshot before the pending disconnect reaches processBlock.
    {
        auto synth = std::make_unique<ErraSynthAudioProcessor>();
        synth->setRateAndBufferSizeDetails (48000, 256);
        synth->prepareToPlay (48000, 256);
        auto sibling = std::make_unique<ErraSynthAudioProcessor>();
        sibling->setRateAndBufferSizeDetails (44100, 128);
        sibling->prepareToPlay (44100, 128);
        const std::string target = "env_1_sustain";
        const std::string macro = "macro_control_1";
        auto configure = [&] (ErraSynthAudioProcessor& instrument, float depth)
        {
            instrument.setControlValue (target, 0.4f);
            const int slot = instrument.connectModulation (macro, target);
            if (slot <= 0) return false;
            const auto prefix = "modulation_" + std::to_string (slot);
            instrument.setControlValue (prefix + "_amount", depth);
            instrument.setControlValue (prefix + "_bipolar", 0.f);
            return true;
        };
        auto render = [&] (ErraSynthAudioProcessor& instrument, int size, float value)
        {
            instrument.findBridge (macro)->setValue (value);
            juce::AudioBuffer<float> audio (2, size);
            juce::MidiBuffer midi;
            midi.addEvent (juce::MidiMessage::noteOn (1, 60, 0.8f), 0);
            for (int i = 0; i < 96; ++i)
            {
                audio.clear();
                instrument.processBlock (audio, midi);
                midi.clear();
            }
            return instrument.drivenControlValue (target, 0.4f);
        };
        CHECK (synth->findBridge (macro) && sibling->findBridge (macro));
        CHECK (configure (*synth, 0.15f) && configure (*sibling, 0.3f));
        CHECK (std::abs (render (*synth, 256, 1.f) - 0.55f) < 0.001f);
        CHECK (std::abs (render (*sibling, 128, 1.f) - 0.7f) < 0.001f);
        synth->commitUndoPoint();
        synth->beginUndoGesture();
        CHECK (synth->disconnectModulation (macro, target));
        synth->endUndoGesture();
        synth->commitUndoPoint();
        CHECK (synth->undo());
        CHECK (std::abs (render (*synth, 256, 1.f) - 0.55f) < 0.001f);
        CHECK (synth->redo());
        CHECK (std::abs (render (*synth, 256, 1.f) - 0.4f) < 0.001f);
        CHECK (synth->undo());
        CHECK (std::abs (render (*synth, 256, 1.f) - 0.55f) < 0.001f);
        juce::MemoryBlock saved;
        synth->getStateInformation (saved);
        for (int i = 0; i < 3; ++i)
        {
            CHECK (synth->disconnectModulation (macro, target));
            synth->setStateInformation (saved.getData(), (int) saved.getSize());
            CHECK (std::abs (render (*synth, 256, 1.f) - 0.55f) < 0.001f);
        }
        std::puts ("PASS immediate restore after disconnect preserves modulation depth");
        for (int rate : { 44100, 96000, 48000 })
        {
            synth->releaseResources();
            synth->setRateAndBufferSizeDetails (rate, 256);
            synth->prepareToPlay (rate, 256);
            CHECK (std::abs (render (*synth, 256, 0.5f) - 0.475f) < 0.001f);
            synth->setStateInformation (saved.getData(), (int) saved.getSize());
            CHECK (std::abs (render (*synth, 256, 1.f) - 0.55f) < 0.001f);
        }
        std::puts ("PASS macro modulation survives reprepare and project reload at three rates");

        juce::TemporaryFile preset (".vital");
        CHECK (synth->savePreset (preset.getFile()));
        for (float x : {0.f, 0.25f, 0.5f, 1.f, 0.f})
        {
            CHECK (synth->disconnectModulation (macro, target));
            CHECK (synth->importVital (preset.getFile()));
            CHECK (std::abs (render (*synth, 256, x) - (0.4f + 0.15f * x)) < 0.001f);
            CHECK (std::abs (render (*sibling, 128, 1.f - x) - (0.4f + 0.3f * (1.f - x))) < 0.001f);
            CHECK (std::abs (synth->drivenControlValue (target, 0.4f) - (0.4f + 0.15f * x)) < 0.001f);
        }
        synth->releaseResources();
        sibling->releaseResources();
        std::puts ("PASS independent macro automation, immediate undo/redo and preset reload");
    }

}
