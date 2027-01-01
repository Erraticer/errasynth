// Standalone native regression. Run only under an isolated profile.
#include "PluginProcessor.h"
#include "ControlServer.h"
#include "value_bridge.h"
#include "KeyboardWheel.h"
#include "wavetable_creator.h"
#include "DemoPlayback.h"
#include "PresetAssets.h"
#include "sample_source.h"
#include "ui/ProjectDemoSave.h"
#include "ui/MidiKeyLabels.h"
#include "Audio/ZoneOffsets.h"
#include "ui/PresetSaveTarget.h"
#include "ui/PresetFolder.h"
#include "ui/PresetDemoRoll.h"
#include "ui/PianoRollPage.h"
#include "ui/DemoProjectCopy.h"
#include "ui/ControlWidgets.h"
#include "ui/Theme.h"
#include "ui/SampleEdit.h"
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <cmath>
#include <chrono>
using P = ErraSynthAudioProcessor;
using M = juce::MidiMessage;
#define REQUIRE(x) do { if (!(x)) { std::printf ("FAIL %d %s\n", __LINE__, #x); std::exit (1); } } while (false)
namespace {
void midiKeyLabels()
{
    using namespace osui;
    REQUIRE (midiKey::middleCOctave == 3);
    REQUIRE (midiKey::label (0) == "C-2" && midiKey::label (127) == "G8");
    REQUIRE (midiKey::withNumber (36) == "C1 (MIDI 36)");
    REQUIRE (midiKey::withNumber (49) == "C#2 (MIDI 49)");
    REQUIRE (midiKey::label (60) == "C3" && midiKey::label (69) == "A3");
    REQUIRE (midiKey::withNumber (-1) == "?" && midiKey::label (128) == "?");
    for (int key = 0; key != 128; ++key)
    {
        const auto expected = juce::String (roll::kPitchNames[key % 12]) + juce::String (key / 12 - 2);
        REQUIRE (midiKey::label (key) == expected);
        REQUIRE (roll::noteNameOf (key) == expected);
        REQUIRE (midiKey::withNumber (key) == expected + " (MIDI " + juce::String (key) + ")");
    }
    std::puts ("PASS editor key labels across all 128 MIDI notes and slice pad numbers");
}

struct Clock : juce::AudioPlayHead
{
    double bpm = 147., ppq = 0;
    bool running = false;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo p;
        p.setBpm (bpm); p.setPpqPosition (ppq); p.setIsPlaying (running);
        return p;
    }
};
juce::File local (const char* s) { return juce::File::getCurrentWorkingDirectory().getChildFile (s); }

struct Run
{
    Clock clock;
    std::unique_ptr<P> instance = std::make_unique<P>();
    P& p = *instance;
    juce::AudioBuffer<float> audio;
    juce::MidiBuffer midi;
    int n;
    Run (int block = 128, int rate = 48000, bool host = true) : audio (2, block), n (block)
    {
        if (host) p.setPlayHead (&clock);
        p.setRateAndBufferSizeDetails (rate, n);
        p.prepareToPlay (rate, n);
        midi.ensureSize (8192);
    }
    ~Run() { p.releaseResources(); p.setPlayHead (nullptr); }
    void set (const char* name, float value) { REQUIRE (p.setControlValue (name, value)); }
    void make (bool chord=false)
    {
        p.engine().getWavetableCreator (0)->initPredefinedWaves();
        set ("osc_1_wave_frame",0); set ("osc_1_on",1); set ("osc_2_on",0); set ("osc_3_on",0);
        set ("osc_1_level",.45f); set ("osc_1_destination",3); set ("osc_1_random_phase",0);
        set ("osc_1_unison_voices",1); set ("env_1_attack",.1f); set ("env_1_sustain",1);
        set ("env_1_release",.35f); set ("polyphony",12); set ("volume",5200);
        REQUIRE (p.savePreset (local ("plain.errasynth")));
        auto doc = json::parse (local ("plain.errasynth").loadFileAsString().toStdString());
        // Format 0, 96 PPQ. 120 BPM, CC1, a held C4, then 90 BPM.
        unsigned char smf[] = { 'M','T','h','d',0,0,0,6,0,0,0,1,0,96,'M','T','r','k',0,0,0,0,
            0,255,81,3,7,161,32, 0,176,1,103, 0,144,60,99,
            96,255,81,3,10,44,43, 0,176,1,16, 96,128,60,32, 0,255,47,0 };
        smf[21] = sizeof (smf) - 22;
        std::vector<unsigned char> midiFile (smf,smf+sizeof(smf));
        if (chord)
        {
            midiFile.resize(22);
            for (int on : {1,0})
                for (int i=0;i<24;++i)
                    midiFile.insert (midiFile.end(),{(unsigned char)(!on && i==0 ? 96 : 0),
                        (unsigned char)((on?144:128)+i%2), (unsigned char)(51+i/2), (unsigned char)67});
            midiFile.insert (midiFile.end(),{0,255,47,0});
            midiFile[21]=(unsigned char)(midiFile.size()-22);
        }
        doc["erra_demo"] = { {"version",1},{"smfBase64",juce::Base64::toBase64 (midiFile.data(),midiFile.size()).toStdString()} };
        REQUIRE (local (chord ? "chord.errasynth" : "live.errasynth").replaceWithText (juce::String (doc.dump())));
    }
    void load()
    {
        REQUIRE (p.importPreset (local ("live.errasynth")));
        REQUIRE (p.presetDemo() && std::abs (p.presetDemo()->seconds - 1.166667) < .00001);
    }
    P::DemoStart start()
    {
        juce::String error;
        std::optional<unsigned> ticket;
        auto s = p.tryStartLiveDemoPreview (p.presetDemo(), ticket, error);
        if (s != P::DemoStart::started) std::printf ("start=%d %s\n", int (s), error.toRawUTF8());
        return s;
    }
    void play() { REQUIRE (start() == P::DemoStart::started); }
    float block (bool bypass = false)
    {
        audio.clear();
        const auto copy = midi.data;
        { const juce::ScopedLock guard (p.getCallbackLock());
          if (bypass) p.processBlockBypassed (audio,midi); else p.processBlock (audio,midi); }
        REQUIRE (copy == midi.data);
        midi.clear();
        const auto mag = audio.getMagnitude (0,n);
        REQUIRE (std::isfinite (mag));
        return mag;
    }
    float many (int count) { float x=0; while (count--) x=std::max (x,block()); return x; }
    void add (M m) { midi.addEvent (m,0); }
    int held() { return p.engine().getEngine()->getNumPressedNotes(); }
};

void projectPitchView()
{
    using Pattern = errasynth::NotePattern;
    const auto phrase = [] (std::initializer_list<int> pitches)
    {
        Pattern p;
        p.length = 24 * Pattern::kTicksPerStep;
        for (int pitch : pitches)
        {
            p.notes[p.count] = { p.count * 4 * Pattern::kTicksPerStep, pitch, .7f, Pattern::kTicksPerStep };
            ++p.count;
        }
        return p;
    };
    const auto bass = phrase ({ 41, 40, 39, 38, 37, 36 });
    Run r;
    osui::PianoRollPage page (r.p);
    page.setSize (1000, 640);
    juce::Viewport* view = nullptr;
    for (auto* child : page.getChildren())
        if (auto* v = dynamic_cast<juce::Viewport*> (child)) view = v;
    REQUIRE (view && view->getViewedComponent());
    auto* grid = view->getViewedComponent();
    const auto visible = [&]
    {
        const int h = grid->getHeight() / 128;
        const int y = view->getViewPositionY();
        const auto& p = r.p.notePattern();
        int count = 0;
        for (int i = 0; i < p.count; ++i)
        {
            const int top = (127 - p.notes[i].pitch) * h;
            if (top >= y && top + h <= y + view->getViewHeight()) ++count;
        }
        std::printf ("pitch rows=%d/%d row=%d y=%d height=%d\n", count, p.count, h, y, view->getViewHeight());
        return count == p.count && h >= 1;
    };
    r.p.setNotePattern (bass);
    page.syncFromEngine();
    REQUIRE (visible());
    for (auto phraseToLoad : { phrase ({ 0, 3 }), phrase ({ 126, 127 }), phrase ({ 127, 36, 0 }) })
    {
        r.p.setNotePattern (phraseToLoad);
        page.syncFromEngine();
        REQUIRE (visible());
        page.setSize (900, 365);
        REQUIRE (visible());
        page.setSize (1000, 640);
        REQUIRE (visible());
    }
    r.p.setNotePattern (bass);
    page.syncFromEngine();
    REQUIRE (visible());
    view->setViewPosition (0, 80);
    page.syncFromEngine();
    page.setSize (1000, 525);
    REQUIRE (view->getViewPositionY() == 80);
    std::puts ("PASS PROJECT pitch framing on replacement, resize and manual scroll");
}

void aiSampleHistory()
{
    namespace ed = osui::sampleedit;
    using Result = osai::AssetResult;
    const auto file = juce::File::getCurrentWorkingDirectory()
                          .getChildFile ("generated-" + juce::Uuid().toString() + ".wav");
    juce::AudioBuffer<float> audio (1, 2048);
    audio.clear();
    audio.setSample (0, 20, .5f);
    REQUIRE (ed::writeWav (file, audio, 48000, 24, ed::WavTarget::createNew));
    for (bool handEdit : { false, true })
    {
        Run r;
        r.load();
        auto* s = r.p.engine().getSample();
        s->setZoneOffsets (0, 37.f, -.375f);
        const auto original = s->stateToJson();
        ControlServer server (r.p); // Local callbacks only. Do not start a listener.
        osai::TurnAssets assets;
        const auto stamp = server.aiSampleStamp();
        REQUIRE (server.landAiSample (assets, file, "generated", [] (bool) {}, stamp));
        REQUIRE (assets.edits.size() == 1 && s->zoneSampleLength (0) == 2048);
        auto& edit = assets.edits.front();
        // Mirror the first load in AiPage's completed turn.
        edit.controlsBefore = stamp.at ("controls");
        edit.controlsAfter = server.aiSampleStamp().at ("controls");
        if (handEdit) s->setZoneOffsets (0, 11.f, .25f);
        const auto live = s->stateToJson();
        const auto bank = s->getBankVersion();
        int revision = 0;
        if (handEdit)
        {
            REQUIRE (server.restoreAiAsset (edit, revision) == Result::conflict);
            REQUIRE (s->getBankVersion() == bank && s->stateToJson() == live);
        }
        else
        {
            // Let the generated sample settle before a separate PROJECT edit.
            const auto depth = r.p.undoDepth();
            for (int n = 0; r.p.undoDepth() == depth && n < 200; ++n)
                juce::MessageManager::getInstance()->runDispatchLoopUntil (10);
            REQUIRE (r.p.undoDepth() > depth);
            r.p.setNotePattern (r.p.presetDemo()->pattern);
            const auto notes = r.p.notePattern().toString();
            REQUIRE (r.p.notePattern().count > 0);
            REQUIRE (server.restoreAiAsset (edit, revision) == Result::restored);
            REQUIRE (s->zone (0).fine_tune_cents == 37.f && s->zone (0).pan_offset == -.375f);
            REQUIRE (s->stateToJson() == original && server.aiSampleStamp().at ("controls") == stamp.at ("controls"));
            REQUIRE (server.restoreAiAsset (edit, revision) == Result::already);
            // The loader controls may occupy a separate step from the audio.
            REQUIRE (r.p.undoFromEditor());
            if (s->stateToJson() != live) REQUIRE (r.p.undoFromEditor());
            REQUIRE (s->stateToJson() == live && r.p.notePattern().toString() == notes);
        }
    }
    REQUIRE (file.deleteFile());
    std::puts ("PASS AI sample undo restores tuning and pan and protects later edits");
}

void directSliceHistory()
{
    namespace ed = osui::sampleedit;
    const auto file = juce::File::getCurrentWorkingDirectory()
                          .getChildFile ("slice-history-" + juce::Uuid().toString() + ".wav");
    juce::AudioBuffer<float> audio (1, 48000);
    audio.clear();
    for (int hit = 0; hit < 6; ++hit)
        for (int i = 0; i < 3600; ++i)
            audio.setSample (0, hit * 8000 + i,
                             .5f * (1.f - i / 3600.f) * std::sin (i * (.04f + .02f * hit)));
    REQUIRE (ed::writeWav (file, audio, 48000, 24, ed::WavTarget::createNew));

    Run r;
    r.load();
    auto& p = r.p;
    auto* s = p.engine().getSample();
    p.commitUndoPoint();
    const auto original = s->stateToJson();
    p.setNotePattern (p.presetDemo()->pattern);
    const auto notes = p.notePattern().toString();
    REQUIRE (p.notePattern().count > 0);
    {
        erra_sample::ZoneEdit edit (p);
        s->setZoneRange (0, 36, 42);
        s->setZoneRoot (0, 42);
        s->setZoneGain (0, .944f);
    }
    const auto edited = s->stateToJson();
    REQUIRE (p.undo() && s->stateToJson() == original && p.notePattern().toString() == notes);
    REQUIRE (p.redo() && s->stateToJson() == edited && p.notePattern().toString() == notes);

    // A rejected input or a draft must not consume the next Undo.
    const auto epoch = p.previewEditEpoch();
    P::KitDraft draft;
    REQUIRE (! p.sliceSampleToKit (juce::File{}).ok);
    REQUIRE (p.sliceFileSpanToKit (file, 0, 0, "draft", 36, 6, .4f, true, false, 4.5f, &draft).ok);
    REQUIRE (p.previewEditEpoch() == epoch && s->stateToJson() == edited);

    // Simulate an independent bank write immediately before the Agent hand-over.
    s->setZoneRange (0, 35, 42);
    const auto previous = s->stateToJson();
    const auto report = p.sliceSampleToKit (file, 36, 6, .4f, true, false);
    REQUIRE (report.ok && report.pieces > 1 && s->zoneCount() == report.pieces);
    const auto kit = s->stateToJson();
    REQUIRE (p.undo() && s->stateToJson() == previous && p.notePattern().toString() == notes);
    REQUIRE (p.redo() && s->stateToJson() == kit && p.notePattern().toString() == notes);
    REQUIRE (p.undo() && s->stateToJson() == previous);
    REQUIRE (erra_sample::commitOffsets (p, 0, s->getBankVersion(), 12.f, -.4f));
    REQUIRE (! p.redo() && s->zone (0).fine_tune_cents == 12.f && p.notePattern().toString() == notes);
    REQUIRE (file.deleteFile());
    std::puts ("PASS zone edit and direct Agent slice preserve PROJECT and the redo branch");
}

