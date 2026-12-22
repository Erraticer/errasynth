#pragma once
#include "AuditionWav.h"
#include "usermod/user_module_host.h"
#include <juce_dsp/juce_dsp.h>
#include <json/json.h>
#include <array>
#include <cmath>

// Runs only on an offline worker. The live module, audio tap, MIDI and undo
// history are never accessed here. One dry buffer is the input to both paths.
namespace erra_analysis::module
{
using Json = nlohmann::json;
using Buffer = juce::AudioBuffer<float>;
using Host = errasynth::UserModuleHost;

struct Snapshot
{
    std::shared_ptr<const Host::Program> program;
    std::vector<float> values;
    int rate = 0;
    float bpm = 0;
};

inline Buffer stimulus (const std::string& input, int rate, const Buffer* clip, int clipRate)
{
    Buffer dry (2, 2 * rate);
    if (clip != nullptr)
    {
        for (int c = 0; c < 2; ++c)
        {
            const auto* src = clip->getReadPointer (std::min (c, clip->getNumChannels() - 1));
            if (rate == clipRate)
                dry.copyFrom (c, 0, src, dry.getNumSamples());
            else
            {
                // The instrument returns host-rate PCM. Retain the rack's
                // internal sample rate and trim the sinc converter's latency.
                juce::WindowedSincInterpolator converter;
                const double step = double (clipRate) / rate;
                const int delay = juce::roundToInt (converter.getBaseLatency() / step);
                std::vector<float> samples (size_t (dry.getNumSamples() + delay));
                converter.process (step, src, samples.data(), int (samples.size()), clip->getNumSamples(), 0);
                dry.copyFrom (c, 0, samples.data() + delay, dry.getNumSamples());
            }
        }
        return dry;
    }
    uint32_t seed = 1451;
    for (int i = 0; i < dry.getNumSamples(); ++i)
    {
        seed = 1664525u * seed + 1013904223u;
        const double x = input == "tone"
            ? (i < rate ? 0.08 : 0.5) * std::sin (juce::MathConstants<double>::twoPi * 250 * i / rate)
            : 0.25 * (double (seed >> 8) / 8388608.0 - 1.0);
        for (int c = 0; c < 2; ++c) dry.setSample (c, i, (float) x);
    }
    return dry;
}

inline double rms (const Buffer& x, int start, int count)
{
    double energy = 0;
    for (int c = 0; c < 2; ++c)
        for (int i = start; i < start + count; ++i)
        {
            const double sample = x.getSample (c, i);
            energy += sample * sample;
        }
    return std::sqrt (energy / (2.0 * count));
}

inline Json ratioDb (double num, double den)
{
    if (num < 1.e-9 || den < 1.e-9) return nullptr;
    return 20.0 * std::log10 (num / den);
}

struct Levels
{
    double peak = 0, level = 0, centroid = 0;
    std::array<double, 8> power {};
    Json metrics = Json::object();
};

inline Levels analyse (const Buffer& x, int rate, const std::array<double, 9>& edges)
{
    Levels result;
    result.level = rms (x, 0, x.getNumSamples());
    result.peak = x.getMagnitude (0, x.getNumSamples());
    // Equal time windows on both sides. Sum channel powers to retain side-only
    // content. Relative power, never a calibrated transfer function.
    constexpr int order = 12, size = 1 << order;
    juce::dsp::FFT fft (order);
    juce::dsp::WindowingFunction<float> window (size, juce::dsp::WindowingFunction<float>::hann);
    std::vector<float> work (2 * size);
    double total = 0;
    Json channels = Json::array();
    for (int c = 0; c < 2; ++c)
    {
        double dc = 0;
        int over = 0;
        for (int i = 0; i < x.getNumSamples(); ++i)
        {
            const double v = x.getSample (c, i);
            dc += v;
            if (std::abs (v) > 1.0) ++over;
        }
        channels.push_back (Json {{"peak", x.getMagnitude (c, 0, x.getNumSamples())},
                                  {"dc", dc / x.getNumSamples()}, {"overFullScaleSamples", over}});
        for (int start = 0; start + size <= x.getNumSamples(); start += size / 2)
        {
            std::copy_n (x.getReadPointer (c, start), size, work.data());
            window.multiplyWithWindowingTable (work.data(), size);
            fft.performFrequencyOnlyForwardTransform (work.data(), true);
            size_t band = 0;
            for (int i = 1; i <= size / 2; ++i)
            {
                const double hz = double (i) * rate / size;
                const double power = double (work[i]) * work[i];
                result.centroid += hz * power;
                total += power;
                if (hz < edges.front()) continue;
                while (band < 7 && hz >= edges[band + 1]) ++band;
                result.power[band] += power;
            }
        }
    }
    result.centroid = total > 1.e-12 ? result.centroid / total : 0;
    result.metrics = Json {{"peak", result.peak}, {"rms", result.level}, {"rmsDbFS", ratioDb (result.level, 1)},
                           {"crestDb", ratioDb (result.peak, result.level)}, {"channels", channels},
                           {"centroidHz", total > 1.e-12 ? Json (result.centroid) : Json (nullptr)}};
    return result;
}

// Exact-frequency projections over the settled high step, summed in power.
// These include any coincident noise/modulation. Do not label them as THD.
inline Json harmonics (const Buffer& x, int rate)
{
    Json bins = Json::array();
    double fundamental = 0;
    const int count = juce::roundToInt (0.4 * rate);
    for (int h = 1; h <= 8; ++h)
    {
        double power = 0;
        const double omega = juce::MathConstants<double>::twoPi * h * 250 / rate;
        for (int c = 0; c < 2; ++c)
        {
            double real = 0, imag = 0;
            for (int i = 0; i < count; ++i)
            {
                const double v = x.getSample (c, x.getNumSamples() - count + i);
                real += v * std::cos (omega * i);
                imag += v * std::sin (omega * i);
            }
            power += real * real + imag * imag;
        }
        const double amplitude = std::sqrt (2 * power) / count;
        if (h == 1) fundamental = amplitude;
        else bins.push_back (ratioDb (amplitude, fundamental));
    }
    return Json {{"fundamentalPeak", fundamental}, {"h2ToH8Dbc", bins}};
}

inline bool valid (const Buffer& buffer)
{
    for (int c = 0; c < buffer.getNumChannels(); ++c)
        for (int i = 0; i < buffer.getNumSamples(); ++i)
        {
            const auto v = buffer.getSample (c, i);
            if (! std::isfinite (v) || std::abs (v) > 1.e6f) return false;
        }
    return true;
}

inline juce::String evaluate (const Snapshot& s, const std::string& input, const Buffer* clip,
                              int clipRate, const juce::File& dir, Json& report)
{
    Host host;
    if (! s.program || ! host.loadFromBytes (s.program->wasm.data(), s.program->wasm.size(), s.program->metadata)
        || host.numParameters() != (int) s.values.size())
        return "Cannot instantiate the captured module";
    for (int i = 0; i < host.numParameters(); ++i) host.setParameter (i, s.values[size_t (i)]);
    if (s.bpm > 0) host.setHostTempo (s.bpm);
    constexpr int block = 128;
    if (! host.prepare (s.rate, block, 2) || host.processingFailed()) return "Offline module initialization failed";
    if (clip && (clipRate <= 0 || clip->getNumSamples() != 2 * clipRate
                 || clip->getNumChannels() < 1 || ! valid (*clip)))
        return "Invalid isolated note";
    auto dry = stimulus (input, s.rate, clip, clipRate);
    const int n = dry.getNumSamples();
    Buffer wet (2, n);
    wet.clear();
    double diffPower = 0, diffPeak = 0;
    for (int i = 0; i < n; i += block)
    {
        if (juce::Thread::currentThreadShouldExit()) return "Measurement cancelled";
        const float* in[] = { dry.getReadPointer (0, i), dry.getReadPointer (1, i) };
        float* out[] = { wet.getWritePointer (0, i), wet.getWritePointer (1, i) };
        const int count = std::min (block, n - i);
        host.process (in, out, count);
        if (host.processingFailed()) return "WASM failed to process the input";
        for (int c = 0; c < 2; ++c)
            for (int j = 0; j < count; ++j)
            {
                const double delta = double (out[c][j]) - in[c][j];
                diffPower += delta * delta;
                diffPeak = std::max (diffPeak, std::abs (delta));
            }
    }
    if (! valid (dry) || ! valid (wet)) return "Non-finite or extreme audio. No files written";
    std::array<double, 9> edges {};
    for (int i = 0; i <= 8; ++i) edges[size_t (i)] = 40 * std::pow (s.rate / 80.0, i / 8.0);
    const auto a = analyse (dry, s.rate, edges), b = analyse (wet, s.rate, edges);
    report["sampleRate"] = s.rate;
    report["frames"] = n;
    report["blockSize"] = block;
    report["bpm"] = s.bpm;
    report["input"] = input;
    report["dry"] = a.metrics;
    report["wet"] = b.metrics;
    report["delta"] = Json {{"rms", std::sqrt (diffPower / (2 * n))}, {"peak", diffPeak},
                            {"levelDb", ratioDb (b.level, a.level)}, {"sampleIdentical", diffPeak == 0}};
    report["inputSilent"] = a.peak < 1.e-6;
    report["outputSilent"] = b.peak < 1.e-6;
    report["scope"] = "Offline single module at captured base values. No rack neighbours, external modulation, automation or live history. Differences include level and delay, not a quality score.";
    if (input == "noise" || input == "note")
    {
        Json gain = Json::array();
        for (size_t i = 0; i < 8; ++i)
            gain.push_back (a.power[i] <= 1.e-12 ? Json (nullptr)
                : ratioDb (std::sqrt (b.power[i]), std::sqrt (a.power[i])));
        report["bandEdgesHz"] = edges;
        report["bandLevelChangeDb"] = gain;
    }
    if (input == "tone")
    {
        report["toneHz"] = 250;
        report["dry"]["harmonics"] = harmonics (dry, s.rate);
        report["wet"]["harmonics"] = harmonics (wet, s.rate);
        // The step occurs at 1s. Compare two equally long settled windows.
        const int len = juce::roundToInt (s.rate * 0.4);
        const auto soft = ratioDb (rms (wet, s.rate - len, len), rms (dry, s.rate - len, len));
        const auto loud = ratioDb (rms (wet, n - len, len), rms (dry, n - len, len));
        report["step"] = Json {{"inputPeaks", {0.08, 0.5}}, {"softGainDb", soft}, {"loudGainDb", loud}};
    }
    if (dir == juce::File()) return {};
    const auto prefix = "ErraSynth-AB-" + juce::Uuid().toString() + "-";
    Json wav = Json::object();
    std::vector<juce::File> created;
    auto save = [&] (const char* key, const Buffer& data)
    {
        const auto path = dir.getChildFile (prefix + key + ".wav");
        if (! writeAudition (path, data, s.rate)) return false;
        created.push_back (path);
        wav[key] = path.getFullPathName().toStdString();
        return true;
    };
    bool saved = save ("dry", dry) && save ("wet", wet);
    // Match full-clip RMS with attenuation only. Never normalize silence.
    if (saved && a.level > 1.e-6 && b.level > 1.e-6)
    {
        const auto target = std::min ({ a.level, b.level, 0.5 * a.level / a.peak, 0.5 * b.level / b.peak });
        dry.applyGain ((float) (target / a.level));
        wet.applyGain ((float) (target / b.level));
        saved = save ("matchedDry", dry) && save ("matchedWet", wet);
        wav["matchedRms"] = target;
    }
    if (! saved)
    {
        for (const auto& f : created) f.deleteFile();
        return "Unable to write comparison WAVs";
    }
    report["wav"] = wav;
    return {};
}
}
