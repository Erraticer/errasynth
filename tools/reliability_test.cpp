#include "PluginProcessor.h"
#include <cstdio>
#include <thread>
#include "ControlServerInternal.h"
#include "BridgeWaveEdit.h"
#include "BridgeLfoEdit.h"
#include "BridgeParameterEdit.h"
#include "line_generator.h"
#include "FxpVitalConverter.h"
#include "Audio/WaveFrameEdit.h"

#include "Audio/AudioAnalyzer.h"
#include "sample_source.h"
#include "synth_oscillator.h"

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
    p.releaseResources();
    std::puts ("PASS 100 alternating project restores");
}
