#include "PluginProcessor.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <numeric>
#include <string>

#include "Audio/AudioAnalyzer.h"

#include "usermod/wasm_module_chain.h"
#if JUCE_WINDOWS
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

static const char* names[] = { "lofi_tape", "color_machine", "duck_shape", "glitch_crush" };

static bool run (int rate, int block, int notes, int instances, int blocks, int modules = 0, int firstModule = 0)
{
    juce::AudioBuffer<float> output (2, block);
    juce::MidiBuffer midi;
    midi.ensureSize (2048);
    std::vector<std::unique_ptr<ErraSynthAudioProcessor>> processors;
    for (int i = 0; i < instances; ++i)
    {
        auto p = std::make_unique<ErraSynthAudioProcessor>();
        p->setRateAndBufferSizeDetails (rate, block);
        p->prepareToPlay (rate, block);
        for (int m = 0; m < modules; ++m)
        {
            const auto root = juce::File (__FILE__).getParentDirectory().getParentDirectory();
            const auto wasm = root.getChildFile ("faust/out").getChildFile (names[firstModule + m])
                                  .getChildFile (juce::String (names[firstModule + m]) + ".wasm");
            auto host = std::make_unique<errasynth::UserModuleHost>();
            if (! host->loadFromFile (wasm.getFullPathName().toStdString(),
                                      wasm.withFileExtension ("json").getFullPathName().toStdString())
                || ! p->getUserModuleChain()
                || p->getUserModuleChain()->addModule (std::move (host)) < 0)
                return false;
        }
        midi.clear();
        for (int n = 0; n < notes; ++n)
            midi.addEvent (juce::MidiMessage::noteOn (1, 40 + n, 0.6f), 0);
        output.clear();
        p->processBlock (output, midi);
        processors.push_back (std::move (p));
    }
    const double budget = 1e6 * block / rate;
    std::vector<double> elapsed;
    elapsed.reserve ((size_t) blocks);
    double energy = 0;
    int late = 0;
    for (int i = -64; i < blocks; ++i)
    {
        const auto start = Clock::now();
        for (auto& p : processors)
        {
            midi.clear();
            output.clear();
            p->processBlock (output, midi);
        }
        const double us = micros (start);
        if (i < 0) continue;
        elapsed.push_back (us);
        if (us > budget) ++late;
        energy += output.getRMSLevel (0, 0, block);
    }
    const auto memory = privateKiB();
    for (auto& p : processors)
    {
        if (modules && p->getUserModuleChain()->activeModuleCount() != modules)
        {
            std::fprintf (stderr, "Module count mismatch\n");
            return false;
        }
        p->releaseResources();
    }
    std::sort (elapsed.begin(), elapsed.end());
    const double avg = std::accumulate (elapsed.begin(), elapsed.end(), 0.0) / blocks;
    std::printf ("%d,%d,%d,%d,%d,%.3f,%.3f,%.3f,%.3f,%d,%.7f,%d,%lld,%s\n",
                 rate, block, notes, instances, blocks, avg, elapsed[(size_t) std::ceil (0.99 * blocks) - 1],
                 elapsed.back(), avg * 100 / budget, late, energy / blocks, modules, memory,
                 modules == 0 ? "none" : modules == 1 ? names[firstModule] : "chain");
    return std::isfinite (energy) && energy > 0;
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    const bool full = argc == 2 && std::string (argv[1]) == "--full";
    std::puts ("rate,block,notes,instances,blocks,mean_us,p99_us,max_us,budget_pct,late,last_instance_mean_rms,modules,process_private_kib,module_name");
    if (argc == 2 && std::string (argv[1]) == "--modules")
    {
        for (int pass = 0; pass < 3; ++pass)
        {
            if (! run (48000, 128, 8, 1, 1024)) return 1;
            for (int i = 0; i < 4; ++i)
                if (! run (48000, 128, 8, 1, 1024, 1, (i + pass) % 4)) return 1;
            if (! run (48000, 128, 8, 1, 1024, 4)) return 1;
        }
        return 0;
    }
    for (int rate : { 44100, 48000, 96000 })
        for (int block : { 32, 64, 128, 256, 512, 1024 })
            for (int notes : { 1, 8, 16, 32 })
            {
                if (! full && (rate != 48000 || (notes != 1 && notes != 8))) continue;
                if (! run (rate, block, notes, 1, 512)) return 1;
            }
    for (int instances : { 4, 8, 16 })
        if (! run (48000, 128, 8, instances, 512)) return 1;

    for (int modules : { 1, 4 })
        if (! run (48000, 128, 8, 1, 512, modules)) return 1;

    juce::AudioBuffer<float> audio (2, 96000);
    for (int i = 0; i < audio.getNumSamples(); ++i)
    {
        audio.setSample (0, i, 0.5f * std::sin (0.05f * i));
        audio.setSample (1, i, 0.3f * std::cos (0.04f * i));
    }
    auto analyse = [&] { return erra_analysis::analysisToJson (audio, 48000, 2, 60, 1); };
    const auto expected = analyse();
    std::vector<double> times;
    for (int i = 0; i < 101; ++i)
    {
        const auto start = Clock::now();
        const auto result = analyse();
        times.push_back (micros (start));
        if (result != expected) return 2;
    }
    std::sort (times.begin(), times.end());
    std::fprintf (stderr, "analysis median_us=%.3f hash=%lld\n", times[50], (long long) expected.hashCode64());
}