void singleZoneNames()
{
    vital::Sample source, loaded;
    constexpr int n = vital::Sample::kMinSize;
    float tone[n] { .25f };
    source.setZoneSample (0, tone, nullptr, n, 48000);
    auto clip = source.stateToJson();
    clip["name"] = "One tone strip";
    REQUIRE (! clip.count ("zones") && ! clip.count ("erra_zone_name"));
    loaded.jsonToState (clip);
    vital::Sample::Zone other;
    other.name = "Remaining row";
    REQUIRE (loaded.addZone (other) == 1 && loaded.zone (0).name == "One tone strip");
    const auto mapped = [&] (int key) { return vital::Sample::BankRead (loaded)->key_to_zone[key]; };
    REQUIRE (mapped (0) == 0 && mapped (60) == 0 && mapped (127) == 0);
    loaded.setZoneRange (0, 36, 72);
    REQUIRE (mapped (35) == 1 && mapped (36) == 0 && mapped (72) == 0 && mapped (73) == 1);
    float silence[n] {};
    loaded.setZoneSample (1, silence, nullptr, n, 48000);
    REQUIRE (mapped (60) == 1 && loaded.zoneSampleLength (1) == n);
    loaded.setZoneSample (1, tone, tone, n, 48000);
    loaded.setZoneGain (1, 0.f);
    REQUIRE (mapped (60) == 1);
    loaded.removeZone (0);
    const auto saved = loaded.stateToJson();
    REQUIRE (! saved.count ("zones") && saved.count ("samples_stereo"));
    source.jsonToState (saved);
    REQUIRE (source.getName() == "One tone strip" && source.zone (0).name == other.name);
}

void sampleSlotHistory()
{
    Run r;
    r.load();
    auto& p = r.p;
    auto* s = p.engine().getSample();
    P::KitDraft kit;
    kit.rate = 48000;
    kit.label = "Test kit";
    kit.clips.emplace_back (1, 128);
    kit.clips.back().clear();
    kit.clips.back().setSample (0, 10, .5f);
    const auto send = [&] { return p.publishKit (kit, p.kitTarget(), false, true); };
    const auto stale = p.kitTarget();
    REQUIRE (send() == P::KitResult::targetChanged);

    // Match a zone-table edit after a preset load with an existing history.
    vital::Sample::Zone slot;
    slot.name = "Vacant";
    slot.low_key = 2; slot.high_key = 45; slot.root = 27;
    s->addZone (slot);
    s->removeZone (0);
    REQUIRE (p.publishKit (kit, stale, true, true) == P::KitResult::targetChanged);
    REQUIRE (p.kitTarget().empty && send() == P::KitResult::ok);
    REQUIRE (p.undo() && p.kitTarget().empty && s->zone (0).name == slot.name);
    REQUIRE (p.redo() && s->zoneSampleLength (0) == 128);
    REQUIRE (p.undo() && p.kitTarget().empty);

    juce::MemoryBlock saved;
    p.getStateInformation (saved);
    REQUIRE (send() == P::KitResult::ok);
    p.setStateInformation (saved.getData(), (int) saved.getSize());
    REQUIRE (p.kitTarget().empty && s->zone (0).name == slot.name);
    REQUIRE (s->zone (0).low_key == 2 && s->zone (0).high_key == 45 && s->zone (0).root == 27);

    auto legacy = s->stateToJson();
    REQUIRE (legacy.erase ("erra_empty") == 1);
    vital::Sample sample;
    sample.jsonToState (legacy);
    constexpr int n = vital::Sample::kMinSize;
    REQUIRE (sample.zoneSampleLength (0) == n);
    float silence[n] {};
    for (bool stereo : { false, true })
    {
        sample.setZoneSample (0, silence, stereo ? silence : nullptr, n, 44100);
        const auto real = sample.stateToJson();
        REQUIRE (! real.count ("erra_empty"));
        sample.jsonToState (real);
        REQUIRE (sample.zoneSampleLength (0) == n && (sample.selectedSamples (true) != nullptr) == stereo);
    }
    std::puts ("PASS zone replacement undo, empty slot recall and real silence");
}

void wavExportSafety()
{
    namespace ed = osui::sampleedit;
    const auto dir = juce::File::getCurrentWorkingDirectory()
                         .getChildFile ("exports-" + juce::Uuid().toString());
    REQUIRE (! dir.exists() && dir.createDirectory().wasOk());
    const auto path = dir.getChildFile ("Take.2.WAV");
    const auto other = dir.getChildFile ("Take.2.aiff");
    const auto autoName = dir.getChildFile ("Take.2.wav");
    const auto plain = dir.getChildFile ("untitled.wav");
    REQUIRE (autoName.replaceWithText ("keep original"));
    REQUIRE (plain.replaceWithText ("keep original"));
    REQUIRE (other.replaceWithText ("keep input"));

    ed::Pcm take;
    take.buffer.setSize (1, 4097);
    take.sampleRate = 48000;
    for (int i = 0; i < take.length(); ++i)
        take.buffer.setSample (0, i, .33f);

    const ed::SaveAs pending (take, ed::Edit{});
    take.buffer.clear();
    take.sampleRate = 44100;
    juce::String reason;
    REQUIRE (pending.write ({}, reason) == juce::File{} && reason.isEmpty());
    REQUIRE (pending.write (other, reason) == juce::File{} && reason.isNotEmpty());
    REQUIRE (other.loadFileAsString() == "keep input" && autoName.loadFileAsString() == "keep original");
    REQUIRE (pending.write (dir.getChildFile ("untitled"), reason) == juce::File{} && reason.isNotEmpty());
    REQUIRE (plain.loadFileAsString() == "keep original");
    if (path.exists()) REQUIRE (pending.write (path, reason) == juce::File{} && reason.isNotEmpty());
    REQUIRE (pending.write (path, reason, ed::WavTarget::replaceConfirmed) == path && reason.isEmpty());
    const auto decoded = ed::load (path);
    REQUIRE (decoded.length() == 4097 && decoded.buffer.getNumChannels() == 1 && decoded.sampleRate == 48000);
    REQUIRE (std::abs (decoded.buffer.getSample (0, 0) - .33f) < 1.e-5f);

    const auto shared = dir.getChildFile ("shared.wav");
    std::array<std::thread, 8> writers;
    std::atomic<int> ready { 0 }, won { 0 };
    for (auto& worker : writers)
        worker = std::thread ([&] {
            ++ready;
            while (ready.load() != (int) writers.size()) std::this_thread::yield();
            if (ed::writeWav (shared, pending.audio, pending.rate, 24, ed::WavTarget::createNew))
                ++won;
        });
    for (auto& worker : writers) worker.join();
    REQUIRE (won == 1 && shared.hasIdenticalContentTo (path));
    REQUIRE (dir.getNumberOfChildFiles (juce::File::findFiles, "*.tmp") == 0);
    for (const auto& file : { shared, path, autoName, plain, other })
        REQUIRE (! file.exists() || file.deleteFile());
    REQUIRE (dir.deleteFile());
    std::puts ("PASS WAV export retains the selected take, protects existing files and resolves concurrent writes");
}

void midiExportSafety()
{
    using namespace errasynth;
    const auto dir = juce::File::getCurrentWorkingDirectory()
                         .getChildFile ("midi-" + juce::Uuid().toString());
    REQUIRE (! dir.exists() && dir.createDirectory().wasOk());
    const auto sibling = dir.getChildFile ("groove.mid");
    const auto other = dir.getChildFile ("groove.musicxml");
    const auto chosen = dir.getChildFile ("groove.MiDi");
    REQUIRE (sibling.replaceWithText ("keep sibling") && other.replaceWithText ("keep xml"));
    REQUIRE (chosen.replaceWithText ("confirmed destination"));
    auto pattern = std::make_unique<NotePattern>();
    auto& p = *pattern;
    p.length = 384;
    p.place ({0, 58, .8f, 96});
    juce::String why;
    for (auto rejected : { dir.getChildFile ("groove"), other, dir, juce::File{} })
        REQUIRE (! saveSelectedMidi (p, rejected, why) && why.isNotEmpty());

    REQUIRE (! writePatternMidi (p, chosen, why));
    REQUIRE (chosen.loadFileAsString() == "confirmed destination");
    auto selected = chosen;
    REQUIRE (! saveSelectedMidi (p, selected, why) && chosen.loadFileAsString() == "confirmed destination");
    REQUIRE (saveSelectedMidi (p, selected, why, exportfile::Policy::replaceConfirmed)
             && selected == chosen && why.isEmpty());
    REQUIRE (sibling.loadFileAsString() == "keep sibling" && other.loadFileAsString() == "keep xml");

    auto plain = dir.getChildFile ("new");
    REQUIRE (saveSelectedMidi (p, plain, why) && plain == dir.getChildFile ("new.mid"));
    REQUIRE (plain.hasIdenticalContentTo (chosen));
    const auto late = exportfile::midiDestination (dir.getChildFile ("late"));
    REQUIRE (late.mode == exportfile::Policy::createNew && late.file.replaceWithText ("late arrival"));
    REQUIRE (! writePatternMidi (p, late.file, why, late.mode));
    REQUIRE (late.file.loadFileAsString() == "late arrival");

    const auto a = exportPatternMidi (p, dir, why);
    p.notes[0].pitch = 70;
    const auto b = exportPatternMidi (p, dir, why);
    REQUIRE (a != b && a.hasIdenticalContentTo (chosen) && b.existsAsFile() && ! a.hasIdenticalContentTo (b));
    REQUIRE (! exportfile::writeBytes (chosen, nullptr, 1, exportfile::Policy::replaceConfirmed));
    REQUIRE (a.hasIdenticalContentTo (chosen));
    REQUIRE (dir.getNumberOfChildFiles (juce::File::findFiles, "*.tmp") == 0);
    for (const auto& file : { sibling, other, chosen, plain, late.file, a, b })
        REQUIRE (file.deleteFile());
    REQUIRE (dir.deleteFile());
    std::puts ("PASS MIDI export preserves selected extensions, original bytes and previous drags");
}

void liveRecordingOnly()
{
    Run r (127);
    auto& rec = r.p.recorder();
    REQUIRE (rec.start (3));
    r.block();
    REQUIRE (rec.written() == 127);
    r.p.setNonRealtime (true);
    r.many (4);
    REQUIRE (rec.isRecording() && rec.written() == 127);
    r.p.setNonRealtime (false);
    r.block();
    rec.stop();
    REQUIRE (rec.written() == 254);
    r.block();
    REQUIRE (rec.written() == 254);
    REQUIRE (rec.start (1));
    r.many (379);
    REQUIRE (! rec.isRecording() && rec.written() == 48000);
    REQUIRE (rec.start (3));
    r.block();
    rec.stop();
    REQUIRE (rec.written() == 127);
    std::puts ("PASS live REC ignores bounce, stops and restarts cleanly");
}

bool bounce (int wet, int n)
{
    Run r (n); r.load();
    if (wet & 1) { r.set ("delay_on",1); r.set ("delay_dry_wet",.6f); }
    if (wet & 2) { r.set ("reverb_on",1); r.set ("reverb_dry_wet",.55f); }
    r.play();
    const auto live = r.many (36000/n);
    REQUIRE (live > .01f && r.held()==1);
    r.p.setNonRealtime (true);
    const auto first=r.block(), rest=r.many (48000/n);
    std::printf ("bounce wet=%d n=%d live=%.8f first=%.9f tail=%.9f held=%d\n",wet,n,live,first,rest,r.held());
    return !r.p.demoPreviewActive() && r.held()==0 && first < 1.e-6f && rest < 1.e-6f;
}

