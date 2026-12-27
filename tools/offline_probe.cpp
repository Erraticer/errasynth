#include "PluginProcessor.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <numeric>
#include <string>

#include "Audio/AudioAnalyzer.h"
#if JUCE_MAC
 #include "erra_build_stamp.h"
 #include "ui/UpdateCheck.h"
#endif

#include "usermod/wasm_module_chain.h"
#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <psapi.h>
 #pragma comment(lib, "psapi.lib")
#endif

static long long privateKiB()
{
   #if JUCE_WINDOWS
    PROCESS_MEMORY_COUNTERS_EX c {};
    c.cb = sizeof c;
    if (GetProcessMemoryInfo (GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*) &c, sizeof c))
        return (long long) (c.PrivateUsage / 1024);
   #endif
    return -1;
}

using Clock = std::chrono::steady_clock;
static double micros (Clock::time_point start)
{
    return std::chrono::duration<double, std::micro> (Clock::now() - start).count();
}

#include "Audio/RenderNote.h"
#include "load_save.h"
#include <thread>

#include "Audio/AnalysisSnapshot.h"
#include "Audio/WaveFrameEdit.h"
using erra_analysis::OfflineEngine;

#define REQUIRE(x) do { if (!(x)) { std::fprintf (stderr, "FAIL %d: %s\n", __LINE__, #x); return 1; } } while (0)

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
   #if JUCE_MAC
    REQUIRE (osui::update::versionJsonUrl().isEmpty());
    REQUIRE (osui::update::releasesApiUrl().isEmpty());
    REQUIRE (osui::update::releasePageUrl().isEmpty());
    REQUIRE (osui::update::fetch (ERRA_VERSION).state == osui::update::Result::State::never);
    std::puts ("PASS Mac beta update isolation");
   #endif
    const int seconds = argc == 2 && juce::String (argv[1]) == "--long" ? 14 : 2;
    const int rate = 48000, block = 256;
    auto live = std::make_unique<ErraSynthAudioProcessor>();
    live->setRateAndBufferSizeDetails (rate, block);
    live->prepareToPlay (rate, block);
    juce::AudioBuffer<float> audio (2, block), reference, rendered;
    juce::MidiBuffer midi;
    auto tick = [&] {
        const juce::ScopedLock lock (live->getCallbackLock());
        audio.clear();
        if (! live->isSuspended()) live->processBlock (audio, midi);
        midi.clear();
    };
    tick();
    for (int i = 1; i <= 3; ++i)
        live->setControlValue ("osc_" + std::to_string (i) + "_random_phase", 0);
    tick();
    if (argc == 2 && juce::String (argv[1]) == "--candidate")
    {
        // A/B/A on one cached renderer. Only the disposable instrument is
        // read here. No live edit, undo or renderLoadedNote fallback.
        const auto before = live->engine().stateToString();
        erra_analysis::AnalysisSnapshot::Tables tables;
        erra_analysis::AnalysisSnapshot state (tables);
        state.capture (live->engine(), -1);
        REQUIRE (state.ready);
        auto synth = std::make_unique<OfflineEngine>();
        synth->getEngine()->setSampleRate (rate);
        synth->initEngine();
        json candidate;
        REQUIRE (wave_design::generate (json {{"harmonics", {1.0}}}, candidate));
        double rms[3] {}, hz[3] {};
        for (int pass = 0; pass < 3; ++pass)
        {
            // apply moves the sample bank once, then reuses that same bank.
            state.apply (*synth);
            synth->getEngine()->setBpm (120.0f);
            if (pass == 1)
            {
                auto* creator = synth->getWavetableCreator (0);
                REQUIRE (creator);
                creator->jsonToState (candidate);
            }
            for (int slot = 0; slot < 3; ++slot)
            {
                erra_analysis::RenderedTable actual;
                actual.capture (*synth->getWavetable (slot));
                REQUIRE ((actual.bytes != tables[slot].bytes) == (pass == 1 && slot == 0));
            }
            double clock = 0;
            REQUIRE (erra_analysis::renderNote (synth.get(), rate, rate * seconds, 2,
                                                60, 0.8f, clock, rendered));
            auto stats = juce::JSON::parse (erra_analysis::analysisToJson (rendered, rate, seconds, 60, 0.8f));
            rms[pass] = (double) stats["fullRms"];
            hz[pass] = (double) stats["centroidHz"];
            REQUIRE (rms[pass] > 0 && hz[pass] > 0);
            std::printf ("pass %d rms %.6f centroid %.2f\n", pass, rms[pass], hz[pass]);
            REQUIRE (before == live->engine().stateToString());
        }
        REQUIRE (std::abs (hz[1] / hz[0] - 1) > 0.1);
        REQUIRE (std::abs (hz[2] / hz[0] - 1) < 0.01);
        REQUIRE (std::abs (20 * std::log10 (rms[2] / rms[0])) < 0.1);
        live->releaseResources();
        std::puts ("PASS offline OSC1 candidate, restored tables and unchanged live state");
        return 0;
    }
    auto start = Clock::now();
    auto snapshot = live->engine().stateToString();
    const double capture = micros (start);
    REQUIRE (live->renderLoadedNote (seconds, 60, 0.8f, {}, reference));
    auto describe = [&] (auto& buffer) {
        return juce::JSON::parse (erra_analysis::analysisToJson (buffer, rate, seconds, 60, 0.8f));
    };
    const auto expected = describe (reference);
    REQUIRE (! (bool) expected["silent"]);
    std::printf ("snapshot_us %.0f bytes %d reference rms %.6f centroid %.1f\n", capture,
                 (int) snapshot.getNumBytesAsUTF8(), (double) expected["fullRms"], (double) expected["centroidHz"]);
    REQUIRE (live->setControlValue ("osc_1_transpose", 12));
    REQUIRE (live->setControlValue ("osc_1_unison_voices", 5));
    tick();
    const auto second = live->engine().stateToString();
    REQUIRE (second != snapshot);
    REQUIRE (live->renderLoadedNote (seconds, 60, 0.8f, {}, reference));
    const auto alternate = describe (reference);
    REQUIRE (! (bool) alternate["silent"]);
    std::printf ("alternate rms %.6f centroid %.1f\n",
                 (double) alternate["fullRms"], (double) alternate["centroidHz"]);
    midi.addEvent (juce::MidiMessage::noteOn (1, 45, 0.8f), 0);
    for (int i = 0; i < 24; ++i) tick();
    std::atomic<bool> done { false }, ok { false };
    const auto baseline = privateKiB();
    std::thread worker ([&] {
        auto began = Clock::now();
        auto synth = std::make_unique<OfflineEngine>();
        synth->getEngine()->setSampleRate (rate);
        synth->initEngine();
        synth->getEngine()->setBpm (120.0f);
        std::printf ("init_ms %.2f private_delta_KiB %lld\n", micros (began)/1000, privateKiB()-baseline);
        bool valid = true;
        double time = 0;
        for (int trial = 0; trial < 8; ++trial)
        {
            began = Clock::now();
            const bool other = trial % 4 >= 2;
            const auto& target = other ? alternate : expected;
            if (trial % 2 == 0 && ! synth->restore (other ? second : snapshot)) { valid = false; break; }
            double restore = micros (began);
            began = Clock::now();
            if (! erra_analysis::renderNote (synth.get(), rate, rate*seconds, 2, 60, 0.8f, time, rendered))
            { valid = false; break; }
            double cost = micros (began);
            const auto stats = describe (rendered);
            const double rms = (double) stats["fullRms"], centroid = (double) stats["centroidHz"];
            const double db = 20 * std::log10 (rms / (double) target["fullRms"]);
            const double drift = centroid / (double) target["centroidHz"] - 1;
            std::printf ("trial %d restore_ms %.2f render_ms %.2f delta_db %.3f centroid_pct %.2f private_delta_KiB %lld\n",
                         trial, restore/1000, cost/1000, db, drift*100, privateKiB()-baseline);
            valid &= std::abs (db) < 1 && std::abs (drift) < 0.10;
        }
        began = Clock::now();
        synth.reset();
        std::printf ("destroy_ms %.2f remaining_delta_KiB %lld\n", micros (began)/1000, privateKiB()-baseline);
        ok = valid;
        done = true;
    });
    int callbacks = 0, silent = 0;
    auto next = Clock::now();
    double worst = 0;
    while (! done)
    {
        auto began = Clock::now();
        tick();
        worst = juce::jmax (worst, micros (began));
        ++callbacks;
        if (live->isSuspended() || audio.getMagnitude (0, block) < 1e-6f) ++silent;
        next += std::chrono::microseconds (5333);
        std::this_thread::sleep_until (next);
    }
    worker.join();
    std::printf ("live blocks %d silent %d worst_us %.0f\n", callbacks, silent, worst);
    REQUIRE (callbacks > 0 && silent == 0);
    REQUIRE (ok.load());
    live->releaseResources();
}
