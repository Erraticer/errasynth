#include "PluginProcessor.h"
#include <cstdio>
#include <thread>
#include "ControlServerInternal.h"
#include "BridgeWaveEdit.h"
#include "Audio/WaveFrameEdit.h"

#include "Audio/AudioAnalyzer.h"
#include "sample_source.h"

#define CHECK(x) do { if (!(x)) { std::fprintf (stderr, "FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

int main()
{
    juce::ScopedJuceInitialiser_GUI juceInit;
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
        auto* playback = offline.markUsed();
        const bool splitOk = playback->key_to_zone[63] == 0 && playback->key_to_zone[64] == 1;
        offline.markUnused();
        CHECK (splitOk);
        vital::Sample other;
        offline.applyForAnalysis (other.captureForAnalysis());
        CHECK (held.expired());
        std::puts ("PASS shared PCM lifetime, independent zone edits and release");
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
    p.releaseResources();
    std::puts ("PASS 100 alternating project restores");
}