bool fx()
{
    bool clean=true;
    for(auto name:{"chorus_on","compressor_on","distortion_on","eq_on","filter_fx_on",
                   "flanger_on","phaser_on","frequency_shifter_on"})
    {
        Run r (64);r.load();r.set (name,1);
        if (std::string(name)=="distortion_on") r.set ("distortion_filter_order",2);
        r.play();
        const auto peak=r.many (240);
        r.p.setNonRealtime (true);
        const auto first=r.block(),tail=r.many (350);
        std::printf ("fx %s live=%.7f bounce=%.9f tail=%.9f\n",name,peak,first,tail);
        clean &= first<1.e-6f && tail<1.e-6f;
    }
    return clean;
}
void modulation()
{
    Run r; r.load();r.set ("osc_1_level",.12f);
    const int slot=r.p.connectModulation ("mod_wheel","osc_1_level");
    REQUIRE (slot>0);
    r.set (("modulation_"+std::to_string (slot)+"_amount").c_str(),.25f);
    r.play(); r.many(36);
    auto first=r.p.randomValue ("mod_wheel");
    auto high=r.many(70);
    r.many(148);
    auto second=r.p.randomValue ("mod_wheel");
    auto low=r.many(70);
    std::printf ("modwheel status %.6f -> %.6f audio %.6f -> %.6f\n",first,second,high,low);
    REQUIRE (std::abs(first-103.f/127)<1.e-6f && std::abs(second-16.f/127)<1.e-6f);
    REQUIRE (high>low*1.5f);
}
void edge (int wet)
{
    Run r (64); r.load();
    if (wet&1) r.set ("delay_on",1);
    if (wet&2) r.set ("reverb_on",1);
    auto sizes=vital::LiveDemoAccess::sizes(*r.p.engine().getEngine());
    std::printf ("history %d %d %d %d\n",sizes[0],sizes[1],sizes[2],sizes[3]);
    using Timer=std::chrono::steady_clock;
    std::array<double,40> us {};
    for(auto& value:us)
    {
        r.play();r.many (15);r.p.stopDemoPreview();
        auto t=Timer::now();
        auto peak=r.block();
        value=std::chrono::duration<double,std::micro>(Timer::now()-t).count();
        REQUIRE (!r.held() && peak<1.e-6f);
    }
    std::sort (us.begin(),us.end());
    std::printf ("stop + 64 frame callback wet=%d us p50=%.1f p95=%.1f max=%.1f\n",wet,us[20],us[37],us[39]);
}
void chord()
{
    Run r (128); REQUIRE (r.p.importPreset(local ("chord.errasynth")));
    r.set ("polyphony",3);r.block();
    r.play(); REQUIRE (r.many (80)>.001f && r.held()==24);
    r.p.setNonRealtime (true);
    r.add (M::noteOn (1,60,.75f));
    const float first=r.block();
    REQUIRE (r.held()==1 && !r.p.demoPreviewActive() && first>.00001f);
    const float next=r.many (40);
    r.add (M::noteOff (1,60));r.block();r.many(320);
    const float stopped=r.many(60);
    std::printf ("24 keys -> bounce same pitch first=%.9f next=%.9f after=%.9f\n",first,next,stopped);
    REQUIRE (!r.held() && stopped<1.e-6f);
}
void bounceNote (bool demo)
{
    Run r (128);r.load();
    if(demo)r.play();
    r.many (130);
    r.p.setNonRealtime (true);
    r.add (M::noteOn (1,60,.75f));
    auto first=r.block(),next=r.many (40);
    REQUIRE (r.held()==1 && !r.p.demoPreviewActive());
    std::printf ("bounce note demo=%d first=%.9f next=%.9f\n",demo,first,next);
    REQUIRE (first>.00001f && next>.001f);
}
void clockAndEdit()
{
    Run r (127);r.load();
    auto* synth=r.p.engine().getEngine();
    synth->setModWheel (.32f,0);
    synth->setModWheel (.63f,5);
    const auto original=r.p.notePattern().toString();
    r.play();
    double last=0; float peak=0,muted=0,again=0,release=0;
    for(int i=0;i<1800;++i)
    {
        r.clock.running=(i%75)<55;
        r.clock.ppq=(i%13)*.005;
        if(i%13==0)
        {
            r.add (M::noteOff (1,60));
            for(int cc : {64,120,121,123})r.add (M::controllerEvent (1,cc,0));
        }
        if(i==80)r.set ("osc_1_level",0);
        if(i==175)r.set ("osc_1_level",.72f);
        auto y=r.block();
        if(i<80)peak=std::max (peak,y);
        if(i>=136 && i<175)muted=std::max (muted,y);
        if(i>=220 && i<350)again=std::max (again,y);
        if(i>445 && i<500)release=std::max (release,y);
        if(i<435)
        {
            REQUIRE (r.p.demoPreviewActive() && r.held()==1);
            auto ppq=r.p.demoPreviewPpq();
            REQUIRE (ppq>=last && std::abs (ppq-r.p.presetDemo()->ppq ((i+1)*127./48000.))<1.e-6);
            last=ppq;
        }
        REQUIRE (vital::LiveDemoAccess::wheel (*synth,0)==.32f && vital::LiveDemoAccess::wheel (*synth,5)==.63f);
        REQUIRE (std::abs (vital::LiveDemoAccess::clock (*synth)*60 -147)<.001);
    }
    std::printf ("loop ppq=%.5f live=%.6f mute=%.6f replay=%.6f release=%.6f\n",last,peak,muted,again,release);
    REQUIRE (peak>.01f && muted<peak*.02f && again>.01f && release>1.e-6f);
    REQUIRE (!r.p.demoPreviewActive() && r.held()==0 && r.p.notePattern().toString()==original);
}
void input()
{
    Run r; r.load();r.play(); r.many (20);
    r.add (M::noteOn (1,60,.62f));r.block();
    REQUIRE (!r.p.demoPreviewActive() && r.held()==1 && r.many (20)>.001f);
    REQUIRE (r.start()==P::DemoStart::failed);
    r.add (M::controllerEvent (1,64,127));r.add (M::noteOff (1,60));r.block();
    REQUIRE (r.held()==0 && r.start()==P::DemoStart::failed);
    r.add (M::controllerEvent (1,64,0));r.block();r.many (750);
    r.play();r.many (30);r.p.engine().getKeyboardState()->noteOn (1,60,.6f);r.block();
    REQUIRE (!r.p.demoPreviewActive() && r.held()==1);
    r.p.engine().getKeyboardState()->noteOff (1,60,.5f);r.block(); REQUIRE (!r.held());
    std::puts ("PASS same-key host, CC64 and keyboard");
}
void reclaimed (int expected)
{
   #ifdef ERRA_LIVE_TEST_HOOKS
    auto& count=vital::LiveDemoAccess::Spare::count;
    int polls=0;
    while (count.load()!=expected && polls++<160) juce::Thread::sleep (10);
    std::printf ("pool count=%d waiting polls=%d\n",count.load(),polls);
    REQUIRE (count.load()==expected);
   #else
    (void) expected;
   #endif
}
void multi()
{
    reclaimed (0);
    Run a (64),b (127);
    a.load(); b.load();
    a.play();b.play();
    reclaimed (2);
    a.many (28);b.many (36);
    REQUIRE (a.held()==1 && b.held()==1);
    a.p.stopDemoPreview();
    reclaimed (1);
    REQUIRE (!a.held() && b.held()==1 && b.many(8)>.001f);
    b.p.setNonRealtime (true); REQUIRE (b.block()<1.e-6f);
    reclaimed (0);
    a.play();a.p.stopDemoPreview(); // no callback at all
    reclaimed (0);
    a.add (M::noteOn (1,60,.8f));a.block();
    REQUIRE (a.start()==P::DemoStart::failed);
    reclaimed (0);
    {Run c;c.load();c.play();c.block();}
    reclaimed (0);
    std::puts ("PASS two instances and idle worker reclamation");
}
void hostTail (const char* name)
{
    Run r (128);r.load();r.set(name,1);
    r.add(M::noteOn(1,60,.7f));r.many(110);
    r.add(M::noteOff(1,60));r.block();
    for(int i=0;i<500 && r.p.engine().getEngine()->getNumActiveVoices();++i)r.block();
    REQUIRE (!r.p.engine().getEngine()->getNumActiveVoices());
    float before=r.many(20);
    REQUIRE (r.start()==P::DemoStart::failed);
    reclaimed (0);
    r.p.setNonRealtime(true);
    float after=r.many(240);
    std::printf ("host tail %s before=%.8f bounce=%.8f\n",name,before,after);
    REQUIRE (after>1.e-5f);
    r.p.setNonRealtime(false);
    r.many(4500);r.play();r.many(12);
    r.p.stopDemoPreview();
}
void tempo()
{
    Run r(128);r.load();r.set("delay_on",1);r.set("delay_sync",1);
    int slot=r.p.connectModulation("lfo_1","osc_1_level");
    REQUIRE(slot>0);
    r.set (("modulation_"+std::to_string(slot)+"_amount").c_str(),.15f);
   #if JUCE_LINUX
    // __FILE__ is remapped for release builds. Test the extracted factory assets.
    const auto modules = juce::SystemStats::getEnvironmentVariable ("ERRA_TEST_MODULES", {});
    REQUIRE (modules.startsWithChar ('/'));
    auto file = juce::File (modules).getChildFile ("duck_shape/duck_shape.wasm");
   #else
    auto file=juce::File (__FILE__).getParentDirectory().getParentDirectory()
        .getChildFile ("faust/out/duck_shape/duck_shape.wasm");
   #endif
    auto instance=std::make_unique<errasynth::UserModuleHost>();
    auto* host=instance.get();
    REQUIRE (host->loadFromFile (file.getFullPathName().toStdString(),
                                file.withFileExtension ("json").getFullPathName().toStdString()));
    auto* chain=r.p.getUserModuleChain();
    REQUIRE (chain && chain->addModule(std::move(instance))>=0);
    int param=host->hostTempoParameter();
    REQUIRE(param>=0);
    auto& line=vital::LiveDemoAccess::delay (*r.p.engine().getEngine());
    auto freq=[&] {return line.input(vital::StereoDelay::kFrequency)->at(0)[0];};
    r.many(8);
    juce::MemoryBlock start,mid;
    r.p.getStateInformation(start);
    r.play();r.many(42);
    float first=freq(),phase=r.p.lfoPhase(1),t=host->parameterValue(param);
    r.many(220);
    float second=freq(),next=r.p.lfoPhase(1),u=host->parameterValue(param);
    r.p.getStateInformation(mid);
    std::printf ("LFO %.6f -> %.6f delay Hz %.6f -> %.6f rack %.4f -> %.4f pending=%.4f stateSame=%d\n",
                 phase,next,first,second,t,u,host->pendingValue(param),int(start==mid));
    REQUIRE(phase>=0 && next>=0 && std::abs(phase-next)>.001f);
    REQUIRE(std::abs(second/first-.75f)<1.e-5f);
    REQUIRE(std::abs(t-120)<.001f && std::abs(u-90)<.001f && host->pendingValue(param)==147.f);
    REQUIRE(start==mid);
    r.p.stopDemoPreview();r.block();
    REQUIRE(std::abs(freq()/first-147.f/120.f)<1.e-5f && host->parameterValue(param)==147.f);
}
bool freshSound()
{
    Run r;r.load();
    r.set ("delay_on",1); r.set ("reverb_on",1);
    REQUIRE (r.p.savePreset (local ("wet.errasynth")));
    r.load();
    r.add (M::noteOn (1,60,.75f));r.many(31);
    REQUIRE (r.held()==1);
    REQUIRE (r.p.importPreset (local ("wet.errasynth")));
    REQUIRE (!r.held() && r.p.presetDemo());
    const auto s=r.start();
    const auto peak=r.many(20);
    std::printf ("changed sound result=%d peak=%.8f\n",int(s),peak);
    return s==P::DemoStart::started && peak>.001f;
}
bool takeOverAt (int at, bool pedal)
{
    Run r (1024);r.load();r.play();r.many(12);
    r.midi.addEvent(M::noteOff(1,60),0);
    r.midi.addEvent(M::controllerEvent(1,123,0),0);
    r.midi.addEvent(pedal ? M::controllerEvent(1,64,127) : M::noteOn(1,60,.74f),at);
    r.block();
    float head=at>32?r.audio.getMagnitude(0,at-32):0;
    float edge=at ? std::abs(r.audio.getSample(0,at-1)) : 0;
    float after=r.many(6);
    std::printf ("takeover at=%d pedal=%d prefix=%.8f edge=%.8f after=%.8f held=%d\n",
                 at,pedal,head,edge,after,r.held());
    bool ok=!r.p.demoPreviewActive() && r.held()==(pedal?0:1) && (at<=32 || head>.001f)
            && edge<1.e-5f && (pedal?after<1.e-6f:after>.001f);
    r.add(pedal?M::controllerEvent(1,64,0):M::noteOff(1,60));r.block();
    r.many(40);
    return ok && !r.held() && r.block()<1.e-6f;
}
bool vst2Restart()
{
    juce::AudioProcessor::setTypeOfNextNewPlugin (P::wrapperType_VST);
    Run r (256);
    juce::AudioProcessor::setTypeOfNextNewPlugin (P::wrapperType_Undefined);
    REQUIRE (r.p.wrapperType==P::wrapperType_VST);
    r.load();r.play();r.many(60);
    auto ppq=r.p.demoPreviewPpq();
    r.p.releaseResources();
    r.p.prepareToPlay (48000,256);
    r.clock.running=true;
    auto peak=r.block();
    std::printf ("VST2 restart ppq=%.6f -> %.6f active=%d held=%d peak=%.8f\n",
                 ppq,r.p.demoPreviewPpq(),int(r.p.demoPreviewActive()),r.held(),peak);
    if (!r.p.demoPreviewActive())return false;
    REQUIRE(r.held()==1 && peak>.001f && std::abs(r.p.demoPreviewPpq()-ppq-256./24000)<1.e-6);
    r.p.releaseResources(); r.p.stopDemoPreview();
    REQUIRE(!r.held());
    r.p.prepareToPlay (48000,256); r.play();r.many(12);r.p.releaseResources();
    juce::Thread::sleep(420);
    {const juce::ScopedLock boundary (r.p.getCallbackLock());
     REQUIRE(!r.p.demoPreviewActive() && !r.held());}
    r.p.prepareToPlay(48000,256);REQUIRE(r.block()<1.e-6f);
    r.play();r.many(12);r.p.releaseResources();
    r.p.setNonRealtime(true);r.p.prepareToPlay(48000,256);
    REQUIRE(!r.p.demoPreviewActive() && !r.held() && r.block()<1.e-6f);
    r.p.setNonRealtime(false);r.play();r.many(12);r.p.releaseResources();
    r.p.setRateAndBufferSizeDetails(96000,256);r.p.prepareToPlay(96000,256);
    REQUIRE(!r.p.demoPreviewActive() && !r.held() && r.block()<1.e-6f);
    return true;
}
void competingStop()
{
    Run r;r.load();r.set("reverb_on",1);r.set("delay_on",1);
    juce::MemoryBlock saved;
    r.p.getStateInformation(saved);
    for(int i=0;i<12;++i)
    {
        r.play();r.many(15);
        std::atomic<bool> go {false};
        std::thread restore ([&] {
            while (!go.load()) std::this_thread::yield();
            r.p.setStateInformation (saved.getData(),int(saved.getSize()));
        });
        go=true;
        if (i%3) std::this_thread::sleep_for (std::chrono::microseconds(i%3==1 ? 200 : 1200));
        r.p.stopDemoPreview();
        restore.join();
        REQUIRE (!r.held() && !r.p.demoPreviewActive() && r.block()<1.e-6f);
    }
    std::puts ("PASS concurrent project restore and UI stop x12");
}
void stoppedWithoutCallbacks()
{
    Run r;
    r.load();
    for (bool restart : { false, true })
    {
        r.play();
        REQUIRE (r.many (24) > .001f && r.held() == 1);
        {
            // The last host block still owns the lock when the UI stops.
            // No more audio callbacks until the next bounce or audition.
            const juce::ScopedLock lastBlock (r.p.getCallbackLock());
            std::thread ui ([&] { r.p.stopDemoPreview(); });
            ui.join();
            REQUIRE (! r.p.demoPreviewActive());
        }
        if (restart)
        {
            r.play();
            REQUIRE (r.many (24) > .001f);
            juce::Thread::sleep (360);
            const juce::ScopedLock read (r.p.getCallbackLock());
            REQUIRE (r.p.demoPreviewActive() && r.held() == 1);
            r.p.stopDemoPreview();
        }
        else
        {
            for (int i = 0; i < 160; ++i)
            {
                juce::Thread::sleep (10);
                const juce::ScopedLock read (r.p.getCallbackLock());
                if (! r.held()) break;
            }
        }
        {
            const juce::ScopedLock read (r.p.getCallbackLock());
            REQUIRE (! r.held());
        }
        reclaimed (0);
        r.p.setNonRealtime (true);
        REQUIRE (r.block() < 1.e-6f);
        r.p.setNonRealtime (false);
    }
    std::puts ("PASS stop without further callbacks and immediate restart");
}
void manualStop()
{
    for (int mode = 0; mode < 6; ++mode)
    {
        Run r (16);
        r.load();
        r.play();
        r.many (23);
        const float last = r.audio.getSample (0, 15);
        REQUIRE (std::abs (last) > .01f);
        r.p.stopDemoPreview (mode != 1);
        REQUIRE (! r.p.demoPreviewActive() && ! r.held());
        if (mode == 2) r.p.setNonRealtime (true);
        if (mode == 3) r.add (M::controllerEvent (1, 64, 127));
        if (mode >= 1 && mode <= 3)
        {
            REQUIRE (r.many (4) < 1.e-6f);
            continue;
        }
        r.block();
        REQUIRE (std::abs (r.audio.getSample (0, 0) - last) < .002f);
        if (mode == 4)
        {
            r.p.setNonRealtime (true);
            REQUIRE (r.many (4) < 1.e-6f);
        }
        else if (mode == 5)
        {
            r.add (M::noteOn (1, 60, .62f));
            REQUIRE (r.many (16) > .001f && r.held() == 1);
        }
        else
        {
            r.many (2);
            REQUIRE (r.audio.getSample (0, 15) == 0.f && r.block() < 1.e-6f);
        }
    }
    std::puts ("PASS manual stop across blocks, hard stop, pedal, input and bounce");
}
void lifecycle()
{
    Run r (511,44100);r.load();
    auto stale=r.p.presetDemo();
    r.play(); REQUIRE (r.many (19)>.001f);
    juce::String error;
    REQUIRE (!r.p.startDemoPreview (error));
    r.p.stopDemoPreview();
    REQUIRE (!r.p.demoPreviewActive() && r.block()<1.e-6f && !r.held());
    r.play();r.many (12);
    REQUIRE (r.block (true)==0 && !r.p.demoPreviewActive() && !r.held());
    r.play();r.many (15);r.p.releaseResources();
    REQUIRE (!r.p.demoPreviewActive() && !r.held() && r.start()==P::DemoStart::failed);
    r.p.setRateAndBufferSizeDetails (96000,r.n);
    r.p.prepareToPlay (96000,r.n);
    r.play(); REQUIRE (r.many (10)>.001f && std::abs (r.p.demoPreviewPpq()-5110./48000)<1.e-6);
    REQUIRE (r.p.importPreset (local ("plain.errasynth")));
    REQUIRE (!r.p.demoPreviewActive() && !r.p.presetDemo() && r.block()<1.e-6f && !r.held());
    std::optional<unsigned> ticket;
    REQUIRE (r.p.tryStartLiveDemoPreview (stale,ticket,error)==P::DemoStart::failed);
    r.load();r.play();r.block();
    juce::MemoryBlock saved;
    r.p.getStateInformation (saved);
    r.p.setStateInformation (saved.getData(),int (saved.getSize()));
    REQUIRE (r.p.presetDemo() && !r.p.demoPreviewActive() && r.block()<1.e-6f && !r.held());
    r.p.setNonRealtime (true); REQUIRE (r.start()==P::DemoStart::failed);
    r.p.setNonRealtime (false);
    REQUIRE (r.p.startDemoPreview (error));
    REQUIRE (r.start()==P::DemoStart::failed);
    float peak=0;
    for(int i=0;i<600 && r.p.demoPreviewActive();++i)
    {
        peak=std::max (peak,r.block());
        REQUIRE (r.held()==0);
        juce::Thread::sleep (2);
    }
    REQUIRE (peak>.001f && !r.p.demoPreviewActive());
    std::puts ("PASS stop, bypass, reprepare, stale, restore, offline isolation");
}
void projectExportEdges()
{
    using namespace errasynth;
    for (bool withWheel : {false, true})
    {
        auto pattern = std::make_unique<NotePattern>();
        auto& p = *pattern;
        p.length = 288;
        if (withWheel)
            REQUIRE (p.wheel.add (0, 8) && p.wheel.add (960, 127) && p.wheel.add (2880, 8));
        const auto target = local (withWheel ? "guard-wheel.mid" : "guard-plain.mid");
        REQUIRE (target.replaceWithText ("untouched"));
        auto reject = [&] {
            const auto before = p.toString();
            juce::String reason;
            juce::MemoryOutputStream out;
            REQUIRE (! writePatternMidiStream (p, out) && out.getDataSize() == 0);
            REQUIRE (! writePatternMidi (p, target, reason, exportfile::Policy::replaceConfirmed) && reason.isNotEmpty());
            REQUIRE (target.loadFileAsString() == "untouched" && p.toString() == before);
        };
        p.place ({0, 57, .8f, 360}); reject();
        p.notes[0].length = 289; reject();
        p.notes[0] = {288, 57, .8f, 1}; reject();
        p.notes[0].start = 300; reject();
        p.swing = 1.f;
        p.notes[0] = {264, 57, .8f, 13}; reject();
        p.notes[0] = {276, 57, .8f, 1}; reject();
        p.swing = 0.f;
        p.notes[0] = {144, 57, .001f, 144}; reject();
        p.notes[0].velocity = .8f;
        p.place ({0, 57, .8f, 145}); reject();
        p.notes[1].length = 144;
        juce::String why;
        REQUIRE (writePatternMidi (p, target, why, exportfile::Policy::replaceConfirmed));
        juce::MemoryBlock raw;
        REQUIRE (target.loadFileAsData (raw));
        const auto* bytes = static_cast<const unsigned char*> (raw.getData());
        const auto size = raw.getSize();
        REQUIRE (size >= 3 && bytes[size-3] == 255 && bytes[size-2] == 47 && bytes[size-1] == 0);
        juce::MidiFile midi;
        juce::MemoryInputStream stream (raw, false);
        REQUIRE (midi.readFrom (stream) && midi.getNumTracks() == 1);
        const auto& track = *midi.getTrack (0);
        int notes = 0, cc = 0, eot = 0;
        for (int i = 0; i < track.getNumEvents(); ++i)
        {
            const auto& m = track.getEventPointer (i)->message;
            if (m.isNoteOnOrOff())
            {
                REQUIRE (m.isNoteOn() == (notes % 2 == 0));
                REQUIRE (m.getTimeStamp() == ((notes + 1) / 2) * 1440);
                ++notes;
            }
            if (m.isController()) ++cc;
            if (m.isEndOfTrackMetaEvent())
            {
                REQUIRE (i == track.getNumEvents() - 1 && m.getTimeStamp() == 2880);
                ++eot;
            }
        }
        REQUIRE (notes == 4 && eot == 1 && cc == p.wheel.count);
    }
    std::puts ("PASS MIDI loop bounds, swing, reverse retrigger, sole final EOT, no overwrite");
}

