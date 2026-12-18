#pragma once
#include "PluginProcessor.h"
#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

namespace erra_probe
{
#if JUCE_WINDOWS
// Probe only. Cycle counts are relative work indicators, never converted to time.
inline int tracePeaks (ErraSynthAudioProcessor& processor)
{
    struct Reading { double us; ULONG64 cycles; };
    constexpr int count = 4096;
    std::vector<Reading> rows (count);
    juce::AudioBuffer<float> audio (2, 256);
    juce::MidiBuffer midi;
    const auto thread = GetCurrentThread();
    for (int keys : { 0, 1, 8 })
    {
        for (int k = 0; k < keys; ++k)
            midi.addEvent (juce::MidiMessage::noteOn (1, 48 + k, 0.8f), 0);
        auto process = [&] {
            audio.clear();
            processor.processBlock (audio, midi);
            midi.clear();
        };
        for (int i = 0; i < 128; ++i) process();
        for (int pass = 0; pass < 4; ++pass)
        {
            const bool enabled = pass == 1 || pass == 2;
            if (enabled) processor.callbackMeter().start(); else processor.callbackMeter().stop();
            for (auto& row : rows)
            {
                ULONG64 a = 0, b = 0;
                if (! QueryThreadCycleTime (thread, &a)) return 8;
                const auto t = juce::Time::getMillisecondCounterHiRes();
                process();
                row.us = (juce::Time::getMillisecondCounterHiRes() - t) * 1000;
                if (! QueryThreadCycleTime (thread, &b) || b < a) return 8;
                row.cycles = b - a;
            }
            // No formatting, file access or heap allocation in the timed loop.
            for (const auto& row : rows)
                std::printf ("TRACE,%d,%d,%d,%.3f,%llu\n", keys, pass, (int) enabled, row.us, row.cycles);
        }
        midi.addEvent (juce::MidiMessage::allSoundOff (1), 0);
        process();
    }
    return 0;
}
#endif

inline int benchmark (ErraSynthAudioProcessor& processor)
{
    // Synchronous throughput test. No host clock, device, sleeps or GUI work.
    juce::AudioBuffer<float> audio (2, 256);
    juce::MidiBuffer midi;
    auto& meter = processor.callbackMeter();
    // A/B the traversal alone, with identical work for every delivered event.
    for (int size : { 128, 256, 1024, 4096 })
    {
        juce::MidiBuffer burst;
        for (int i = 0; i < 2048; ++i)
            burst.addEvent (juce::MidiMessage::controllerEvent (1, 7, i % 128), i * size / 2048);
        for (int pass = 0; pass < 10; ++pass)
        {
            const bool single = pass % 4 == 1 || pass % 4 == 2;
            unsigned sum = 0;
            const auto t = juce::Time::getMillisecondCounterHiRes();
            for (int run = 0; run < 128; ++run)
            {
                errasynth::MidiChunkCursor cursor (burst);
                auto consume = [&] (auto e, int pos) { sum += e.data[2] + pos; };
                for (int start = 0; start < size; start += 128)
                {
                    if (single) cursor.dispatch (start, 128, consume);
                    else for (auto e : burst)
                        if (e.samplePosition >= start && e.samplePosition < start + 128)
                            consume (e, e.samplePosition - start);
                }
            }
            std::printf ("SCAN %d %d %.4f %u\n", size, (int) single,
                         (juce::Time::getMillisecondCounterHiRes() - t) * 1000 / 128, sum);
        }
    }
    for (int keys : { 0, 1, 8 })
    {
        if (keys) midi.addEvent (juce::MidiMessage::noteOn (1, 48, 0.8f), 0);
        for (int k = 1; k < keys; ++k)
            midi.addEvent (juce::MidiMessage::noteOn (1, 48 + k, 0.8f), 0);
        auto process = [&] {
            audio.clear();
            processor.processBlock (audio, midi);
            midi.clear();
        };
        for (int i = 0; i < 128; ++i) process();
        for (int pass = 0; pass < 12; ++pass)
        {
            const bool enabled = pass % 4 == 1 || pass % 4 == 2;
            if (enabled) meter.start(); else meter.stop();
            const auto t = juce::Time::getMillisecondCounterHiRes();
            // Independent timing includes the meter itself, even when it is off.
            double worst = 0;
            int externalOver = 0;
            for (int i = 0; i < 512; ++i)
            {
                const auto begin = juce::Time::getMillisecondCounterHiRes();
                process();
                const auto elapsed = juce::Time::getMillisecondCounterHiRes() - begin;
                worst = std::max (worst, elapsed);
                externalOver += elapsed > 256000.0 / 48000;
            }
            const double us = (juce::Time::getMillisecondCounterHiRes() - t) * 1000 / 512;
            auto r = meter.read();
            if (enabled && (r.count != 512 || r.window != 512 || r.peakVoices != keys)) return 7;
            std::printf ("BENCH %d %d %.4f %.2f %d %d %d %d %.4f\n", keys, (int) enabled, us,
                         enabled ? r.p99 : 0, enabled ? (int) r.peakVoices : 0,
                         enabled ? (int) r.over : 0, enabled ? (int) r.growths : 0, externalOver, worst);
        }
        midi.addEvent (juce::MidiMessage::allSoundOff (1), 0);
        process();
    }
    return 0;
}
}