void projectWheelClock()
{
    using namespace errasynth;
    for (int n : {64, 127, 256, 257, 512, 1024})
        for (int rate : {44100, 48000})
            for (int bpm : {120, 131})
            {
                auto p = std::make_unique<NotePattern>();
                p->length = 384;
                p->place ({0, 57, .8f, 360});
                REQUIRE (p->wheel.add (0, 11) && p->wheel.add (0, 8) && p->wheel.add (2880, 100));
                auto seq = std::make_unique<NoteSequencer>();
                seq->publish (*p);
                juce::MidiBuffer events;
                const double step = double (bpm) / (60 * rate);
                double start = 0.;
                int count = 0;
                for (int frame = 0; frame < 12. / step; frame += n)
                {
                    const double end = start + n * step;
                    events.clear();
                    seq->process (events, n, start, end, true);
                    start = end;
                    for (auto e : events)
                    {
                        const auto msg = e.getMessage();
                        if (! msg.isNoteOnOrOff()) continue;
                        const bool on = count % 2 == 0;
                        REQUIRE (msg.isNoteOn() == on);
                        const int tick = count / 2 * 384 + (on ? 0 : 360);
                        const int denom = bpm * 96;
                        const auto sample = (std::int64_t (tick) * 60 * rate + denom - 1) / denom;
                        REQUIRE (frame + e.samplePosition == sample);
                        int frames = n - e.samplePosition;
                        REQUIRE (seq->wheel.span (e.samplePosition, frames, 0) == (on ? 8.f : 100.f) / 127.f);
                        ++count;
                    }
                }
                REQUIRE (count == 6 || count == 7); // final block may also contain the next attack
            }
    std::puts ("PASS PROJECT note and CC1 frame alignment, 24 rate/tempo/block combinations");
}


void projectWheelRecall()
{
    // An empty CC1 lane is reversible while PROJECT notes keep sounding.
    // A preset refresh must retire stale gestures, not pose as a new one.
    for (int test = 0; test < 7; ++test)
    {
        Run r (256, 48000, false);
        r.load();
        auto& p = r.p;
        auto pat = std::make_unique<errasynth::NotePattern>();
        pat->length = 384;
        REQUIRE (pat->place ({0, 57, .8f, 360}));
        REQUIRE (pat->wheel.add (0, 8) && pat->wheel.add (960, 127)
                 && pat->wheel.add (1920, 8) && pat->wheel.add (2880, 100));
        p.setNotePattern (*pat);
        p.setInternalBpm (120.);
        p.setInternalRunning (true);
        const bool rest = test == 1 || test == 2 || test == 5;
        r.many (rest ? 358 : 50);
        REQUIRE (! p.projectWheelManual() && r.held() == (rest ? 0 : 1));
        if (test == 2 || test == 5 || test == 6)
        {
            osui::KeyboardWheel mouse (p, osui::KeyboardWheel::Mod);
            if (test == 5) p.findBridge ("mod_wheel")->setValue (.375f);
            if (test == 6) REQUIRE (mouse.begin() && mouse.setRaw (.5f));
            r.load();
            if (test == 6) REQUIRE (! mouse.setRaw (.75f));
        }
        else
        {
            p.notePattern().wheel.count = 0;
            p.notePatternChanged();
            if (test == 3) r.add (M::controllerEvent (1, 1, 0));
            if (test == 4) r.add (M::noteOn (2, 81, .7f));
            r.many (4);
            if (test == 4) r.add (M::noteOff (2, 81));
            r.block();
            REQUIRE (! p.noteSequencer().wheel.lane);
            p.setNotePattern (*pat);
        }
        r.many (376);
        REQUIRE (p.notePattern().toString() == pat->toString());
        REQUIRE (p.projectWheelManual() == (test >= 3));
        REQUIRE ((p.noteSequencer().wheel.lane != nullptr) == (test < 3));
        p.setInternalRunning (false);
        r.block();
        REQUIRE (! p.projectWheelManual() && ! p.noteSequencer().wheel.running);
    }
    std::puts ("PASS PROJECT wheel clear/restore, recall, stale gesture, real takeover and stop");
}


void projectExpression()
{
    using NP = errasynth::NotePattern;
    using Choice = P::PresetDemo::WheelCopy;
    using W = errasynth::PatternWheel;
    static_assert (std::is_trivially_copyable_v<NP>);
    auto alg = std::make_unique<NP>();
    const auto old = alg->toString();
    REQUIRE (NP::fromString (old).toString() == old && old.find ("cc1=") == std::string::npos);
    for (const char* bad : { "cc1=1,0:128;", "cc1=2,2:3,1:6;", "cc1=1,1:7", "cc1=2,0:8;",
                             "cc1=1,0:8;cc1=1,0:5;", "cc1=1,245759:1;", "cc1=20000000,0:0;" })
    {
        bool ok = true;
        REQUIRE (! NP::fromString (old + bad, &ok).wheel.count && ! ok);
    }
    W dense;
    for (int i = 0; i < 17; ++i) REQUIRE (dense.add (i, i));
    REQUIRE (! dense.fits (960));
    W cap;
    for (int i = 0; i < W::capacity; ++i) REQUIRE (cap.add (10 * i, i % 128));
    REQUIRE (cap.fits (10240) && ! cap.add (10240, 0));
    auto d = std::make_unique<P::PresetDemo>();
    d->division = 960; d->pattern.length = 96; d->modWheelCount = 2;
    d->events = { {0,145,60,90}, {25,177,1,12}, {25,177,1,114}, {90,129,60,0} };
    W copy;
    REQUIRE (d->projectWheel (copy) == Choice::available && copy.count == 2 && copy.value (1) == 114);
    d->events[2].status = 176;
    REQUIRE (d->projectWheel (copy) == Choice::channels && ! copy.count);
    d->events[2].status = 177; d->division = 1000;
    d->events[2].tick = 26;
    REQUIRE (d->projectWheel (copy) == Choice::grid && ! copy.count);
    d->division = 960; d->events[2].tick = 961;
    REQUIRE (d->projectWheel (copy) == Choice::grid && ! copy.count);
    d->events[2].tick = 960;
    REQUIRE (d->projectWheel (copy) == Choice::boundary && ! copy.count);
    d->events[1].tick = 0;
    REQUIRE (d->projectWheel (copy) == Choice::boundary && ! copy.count);
    d->events[2].value = 12;
    REQUIRE (d->projectWheel (copy) == Choice::available && copy.tick (1) == 960);
    d->events.clear(); d->modWheelCount = 17;
    for (int i = 0; i < 17; ++i) d->events.push_back ({i, 176, 1, i});
    REQUIRE (d->projectWheel (copy) == Choice::density && ! copy.count);
    d->modWheelCount = W::capacity + 1;
    REQUIRE (d->projectWheel (copy) == Choice::density && ! copy.count);

    // Delayed first point, ties, wrap and arbitrary seek. Nothing allocates.
    errasynth::NoteSequencer::WheelCursor cursor;
    auto& test = *alg;
    test.length = 96;
    REQUIRE (test.wheel.add (25, 12) && test.wheel.add (25, 114) && test.wheel.add (900, 0));
    juce::MidiBuffer empty;
    cursor.begin (test, empty, 0., 1. / 960., 1, false, false);
    int size = 1024;
    REQUIRE (cursor.span (0, size, 1) < 0 && size == 25);
    size = 1024;
    REQUIRE (cursor.span (25, size, 1) == 114.f / 127.f && size == 875);
    size = 1024;
    REQUIRE (cursor.span (900, size, 1) == 0 && size == 60);
    size = 1024;
    REQUIRE (cursor.span (960, size, 1) < 0 && size == 25);
    cursor.begin (test, empty, 14.75, 1. / 960., 1, false, false);
    REQUIRE (cursor.span (0, size, 1) == 114.f / 127.f);
    REQUIRE (cursor.span (0, size, 2) < 0);
    cursor.begin (test, empty, 0., .001, 2, false, false);
    REQUIRE (cursor.span (40, size, 2) < 0);
    cursor.reset(); test.wheel.count = 0;
    REQUIRE (test.wheel.add (0,0) && test.wheel.add (424,120) && test.wheel.add (960,0));
    REQUIRE (test.wheel.fits (960) && NP::fromString (test.toString()).wheel == test.wheel);
    cursor.begin (test, empty, 0., 1. / 960., 1, false, false);
    size = 128;
    REQUIRE (cursor.span (959, size, 1) == 120.f / 127.f && size == 1);
    REQUIRE (cursor.span (960, size, 1) == 0.f);
    std::puts ("PASS PROJECT CC1 exact clock, closed end, chase/loop, channel, bounds and malformed histories");

    for (int n : { 64, 257, 1024 })
    {
        Run r (n, 48000, false);
        r.load(); auto& p = r.p;
        auto original = p.presetDemo();
        auto pat = std::make_unique<NP> (original->pattern);
        REQUIRE (original->projectWheel (pat->wheel) == Choice::available);
        REQUIRE (pat->wheel.count == 2 && pat->wheel.tick (1) == 960);
        pat->notes[0].pitch = 64;
        pat->notes[0].velocity = .75f;
        r.set ("osc_1_level", .12f);
        const int slot = p.connectModulation ("mod_wheel", "osc_1_level");
        REQUIRE (slot > 0);
        r.set (("modulation_" + std::to_string (slot) + "_amount").c_str(), .25f);
        p.setInternalBpm (120.);
        p.setNonRealtime (n == 1024);
        r.set ("mod_wheel", .375f);
        p.setNotePattern (*pat);
        p.setInternalRunning (true);
        auto drive = [&] (int samples) { return r.many (samples / n); };
        drive (5400);
        const auto high = drive (9600);
        drive (18000);
        const auto low = drive (9600);
        drive (13000);
        const auto loop = drive (7600);
        std::printf ("CC1 block %d levels %.7f -> %.7f -> %.7f, physical %.6f\n", n, high, low, loop,
                     vital::LiveDemoAccess::wheel (*p.engine().getEngine(), 0));
        REQUIRE (high > low * 1.5f && loop > low * 1.5f);
        REQUIRE (vital::LiveDemoAccess::wheel (*p.engine().getEngine(), 0) == .375f);
        REQUIRE (p.engine().getControls().at ("mod_wheel")->value() == .375f);
        // A seek retires all old notes. Start new voices at both targets:
        // a status read from an empty voice pool is not a wheel sample.
        pat->place ({24, 67, .8f, 48}); pat->place ({120, 69, .8f, 48});
        p.setNotePattern (*pat);
        p.setLocatePpq (1.25); r.block();
        std::printf ("seek %.6f held %d\n", p.randomValue ("mod_wheel"), r.held());
        REQUIRE (r.held() == 1);
        REQUIRE (std::abs (p.randomValue ("mod_wheel") - 16.f / 127.f) < .001f);
        p.setLocatePpq (.25); r.block();
        REQUIRE (std::abs (p.randomValue ("mod_wheel") - 103.f / 127.f) < .001f);
        if (n == 64) r.add (M::controllerEvent (1, 1, 49));
        if (n == 257) p.findBridge ("mod_wheel")->setValue (.25f);
        if (n == 1024) r.set ("mod_wheel", .75f);
        const float external = n == 64 ? 49.f / 127.f : n == 257 ? .25f : .75f;
        r.block(); REQUIRE (p.noteSequencer().wheel.yielded);
        REQUIRE (std::abs (p.randomValue ("mod_wheel") - external) < .001f);
        drive (51000);
        REQUIRE (std::abs (p.randomValue ("mod_wheel") - external) < .001f);
        p.setInternalRunning (false); r.block();
        REQUIRE (! p.noteSequencer().wheel.running && ! p.noteSequencer().wheel.lane);
        REQUIRE (std::abs (vital::LiveDemoAccess::wheel (*p.engine().getEngine(), 0) - external) < .001f);
        REQUIRE (p.presetDemo() == original);
        if (n == 64)
        {
            juce::MemoryBlock state; p.getStateInformation (state);
            Run fresh (n, 48000, false);
            fresh.p.setStateInformation (state.getData(), int (state.getSize()));
            REQUIRE (fresh.p.notePattern().toString() == pat->toString());
            REQUIRE (fresh.p.presetDemo()->smf == original->smf);
            fresh.p.setInternalRunning (true);
            REQUIRE (fresh.many (92) > .001f && fresh.p.noteSequencer().wheel.lane);
            REQUIRE (fresh.block (true) == 0 && ! fresh.p.noteSequencer().wheel.lane);
            const auto path = local ("with-wheel.errasynth");
            REQUIRE (p.savePresetCopyWithProjectDemo (path, p.notePatternRevision(), p.previewEditEpoch()).wasOk());
            REQUIRE (fresh.p.importPreset (path));
            REQUIRE (fresh.p.presetDemo()->projectWheel (copy) == Choice::available && copy == pat->wheel);
            REQUIRE (fresh.p.presetDemo()->pattern.notes[0].pitch == 64);
        }
    }
    Run host;
    host.load();
    auto orig = host.p.presetDemo();
    *alg = orig->pattern;
    REQUIRE (orig->projectWheel (alg->wheel) == Choice::available);
    host.p.setNotePattern (*alg); host.clock.running = true; host.p.setInternalRunning (true);
    REQUIRE (host.many (12) < 1.e-6f && ! host.held() && ! host.p.noteSequencer().wheel.lane);
    {
        Run a (257, 44100, false);
        a.load(); auto& processor = a.p;
        processor.setNotePattern (*alg);
        processor.setInternalBpm (123.);
        processor.setInternalRunning (true);
        processor.findBridge ("mod_wheel")->setValue (.625f); // after Play, before audio
        a.block();
        REQUIRE (processor.projectWheelManual() && ! processor.noteSequencer().wheel.lane);
        a.block (true); a.block();
        REQUIRE (processor.projectWheelManual());
        processor.setInternalRunning (false); a.block();
        processor.setLocatePpq (0.); processor.setInternalRunning (true); a.block();
        REQUIRE (processor.noteSequencer().wheel.lane && ! processor.projectWheelManual());
        a.midi.addEvent (M::noteOn (2, 81, .7f), 256); a.block();
        REQUIRE (processor.projectWheelManual() && ! processor.noteSequencer().wheel.lane);
        a.add (M::noteOff (2, 81)); processor.setInternalRunning (false); a.block();
        processor.setLocatePpq (0.); processor.setInternalRunning (true); a.block();
        REQUIRE (processor.noteSequencer().wheel.lane);
        osui::KeyboardWheel mouse (processor, osui::KeyboardWheel::Mod);
        REQUIRE (mouse.begin() && mouse.setRaw (.5f)); a.block(); mouse.end(); a.block();
        REQUIRE (processor.projectWheelManual() && ! processor.noteSequencer().wheel.lane);
        REQUIRE (vital::LiveDemoAccess::wheel (*processor.engine().getEngine(), 0) == .5f);
        REQUIRE (vital::LiveDemoAccess::wheel (*processor.engine().getEngine(), 1) == .5f);
        processor.setInternalRunning (false); a.block();
        processor.setLocatePpq (0.); processor.setInternalRunning (true);
        a.midi.addEvent (M::controllerEvent (1, 1, 0), 256); a.block();
        REQUIRE (processor.projectWheelManual() && ! processor.noteSequencer().wheel.lane);
        REQUIRE (vital::LiveDemoAccess::wheel (*processor.engine().getEngine(), 0) == 0.f);
        processor.setInternalRunning (false); a.block();
        REQUIRE (! processor.projectWheelManual());
        std::puts ("PASS pre-callback host automation, last-sample keyboard and CC1 zero, bypass, restart and mouse");
    }

    std::puts ("PASS PROJECT CC1 audio, host, hardware and UI writes, stop, reload, bypass, save and host-only");
}


void originalPerformanceCopy()
{
    Run r;
    r.load();
    const auto a = r.p.presetDemo();
    REQUIRE (a->modWheelCount == 2 && a->pitchBendCount == 0);
    // Two tracks, running status, channel 16, repeated and centred wheel values.
    // Controller 33 is not CC1. Data bytes inside meta events are not messages.
    std::vector<unsigned char> smf {
        'M','T','h','d',0,0,0,6,0,1,0,2,0,96,
        'M','T','r','k',0,0,0,12, 0,144,60,90, 96,128,60,0, 0,255,47,0,
        'M','T','r','k',0,0,0,0, 0,255,1,3,176,1,224,
        0,191,1,0, 0,1,0, 0,33,10, 0,239,0,64, 12,127,127, 84,0,64, 0,255,47,0 };
    smf[41] = (unsigned char) (smf.size() - 42);
    auto doc = json::parse (local ("plain.errasynth").loadFileAsString().toStdString());
    doc["erra_demo"] = { { "version", 1 }, { "smfBase64", juce::Base64::toBase64 (smf.data(), smf.size()).toStdString() } };
    REQUIRE (local ("wheels.errasynth").replaceWithText (juce::String (doc.dump())));
    REQUIRE (r.p.importPreset (local ("wheels.errasynth")));
    const auto d = r.p.presetDemo();
    REQUIRE (d && d->modWheelCount == 2 && d->pitchBendCount == 3 && d->otherControlCount == 1);
    REQUIRE (d->events.size() == 4 && d->pattern.count == 1);
    REQUIRE (osui::PresetDemoRoll::writeMidi (local ("original.mid"), d));
    juce::MemoryBlock bytes;
    REQUIRE (local ("original.mid").loadFileAsData (bytes) && bytes == juce::MemoryBlock (smf.data(), smf.size()));

    juce::Component parent;
    parent.setVisible (true);
    osui::DemoProjectCopy prompt (r.p);
    parent.addChildComponent (prompt);
    prompt.setSize (1060, 643);
    int saves = 0, copies = 0;
    prompt.onExport = [&] (auto source) { REQUIRE (source == d); ++saves; };
    prompt.onConfirmed = [&] (auto) { ++copies; };
    auto click = [&] (const char* id) {
        auto* b = dynamic_cast<juce::Button*> (prompt.findChildWithID (id));
        REQUIRE (b && b->isVisible());
        auto cb = b->onClick;
        cb();
    };
    const auto revision = r.p.notePatternRevision();
    prompt.open (d);
    REQUIRE (prompt.getName().contains ("CC1"));
    REQUIRE (! prompt.getName().contains ("channel 1") && ! prompt.getName().contains (juce::String::fromUTF8 ("通道 1")));
    click ("rollDemoCopyCancel");
    prompt.open (d);
    click ("rollDemoCopyExport");
    REQUIRE (saves == 1 && copies == 0 && r.p.notePatternRevision() == revision);
    prompt.open (d);
    auto old = dynamic_cast<juce::Button*> (prompt.findChildWithID ("rollDemoCopyExport"))->onClick;
    prompt.dismiss();
    // Keep the first track only. The existing chord fixture deliberately
    // overlaps the same pitch across two channels and cannot be copied.
    smf.resize (34);
    smf[9] = 0;
    smf[11] = 1;
    doc["erra_demo"]["smfBase64"] = juce::Base64::toBase64 (smf.data(), smf.size()).toStdString();
    REQUIRE (local ("notes.errasynth").replaceWithText (juce::String (doc.dump())));
    REQUIRE (r.p.importPreset (local ("notes.errasynth")));
    prompt.open (r.p.presetDemo());
    REQUIRE (! prompt.findChildWithID ("rollDemoCopyExport"));
    old();
    click ("rollDemoCopyConfirm");
    REQUIRE (saves == 1 && copies == 1);
    // One note on channel 2. Channel 16 only carries controllers, and
    // repeating the same tempo in a separate track is not a tempo change.
    smf[9] = 1;
    smf[11] = 2;
    smf[23] = 145;
    smf[27] = 129;
    smf.insert (smf.end(), { 'M','T','r','k',0,0,0,22,
        0,255,81,3,7,161,32, 0,191,1,48, 48,255,81,3,7,161,32, 48,255,47,0 });
    const auto zh = osui::UiSettings::get().factLanguage() == "zh";
    for (bool changing : { false, true })
    {
        if (changing) smf[smf.size() - 5] = 64;
        doc["erra_demo"]["smfBase64"] = juce::Base64::toBase64 (smf.data(), smf.size()).toStdString();
        REQUIRE (local ("timing.errasynth").replaceWithText (juce::String (doc.dump())));
        REQUIRE (r.p.importPreset (local ("timing.errasynth")));
        auto source = r.p.presetDemo();
        REQUIRE (source && source->modWheelCount == 1 && source->pattern.count == 1);
        r.set ("mod_wheel", .625f);
        r.set ("pitch_wheel", -.375f);
        prompt.open (source);
        const auto text = prompt.getName();
        REQUIRE (text.contains (juce::String::fromUTF8 (zh ? "通道 1 导出" : "export on channel 1")));
        REQUIRE (! text.contains (juce::String::fromUTF8 (zh ? "合并" : "merge")));
        REQUIRE (text.contains (juce::String::fromUTF8 (zh ? "不复制变速" : "Tempo changes")) == changing);
        click ("rollDemoCopyCancel");
        if (changing)
            REQUIRE (! osui::PresetDemoRoll::writeMidi (local ("timing.mid"), source));
        REQUIRE (osui::PresetDemoRoll::writeMidi (local ("timing.mid"), source,
                                                  errasynth::exportfile::Policy::replaceConfirmed));
        juce::MemoryBlock saved;
        REQUIRE (local ("timing.mid").loadFileAsData (saved) && saved == juce::MemoryBlock (smf.data(), smf.size()));
        REQUIRE (r.p.engine().getControls().at ("mod_wheel")->value() == .625f);
        REQUIRE (r.p.engine().getControls().at ("pitch_wheel")->value() == -.375f);
    }
    std::puts ("PASS repeated vs changed tempo, note channel 2, controls on 16, wheel values intact");
    std::puts ("PASS original MIDI bytes, per-channel CC1/bend counts, copy, cancel, stale action and notes only");
}


void oversamplingDisplay()
{
    struct NoTempo final : juce::AudioPlayHead
    {
        bool play = true, record = false;
        juce::Optional<PositionInfo> getPosition() const override
        {
            PositionInfo info;
            info.setIsPlaying (play);
            info.setIsRecording (record);
            info.setPpqPosition (2.0);
            return info;
        }
    } noTempo;
    Run r (128, 48000, false);
    r.p.setPlayHead (&noTempo);
    auto& prefs = osui::UiSettings::get();
    const auto language = prefs.factLanguage();
    osui::ControlChoice box (r.p, "oversampling", osui::kBodyText);
    const auto restart = [&] (int rate) {
        r.p.releaseResources();
        r.p.setRateAndBufferSizeDetails (rate, r.n);
        r.p.prepareToPlay (rate, r.n);
        box.syncFromEngine();
    };
    REQUIRE (r.p.appliedOversampling() == 1 && r.p.effectiveOversampling() == 2);
    r.block();
    box.setSelectedId (4, juce::sendNotificationSync);
    r.block();
    REQUIRE (std::string (r.p.rateWaitReason()) == "host playing");
    restart (48000);
    REQUIRE (r.p.appliedOversampling() == 1 && r.p.effectiveOversampling() == 2);
    noTempo.play = false;
    noTempo.record = true;
    r.block();
    REQUIRE (std::string (r.p.rateWaitReason()) == "host recording");
    restart (48000);
    REQUIRE (r.p.appliedOversampling() == 1);
    noTempo.record = false;
    r.block();
    // A settings refresh can arrive after JUCE updates the combo but before
    // the asynchronous change message. The new choice must survive the refresh.
    box.setSelectedId (2, juce::sendNotificationAsync);
    box.syncFromEngine();
    REQUIRE (box.getSelectedId() == 2);
    REQUIRE (osui::engineRawValue (r.p, "oversampling") == 1.0f);
    // A later engine change must still win, even if an earlier UI notification
    // has not been dispatched yet. Passive refreshes never write the old ID.
    r.p.setControlValue ("oversampling", 2.0f);
    juce::MessageManager::getInstance()->runDispatchLoopUntil (12);
    box.syncFromEngine();
    REQUIRE (box.getSelectedId() == 3 && osui::engineRawValue (r.p, "oversampling") == 2.0f);
    std::puts ("PASS asynchronous oversampling choice survives refresh and yields to later input");
    for (int i : { 0, 3, 2, 1 })
    {
        const auto previous = r.p.appliedOversampling();
        box.setSelectedId (i + 1, juce::sendNotificationSync);
        for (const auto* lang : { "zh", "en" })
        {
            prefs.setFactLanguage (lang);
            box.syncFromEngine();
            REQUIRE (box.getText().endsWith ("*") && box.getSelectedId() == i + 1);
            REQUIRE (box.getTooltip().contains (juce::String::fromUTF8 (
                        lang[0] == 'z' ? "待生效" : "pending")));
            for (int j = 0; j < 4; ++j) REQUIRE (box.getItemText (j).endsWith ("*") == (j == i));
        }
        r.p.prepareToPlay (48000, r.n);
        REQUIRE (r.p.appliedOversampling() == previous);
        restart (48000);
        REQUIRE (box.getSelectedId() == i + 1 && ! box.getText().contains ("*"));
        REQUIRE (r.p.appliedOversampling() == i && r.p.effectiveOversampling() == (1 << i));
    }
    box.setSelectedId (4, juce::sendNotificationSync);
    restart (96000);
    REQUIRE (r.p.appliedOversampling() == 3 && r.p.effectiveOversampling() == 4);
    restart (192000);
    REQUIRE (r.p.appliedOversampling() == 3 && r.p.effectiveOversampling() == 2);
    r.p.setPlayHead (nullptr);
    prefs.setFactLanguage (language);
    std::puts ("PASS requested and active oversampling, clock without BPM, four choices, high sample rates");
}

void projectTempoLabels()
{
    Run r (128, 48000, false);
    auto& settings = osui::UiSettings::get();
    const auto oldLanguage = settings.factLanguage();
    osui::DemoProjectCopy prompt (r.p);
    prompt.setSize (1060, 610);
    auto doc = json::parse (local ("plain.errasynth").loadFileAsString().toStdString());
    const auto load = [&] (bool withTempo)
    {
        // 64 BPM or the MIDI default, a note spanning one beat.
        std::vector<unsigned char> smf {
            'M','T','h','d',0,0,0,6,0,0,0,1,0,96, 'M','T','r','k',0,0,0,0 };
        if (withTempo) smf.insert (smf.end(), { 0,255,81,3,14,78,28 });
        smf.insert (smf.end(), { 0,144,60,90, 96,128,60,0, 0,255,47,0 });
        smf[21] = (unsigned char) (smf.size() - 22);
        doc["erra_demo"] = { { "version", 1 }, { "smfBase64", juce::Base64::toBase64 (smf.data(), smf.size()).toStdString() } };
        REQUIRE (local ("clock.errasynth").replaceWithText (juce::String (doc.dump())));
        REQUIRE (r.p.importPreset (local ("clock.errasynth")));
    };
    auto check = [&] (const char* en, const char* zh)
    {
        const auto original = r.p.presetDemo();
        const auto revision = r.p.notePatternRevision();
        for (bool chinese : {false, true})
        {
            settings.setFactLanguage (chinese ? "zh" : "en");
            prompt.open (original);
            REQUIRE (prompt.getName().contains (juce::String::fromUTF8 (chinese ? zh : en)));
            prompt.dismiss();
            REQUIRE (r.p.presetDemo() == original && r.p.notePatternRevision() == revision);
        }
    };
    r.p.setInternalBpm (122.5);
    load (false);
    check ("DEMO 120 BPM (default). PROJECT uses 122.5 BPM (internal).",
           "DEMO 120 BPM（默认）。PROJECT 采用 122.5 BPM（内部）。");
    load (true);
    r.clock.bpm = 147.25;
    r.p.setPlayHead (&r.clock);
    r.block();
    r.p.setPlayHead (nullptr);
    check ("DEMO 64 BPM. PROJECT uses 147.25 BPM (last host report).",
           "DEMO 64 BPM。PROJECT 采用 147.25 BPM（宿主上次上报）。");
    r.load();
    check ("Tempo changes skipped. PROJECT uses 147.25 BPM (last host report).",
           "不复制变速。PROJECT 采用 147.25 BPM（宿主上次上报）。");
    r.clock.bpm = 301.;
    r.p.setPlayHead (&r.clock);
    r.block();
    check ("PROJECT tempo unavailable.", "PROJECT 速度不可用。");
    settings.setFactLanguage (oldLanguage);
    std::puts ("PASS DEMO and PROJECT tempo labels, last host report, both languages, no edit");
}

void projectSaveSessions()
{
    Run r;
    r.load();
    osui::ProjectDemoSave box (r.p);
    box.setVisible (false);
    box.setSize (1060, 643);
    auto button = [&] (const char* id) -> juce::Component& {
        auto* b = dynamic_cast<juce::Button*> (box.findChildWithID (id));
        REQUIRE (b && b->isVisible() && b->onClick);
        return *b;
    };
    auto drain = [] {
        bool reached = false;
        REQUIRE (juce::MessageManager::callAsync ([&] { reached = true; }));
        for (int n = 0; ! reached && n < 100; ++n)
            juce::MessageManager::getInstance()->runDispatchLoopUntil (10);
        REQUIRE (reached);
    };
    auto mouse = [] (juce::Component& c) {
        const auto now = juce::Time::getCurrentTime();
        return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), { 2, 2 },
                                 juce::ModifierKeys::leftButtonModifier, 1, 0, 0, 0, 0,
                                 &c, &c, now, { 2, 2 }, now, 1, false);
    };
    const juce::KeyPress enter (juce::KeyPress::returnKey), esc (juce::KeyPress::escapeKey);
    const auto choose = "rollProjectSaveChoose", cancel = "rollProjectSaveCancel";
    bool clean = true;
    for (auto id : { choose, cancel })
        for (const juce::String gesture : { "Return", "callAsync", "mouse" })
        {
            r.p.setNotePattern (r.p.presetDemo()->pattern);
            box.open();
            auto& old = button (id);
            if (gesture == "Return")
                REQUIRE (old.keyPressed (enter));
            else if (gesture == "callAsync")
                REQUIRE (juce::MessageManager::callAsync (static_cast<juce::Button&> (old).onClick));
            else
                old.mouseDown (mouse (old));
            REQUIRE (box.keyPressed (esc) && ! box.isVisible());
            box.open();
            const auto prompt = box.getName();
            // A stray Choose must be observable without ever opening a native dialog.
            const auto revision = r.p.notePatternRevision();
            r.p.setNotePattern ({});
            REQUIRE (revision != r.p.notePatternRevision());
            if (gesture == "mouse")
                button (id).mouseUp (mouse (button (id)));
            drain();
            const bool untouched = box.isVisible() && box.getName() == prompt;
            std::printf ("save reopen %s %s untouched=%d\n", id, gesture.toRawUTF8(), int (untouched));
            clean &= untouched;
            if (box.isVisible()) box.mouseDown (mouse (box));
            REQUIRE (! box.isVisible());
        }
    REQUIRE (clean);
    r.p.setNotePattern (r.p.presetDemo()->pattern);
    box.open();
    r.p.setNotePattern ({});
    REQUIRE (button (choose).keyPressed (enter));
    drain();
    REQUIRE (box.getName().contains ("Copy not saved"));
    auto& close = button (cancel);
    close.mouseDown (mouse (close));
    close.mouseUp (mouse (close));
    REQUIRE (! box.isVisible());
    box.open();
    REQUIRE (button (cancel).keyPressed (enter));
    drain();
    REQUIRE (! box.isVisible());
    // A copied action must be inert as soon as the prompt retires. Restoring
    // visibility alone must never re-authorise it, even before the next open.
    box.open();
    auto retired = static_cast<juce::Button&> (button (cancel)).onClick;
    REQUIRE (box.keyPressed (esc));
    box.setVisible (true);
    retired();
    REQUIRE (box.isVisible());
    box.setVisible (false);
    struct Reopen final : juce::ComponentListener
    {
        bool opened = false;
        void componentVisibilityChanged (juce::Component& c) override
        {
            if (! opened && ! c.isVisible())
            {
                opened = true;
                static_cast<osui::ProjectDemoSave&> (c).open();
            }
        }
    } listener;
    box.open();
    box.addComponentListener (&listener);
    auto previous = static_cast<juce::Button&> (button (cancel)).onClick;
    auto& target = button (cancel);
    target.mouseDown (mouse (target));
    target.mouseUp (mouse (target));
    box.removeComponentListener (&listener);
    previous();
    drain();
    REQUIRE (listener.opened && box.isVisible());
    REQUIRE (button (cancel).keyPressed (enter));
    drain();
    REQUIRE (! box.isVisible());
    std::puts ("PASS retired actions stay invalid across visibility changes and synchronous reopening");
    std::puts ("PASS PROJECT save sessions, queued Return, posted callbacks, mouse and Escape");
}
void presetFileActions()
{
    using osui::presetSave::resolve;
    using osui::presetSave::suffix;
    // Use the same resolver as the Options menu, without starting a file manager.
    const auto docs = local ("Test Documents");
    const auto defaultRoot = docs.getChildFile ("ErraSynth/Presets");
    const auto other = local ("My Sounds");
    const auto library = other.getChildFile ("Presets");
    REQUIRE (defaultRoot.createDirectory().wasOk() && library.createDirectory().wasOk());
    juce::File opened;
    auto select = [&] (juce::String setting, juce::String env)
    {
        opened = juce::File();
        return osui::presetfolder::open (setting, env, docs, [&] (const auto& path)
        {
            opened = path;
            return true;
        });
    };
    REQUIRE (select ({}, {}).isEmpty() && opened == defaultRoot);
    REQUIRE (select ({}, other.getFullPathName()).isEmpty() && opened == library);
    REQUIRE (select (other.getFullPathName(), docs.getFullPathName()).isEmpty() && opened == library);
    const auto empty = docs.getChildFile ("Missing");
    REQUIRE (select (empty.getFullPathName(), {}).isNotEmpty());
    REQUIRE (opened == juce::File() && ! empty.exists());
    REQUIRE (select (empty.getChildFile ("Subfolder").getFullPathName(), {}).isNotEmpty());
    REQUIRE (opened == defaultRoot && ! empty.exists());
    REQUIRE (osui::presetfolder::open ({}, {}, docs, [] (auto) { return false; }).isNotEmpty());
    std::puts ("PASS presets folder selection, fallback and no writes");

    // Model a chooser that returned only the title, including a dot in the title.
    const auto source = library.getChildFile ("Source.errasynth");
    auto original = json::parse (local ("live.errasynth").loadFileAsString().toStdString());
    original["tags"] = json::array ({"House", "Lead"});
    REQUIRE (source.replaceWithText (juce::String (original.dump())));
    Run r;
    auto& p = r.p;
    REQUIRE (p.importPreset (source) && p.presetDemo());
    const auto demo = p.presetDemo()->smf;
    const auto epoch = p.previewEditEpoch();
    const auto seq = p.lastImportSeq.load();
    r.clock.running = true;
    r.clock.bpm = 125.;
    r.many (8);
    REQUIRE (p.previewEditEpoch() == epoch && p.lastImportSeq.load() == seq);
    const auto picked = library.getChildFile ("My Lead v1.2");
    REQUIRE (resolve (picked, suffix (1)).file.getFileName() == "My Lead v1.2.vital");
    REQUIRE (resolve (picked, suffix (3)).file.getFileName() == "My Lead v1.2.fxp");
    REQUIRE (resolve (picked, suffix (0)).file == juce::File());
    REQUIRE (resolve (source, suffix (1)).file == juce::File());
    REQUIRE (resolve (library.getChildFile ("Other.vital"), suffix (2)).file == juce::File());
    const auto dest = resolve (picked, suffix (2));
    REQUIRE (dest.file == library.getChildFile ("My Lead v1.2.errasynth"));
    REQUIRE (dest.problem().isEmpty() && p.savePreset (dest.file));
    REQUIRE (! picked.exists() && ! picked.withFileExtension ("vital").exists());
    REQUIRE (dest.problem().isNotEmpty() && resolve (picked, suffix (2)).problem().isNotEmpty());
    REQUIRE (resolve (dest.file, suffix (2)).problem().isEmpty());
    const auto saved = json::parse (dest.file.loadFileAsString().toStdString());
    REQUIRE (saved["tags"] == original["tags"] && saved["preset_name"] == "My Lead v1.2");
    REQUIRE (saved["erra_demo"]["smfBase64"] == original["erra_demo"]["smfBase64"]);
    REQUIRE (p.importPreset (local ("plain.errasynth")) && ! p.presetDemo());
    REQUIRE (p.importPreset (dest.file) && p.presetDemo() && p.presetDemo()->smf == demo);
    REQUIRE (json::parse (source.loadFileAsString().toStdString()) == original);
    std::puts ("PASS format choice, collision check and native DEMO, CC1 and tags after save and reload");
}

void projectDemoCopy()
{
    using Pattern = errasynth::NotePattern;
    Run r (128, 48000, false);
    r.load();
    auto& p = r.p;
    p.setInternalRunning (false);
    p.setInternalBpm (150.);
    Pattern pat;
    pat.length = 384;
    pat.swing = .5f;
    // Place an exact same-key retrigger out of order. Swing shifts 24 to 30.
    pat.place ({48, 70, 1.f, 36});
    pat.place ({24, 70, .654f, 18});
    pat.place ({0, 56, .75f, 96});
    p.setNotePattern (pat);
    const auto source = local ("live.errasynth");
    const auto original = source.loadFileAsString();
    const auto old = p.presetDemo();
    const auto name = p.engine().getPresetName();
    const auto dir = p.lastPresetDir;
    const auto seq = p.lastImportSeq.load();
    const auto history = p.undoDepth();
    const auto revision = p.notePatternRevision();
    const auto epoch = p.previewEditEpoch();
    const auto generation = P::presetLibraryGeneration();
    auto state = [&] { juce::MemoryBlock b; p.getStateInformation (b); REQUIRE (b.getSize()); return b; };
    auto save = [&] (const juce::File& f) {
        return p.savePresetCopyWithProjectDemo (f, p.notePatternRevision(), p.previewEditEpoch());
    };
    auto read = [] (const juce::File& f) { return json::parse (f.loadFileAsString().toStdString()); };
    auto copy = local ("project-copy.errasynth");
    const auto before = state();
    r.play();
    REQUIRE (r.many (8) > .001f);
    REQUIRE (save (source).failed() && save (local ("wrong.vital")).failed());
    REQUIRE (save (local ("wrong.fxp")).failed() && save (local ("missing/x.errasynth")).failed());
    REQUIRE (save (copy).wasOk() && save (copy).failed());
    REQUIRE (p.demoPreviewActive() && p.presetDemo() == old && state() == before);
    REQUIRE (p.engine().getPresetName() == name && p.lastPresetDir == dir && p.lastImportSeq == seq);
    REQUIRE (p.undoDepth() == history && p.notePatternRevision() == revision && p.previewEditEpoch() == epoch);
    REQUIRE (p.notePattern() == pat && P::presetLibraryGeneration() == generation + 1);
    REQUIRE (source.loadFileAsString() == original);
    const auto doc = read (copy);
    REQUIRE (doc.at ("preset_name") == "project-copy" && ! doc.count ("erra_pattern_source"));
    auto fresh = errasynth::demo::decode (doc);
    REQUIRE (fresh && fresh->smf != old->smf && fresh->division == 960 && fresh->bpm == 150.);
    REQUIRE (fresh->events.size() == 7 && fresh->events.front().status == 255);
    REQUIRE (fresh->pattern.length == 384 && fresh->pattern.count == 3 && std::abs (fresh->seconds - 1.6) < 1.e-8);
    REQUIRE (fresh->pattern.notes[1].start == 30 && fresh->pattern.notes[1].length == 18);
    REQUIRE (fresh->pattern.notes[1].pitch == 70 && std::abs (fresh->pattern.notes[1].velocity - 83.f / 127) < 1.e-6f);
    REQUIRE (fresh->pattern.notes[2].start == 48 && fresh->pattern.notes[2].length == 36);
    REQUIRE (! preset_assets::AssetWriter::publishNew (copy, "overwrite", 9) && read (copy) == doc);
    juce::String note;
    const auto snapshot = json::parse (p.engine().stateToStringForFile ({}, note).toStdString());
    REQUIRE (errasynth::demo::decode (snapshot)->smf == old->smf);
    REQUIRE (errasynth::writePatternMidi (pat, local ("plain.mid"), note));
    juce::MidiFile exported;
    juce::FileInputStream input (local ("plain.mid"));
    REQUIRE (exported.readFrom (input) && exported.getTimeFormat() == 960);
    juce::MidiMessageSequence tempos;
    exported.findAllTempoEvents (tempos);
    REQUIRE (! tempos.getNumEvents());
    std::puts ("PASS explicit copy, swing, retrigger, original SMF, unchanged preview/project, no overwrite");

    p.stopDemoPreview();
    p.setNotePattern ({});
    const auto other = local ("other.errasynth");
    REQUIRE (p.savePresetCopyWithProjectDemo (other, revision, epoch).failed());
    const auto emptyRevision = p.notePatternRevision();
    p.setStateInformation (before.getData(), int (before.getSize()));
    REQUIRE (p.notePattern() == pat && p.presetDemo()->smf == old->smf);
    REQUIRE (p.savePresetCopyWithProjectDemo (other, p.notePatternRevision(), epoch).failed());
    REQUIRE (p.notePatternRevision() != emptyRevision && ! other.exists());
    REQUIRE (p.savePreset (local ("normal.errasynth")));
    REQUIRE (errasynth::demo::decode (read (local ("normal.errasynth")))->smf == old->smf);
    REQUIRE (p.importPreset (local ("plain.errasynth")) && ! p.presetDemo());
    REQUIRE (p.savePreset (local ("sound-only.errasynth")) && ! read (local ("sound-only.errasynth")).count ("erra_demo"));
    REQUIRE (save (local ("from-plain.errasynth")).wasOk() && ! p.presetDemo());
    REQUIRE (p.importPreset (copy) && p.presetDemo()->smf == fresh->smf && p.notePattern() == pat);
    r.block();
    r.play();
    REQUIRE (r.many (32) > .001f);
    r.many (800);
    REQUIRE (! p.demoPreviewActive() && ! r.held());
    REQUIRE (p.savePreset (local ("again.errasynth")));
    REQUIRE (errasynth::demo::decode (read (local ("again.errasynth")))->smf == fresh->smf);
    std::puts ("PASS host restore and ordinary saves keep DEMO separate, explicit copy reloads and plays");

    auto reject = [&] (const Pattern& bad, const char* reason) {
        p.setNotePattern (bad);
        const auto current = state();
        const auto result = save (other);
        std::printf ("refused: %s\n", result.getErrorMessage().toRawUTF8());
        REQUIRE (result.failed() && result.getErrorMessage().contains (reason));
        REQUIRE (! other.exists() && state() == current && p.presetDemo()->smf == fresh->smf);
    };
    reject ({}, "Add notes");
    auto bad = pat;
    bad.notes[1].length = 19;
    reject (bad, "overlapping");
    bad = pat;
    bad.place ({360, 94, .8f, 24});
    reject (bad, "loop");
    bad = pat;
    bad.notes[1].velocity = .001f;
    reject (bad, "velocities");
    p.setInternalBpm (120.);
    bad = pat;
    bad.length = 120 * Pattern::kPpq + 1;
    reject (bad, "60 seconds");
    --bad.length;
    p.setNotePattern (bad);
    REQUIRE (save (local ("sixty.errasynth")).wasOk());
    bad.reset();
    for (int i = 0; i < 121; ++i) bad.place ({0, i, 1.f, 48});
    reject (bad, "simultaneous");
    REQUIRE (source.loadFileAsString() == original && read (copy) == doc);
    std::puts ("PASS empty, overlap, loop, velocity, 60 s boundary and density refusals");

    Run host;
    host.load();
    host.block();
    auto& q = host.p;
    q.setNotePattern (pat);
    auto* s = q.engine().getSample();
    std::vector<float> tone (2048, .12f);
    s->setZoneSample (0, tone.data(), int (tone.size()), 44100);
    s->setZoneSample (s->addZone ({}), tone.data(), int (tone.size()), 44100);
    REQUIRE (q.savePresetCopyWithProjectDemo (other, q.notePatternRevision(), q.previewEditEpoch()).wasOk());
    const auto portable = read (other);
    REQUIRE (preset_assets::zoneCountOf (portable) == 2 && ! preset_assets::hasExternalAssets (portable));
    REQUIRE (! preset_assets::sidecarFor (other).exists());
    REQUIRE (p.importPreset (other) && p.engine().getSample()->zoneCount() == 2);
    REQUIRE (std::abs (p.presetDemo()->bpm - host.clock.bpm) < .001);
    std::puts ("PASS host BPM and portable multi-zone copy");
}
// Run in an empty private profile even on Linux and macOS, where a user
// can launch the instrument without copying any skin files first.
void factorySkin()
{
    const auto missing = local ("No external skins");
    REQUIRE (! missing.exists());
    const auto name = osui::UiSettings::get().themeName();
    REQUIRE (name == "Mist" && ostheme::listSkins (missing).contains (name));
    const auto result = ostheme::applyByName (name, missing);
    REQUIRE (result.ok && result.name == name);
    REQUIRE (ostheme::table()[(size_t) ostheme::ColorId::background].getARGB() == 0xffe3ebedu);
    REQUIRE (ostheme::table()[(size_t) ostheme::ColorId::headingText].getARGB() == 0xff172e3bu);
    ostheme::resetToDefaults();
    std::puts ("PASS Mist default and embedded skin without an external directory");
}

// Explicit PROJECT auditions are transient and must yield audio ownership
// on the first block of host playback, live performance or offline render.
void projectPlayback()
{
    using namespace errasynth;
    for (bool cc : {false, true})
        for (bool reversed : {false, true})
            for (int first : {36, 47})
                for (int cue : {0, 46, 47, 48, 59, 60, 72, 155})
                {
                    auto pat = std::make_unique<NotePattern>();
                    pat->length = 384;
                    pat->swing = 1.f;
                    pat->place ({first, 60, .4f, 96});
                    pat->place ({48, 60, .8f, 48});
                    if (reversed) std::swap (pat->notes[0], pat->notes[1]);
                    if (cc) REQUIRE (pat->wheel.add (0, 85));
                    auto seq = std::make_unique<NoteSequencer>();
                    seq->publish (*pat);
                    juce::MidiBuffer buf;
                    int on = 0, off = 0;
                    const int end = first + 12 + 96;
                    const bool laterAttack = first == 47 && cue < 59;
                    for (int tick = cue; tick <= end + 1 || tick == cue; ++tick)
                    {
                        buf.clear();
                        seq->process (buf, 250, double (tick) / 96., double (tick+1) / 96.,
                                      true, 0, false, false, true);
                        for (auto e : buf)
                        {
                            const auto msg = e.getMessage();
                            REQUIRE (! msg.isAllNotesOff());
                            if (msg.isNoteOn())
                            {
                                const int at = on ? 59 : std::max (48, cue);
                                const int velocity = first == 36 || at < 59 ? 102 : 51;
                                REQUIRE (tick == at && ! e.samplePosition && msg.getVelocity() == velocity);
                                ++on;
                            }
                            if (msg.isNoteOff())
                            {
                                REQUIRE (tick == end && ! e.samplePosition);
                                ++off;
                            }
                        }
                    }
                    // Two distinct attacks can overlap, sharing the later end.
                    REQUIRE (on == int (cue < end) + int (laterAttack) && off == int (cue < end));
                }
    for (int cue : {0, 47, 48, 72})
    {
        auto chord = std::make_unique<NotePattern>();
        chord->swing = 1.f;
        chord->length = 384;
        for (int pitch : {71, 60, 67})
            chord->place ({36, pitch, .5f, pitch == 71 ? 16 : 96});
        chord->place ({48, 71, .8f, 48});
        auto seq = std::make_unique<NoteSequencer>();
        seq->publish (*chord);
        const auto sorted = seq->lastPublished();
        std::vector<int> order, actual;
        for (int j = 0; j < sorted.count; ++j)
            if (std::find (order.begin(), order.end(), sorted.notes[j].pitch) == order.end())
                order.push_back (sorted.notes[j].pitch);
        juce::MidiBuffer buf;
        seq->process (buf, 512, double (cue) / 96., 1., true, 0, false, false, true);
        for (auto e : buf)
            if (e.getMessage().isNoteOn())
                actual.push_back (e.getMessage().getNoteNumber());
        REQUIRE (order.size() == 3 && actual == order);
    }
    auto pat = std::make_unique<NotePattern>();
    pat->length = 1536;
    pat->place ({0, 60, .8f, 300});
    {
        Run r (512,48000,false);
        r.load();
        r.p.setInternalBpm (120.);
        r.p.setNotePattern (*pat);
        r.block();
        for (int i = 0; i < 4; ++i)
        {
            REQUIRE (r.p.startProjectPreview());
            REQUIRE (r.block() > .001f && r.held() == 1 && r.p.sequencerPpq() < .03);
            r.p.stopProjectPreview();
            if (i % 2 == 0) REQUIRE (r.block() < 1.e-6f && ! r.held());
        }
        r.p.setLocatePpq (2.);
        REQUIRE (r.p.startProjectPreview());
        REQUIRE (r.block() > .001f && r.held() == 1 && r.p.sequencerPpq() > 2.);
        r.p.dismissProjectPreview();
        REQUIRE (r.block() < 1.e-6f && ! r.held());
        r.p.setInternalRunning (true);
        r.p.dismissProjectPreview();
        REQUIRE (r.p.internalRunning());
        r.p.setInternalRunning (false);
    }
    for (int mode = 0; mode < 5; ++mode)
    {
        Run r (127);
        r.load();
        r.clock.ppq = 123.;
        r.p.setNotePattern (*pat);
        r.block();
        REQUIRE (r.p.startProjectPreview());
        REQUIRE (r.many (12) > .001f && r.held() == 1);
        if (mode == 0) r.clock.running = true;
        if (mode == 1) r.p.setNonRealtime (true);
        if (mode == 2) r.add (M::noteOn (1, 60, .5f));
        if (mode == 3) r.add (M::controllerEvent (1, 64, 127));
        if (mode == 4) r.play();
        const float level = r.block();
        REQUIRE (! r.p.projectPreviewActive());
        if (mode <= 1 || mode == 3) REQUIRE (level < 1.e-6f && ! r.held());
        if (mode == 2) REQUIRE (r.held() == 1);
        if (mode == 4) REQUIRE (r.p.demoPreviewActive() && r.held() == 1);
    }
    std::puts ("PASS PROJECT preview, swing, stop, seek, host and DEMO handover");
}

void project()
{
    Run r (64,48000,false);r.load();r.p.setInternalRunning (false);
    errasynth::NotePattern pat; pat.count=1;pat.notes[0].pitch=60;pat.notes[0].length=48;
    r.p.setNotePattern (pat);
    r.block();
    juce::MemoryBlock before, during;
    r.p.getStateInformation (before);
    r.play();r.many (470); REQUIRE (r.held()==1);
    r.p.getStateInformation (during);
    REQUIRE (before==during);
    r.p.setInternalRunning (true);
    r.block();
    REQUIRE (r.held()==1 && !r.p.demoPreviewActive() && r.p.notePattern().count==1);
    r.many (260);REQUIRE (!r.held());
    std::puts ("PASS standalone PROJECT takeover, byte-identical state");
}
void mpe()
{
    Run r;r.load();r.set ("mpe_enabled",1);r.p.syncMpeFromControls();
    r.add (M::controllerEvent (1,64,127));r.block();
    REQUIRE (r.start()==P::DemoStart::failed);
    r.add (M::controllerEvent (1,64,0));r.block();
    r.play();r.many (20);
    r.add (M::noteOn (2,60,.75f));r.add (M::noteOn (3,60,.73f));r.block();
    REQUIRE (r.held()==2 && !r.p.demoPreviewActive());
    r.add (M::controllerEvent (1,64,127));r.add (M::noteOff (2,60));r.block();
    REQUIRE (r.held()==1);
    r.add (M::noteOff (3,60)); r.block();
    REQUIRE (!r.held() && r.many (40)>.001f);
    r.add (M::controllerEvent (1,64,0));r.block();r.many (240);
    REQUIRE (!r.p.engine().getEngine()->getNumActiveVoices());
    std::puts ("PASS MPE master pedal, equal-pitch members");
}
void mpeUpperBend()
{
    // MIDI channel 16 must not write past the final inclusive index (15)
    // into the member bend range next to the zone array.
    static_assert (vital::kNumMidiChannels - 1 == 15);
    Run r; r.load();
    r.set ("mpe_enabled", 1); r.set ("mpe_bend_range", 12); r.set ("pitch_bend_range", 2);
    r.add (M::controllerEvent (16, 101, 0));
    r.add (M::controllerEvent (16, 100, 6));
    r.add (M::controllerEvent (16, 6, 3));
    r.block();
    auto check = [&] (int channel, int bend, double hz) {
        r.add (M::pitchWheel (channel, bend));
        r.many (50);
        int first = -1, last = 0, count = 0;
        float previous = 0;
        for (int b = 0; b < 140; ++b)
        {
            r.block();
            for (int i = 0; i < r.n; ++i)
            {
                const auto x = r.audio.getSample (0, i);
                if (previous < 0 && x >= 0)
                {
                    last = b * r.n + i;
                    if (count++ == 0) first = last;
                }
                previous = x;
            }
        }
        REQUIRE (count > 1 && std::abs ((count - 1) * 48000. / (last - first) - hz) < .15);
    };
    r.add (M::noteOn (15, 69, .8f));
    check (15, 16383, 880.);
    check (16, 16383, 987.767);
    check (16, 8192, 880.);
    check (15, 8192, 440.);
    std::puts ("PASS MPE upper master index 15 and independent member bend");
}
void rack (bool demo, bool noise)
{
    Run r;r.load();
   #if JUCE_LINUX
    // __FILE__ is remapped for release builds. Test the extracted factory assets.
    const auto modules = juce::SystemStats::getEnvironmentVariable ("ERRA_TEST_MODULES", {});
    REQUIRE (modules.startsWithChar ('/'));
    auto file = juce::File (modules).getChildFile ("lofi_tape/lofi_tape.wasm");
   #else
    auto file=juce::File (__FILE__).getParentDirectory().getParentDirectory()
        .getChildFile ("faust/out/lofi_tape/lofi_tape.wasm");
   #endif
    auto instance=std::make_unique<errasynth::UserModuleHost>();
    auto* host=instance.get();
    REQUIRE (host->loadFromFile (file.getFullPathName().toStdString(),
                                file.withFileExtension ("json").getFullPathName().toStdString()));
    auto* chain=r.p.getUserModuleChain();
    REQUIRE (chain && chain->addModule (std::move (instance))>=0);
    if (!noise)
        for (int i=0;i<host->numParameters();++i)
            if (host->parameterInfo(i).shortname=="noise") host->setParameter(i,0);
    if (demo) r.play();
    const auto out=r.many (50);
    REQUIRE (!demo || out>.001f);
    float scope[1024] {};
    int samples=host->readScope (scope,1024);
    float peak=0;
    for(int i=0;i<samples;++i) peak=std::max (peak,std::abs (scope[i]));
    std::printf ("rack blocks=%u scope peak=%.7f bpm=%.3f\n",host->scopeGeneration(),peak,chain->hostTempo());
    REQUIRE (host->scopeGeneration() && (!demo || peak>.001f) && chain->hostTempo()==147.f);
    r.p.setNonRealtime (true);
    const auto first=r.block(),tail=r.many (180);
    std::printf ("rack demo=%d noise=%d bounce first=%.9f tail=%.9f\n",demo,noise,first,tail);
    if (!noise) REQUIRE (first<1.e-6f && tail<1.e-6f);
    REQUIRE (!r.held() && !r.p.demoPreviewActive());
}
}
int main()
{
    std::setvbuf (stdout,nullptr,_IONBF,0);
    REQUIRE (juce::SystemStats::getEnvironmentVariable ("ERRA_LIVE_TEST","")=="private");
    juce::ScopedJuceInitialiser_GUI gui; juce::ScopedNoDenormals nd;
    midiKeyLabels();
    projectPitchView();
    factorySkin();
    {Run r;r.make();r.make(true);}
    presetFileActions();
    originalPerformanceCopy();
    liveRecordingOnly();
    aiSampleHistory();
    sampleSlotHistory();
    singleZoneNames();
    directSliceHistory();
    wavExportSafety();
    midiExportSafety();
    projectTempoLabels();
    oversamplingDisplay();
    projectExportEdges();
    projectWheelClock();
    projectPlayback();
    projectExpression();
    projectWheelRecall();
    projectSaveSessions();
    projectDemoCopy();
    bool revised=freshSound();
    for (int frame:{0,1,127,128,129,1000,1023}) revised &= takeOverAt(frame,false);
    revised &= takeOverAt(1000,true);
    revised &= vst2Restart();
    REQUIRE(revised);
    stoppedWithoutCallbacks();
    manualStop();
    competingStop();
    multi();hostTail("delay_on");hostTail("reverb_on");tempo();
    for(int wet=0;wet<4;++wet) edge(wet);
    bounceNote(false);bounceNote(true);chord();
    const auto clean=fx();modulation();
    bool ok=true;
    for(int wet=0;wet<4;++wet) ok &= bounce (wet,127);
    clockAndEdit();input(); REQUIRE (ok);
    rack(false,true);rack(true,true);rack(false,false);rack(true,false);
    project();mpe();mpeUpperBend();lifecycle();
    REQUIRE (clean);
    reclaimed(0);
    std::puts ("PASS live demo");
}
