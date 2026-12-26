#pragma once
#include "TideVisualData.h"
#include "../usermod/user_module_host.h"
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <cmath>
#include <memory>

namespace errasynth::moduleviz
{
// One per visible component. All transforms and smoothing are UI-only.
// No host reference survives update(). Channel magnitudes are combined
// after analysis so hard-panned and opposite-polarity audio remain visible.
class TideTelemetry
{
    static constexpr int size = 8192;
    static constexpr float floorDb = -96.f;
    struct Work
    {
        float samples[4][size], window[size], scratch[2 * size];
        juce::dsp::FFT fft { 13 };
        int windowSize = 0;
        float gain = 0;
    };
    using Curve = std::array<float, CombFrame::count>;
    std::unique_ptr<Work> work = std::make_unique<Work>();
    uint64_t cursor = 0;
    double rate = 0, last = 0;
    Curve input {}, output {};
    std::array<float, 3> bands {};
    float fall = 0;

    int read(UserModuleHost& host)
    {
        const auto now = juce::Time::getMillisecondCounterHiRes();
        const auto oldRate = rate;
        float* planes[] { work->samples[0], work->samples[1], work->samples[2], work->samples[3] };
        const auto previous = cursor;
        const auto n = host.readModuleAudio(planes, size, cursor, rate);
        const auto dt = now - last;
        const bool idle = last == 0 || dt > 250;
        if (idle || rate != oldRate)
        {
            input.fill(floorDb);
            output.fill(floorDb);
            bands.fill(floorDb);
        }
        const double played = n > 0 && cursor >= previous ? 1000.0 * (cursor - previous) / rate : 0.0;
        fall = (float) juce::jlimit(1.0, 250.0, std::max(dt, played)) * 0.42f;
        last = now;
        // After a hidden interval consume the old cursor, never replay a
        // frozen last note. The next new block will start the live display.
        return idle ? 0 : n;
    }

    static float db(float peak)
    {
        return peak > 0.f && std::isfinite(peak)
                 ? std::max(floorDb, 20.f * std::log10(peak)) : floorDb;
    }

    void spectrum(int plane, int count, Curve& result)
    {
        Curve peaks {};
        const int n = std::min(count, rate > 64000.0 ? size : size / 2);
        auto& w = *work;
        if (n >= 128)
        {
            if (w.windowSize != n)
            {
                double sum = 0;
                for (int i = 0; i < n; ++i)
                {
                    w.window[i] = (float) (0.5 - 0.5 * std::cos(juce::MathConstants<double>::twoPi * i / n));
                    sum += w.window[i];
                }
                w.windowSize = n;
                w.gain = (float) (2.0 / sum); // peak dBFS for a full-scale sine
            }
            for (int ch = plane; ch < plane + 2; ++ch)
            {
                const auto* data = w.samples[ch] + count - n;
                for (int i = 0; i < n; ++i)
                    w.scratch[i] = data[i] * w.window[i];
                std::fill(w.scratch + n, w.scratch + 2 * size, 0.f);
                w.fft.performFrequencyOnlyForwardTransform(w.scratch, true);
                // Logarithmic centres include both endpoints. Interpolate
                // at low frequencies and keep maxima between adjacent pixels.
                const auto ratio = std::pow(18000.0 / 35.0, 1.0 / (CombFrame::count - 1));
                const auto half = std::sqrt(ratio);
                // Keep multi-tone and broadband spectra on the normal path.
                // Require one three-bin lobe to hold >96% of low-band energy.
                int isolated = -1;
                if (rate > 128000 && n == size)
                {
                    const auto* a = w.scratch;
                    const int m = (int) (std::max_element(a + 1, a + 21) - a);
                    if (m >= 2 && m <= 16)
                    {
                        float total = 0.f;
                        for (int j = 0; j <= 20; ++j) total += a[j] * a[j];
                        const float main = a[m-1]*a[m-1] + a[m]*a[m] + a[m+1]*a[m+1];
                        if (main > 0.96f * total) isolated = m;
                    }
                }
                double bin = 35.0 * size / rate;
                for (int i = 0; i < CombFrame::count && bin < size / 2; ++i, bin *= ratio)
                {
                    // Do not display a low-frequency peak before the first
                    // window contains enough cycles to distinguish it from DC.
                    if (bin * n < 1.25 * size) continue;
                    const int k = (int) bin;
                    const float f = (float) (bin - k);
                    float value = w.scratch[k] + f * (w.scratch[k + 1] - w.scratch[k]);
                    if (k > 0 && k + 2 <= size / 2)
                    {
                        // Interpolate the Hann main lobe on the fine log grid.
                        const float a = w.scratch[k - 1], b = w.scratch[k];
                        const float c = w.scratch[k + 1], d = w.scratch[k + 2];
                        value += 0.5f * f * (1.f - f) * ((2*b-a-c) * (1.f-f) + (2*c-b-d) * f);
                    }
                    // Only refine a resolved, isolated Hann peak on a full
                    // high-rate window. Keep the original multi-tone trace
                    // wherever the two flanks disagree with a single lobe.
                    if (isolated >= 2 && (k == isolated || k + 1 == isolated))
                    {
                        const int m = isolated;
                        const float l = w.scratch[m-1], p = w.scratch[m], r = w.scratch[m+1];
                        if (p > 1.e-6f && p >= l && p >= r)
                        {
                            const double shift = 2.0 * (r - l) / (l + 2.0 * p + r);
                            if (std::abs(shift) <= 0.5 && std::abs(l*(2+shift) - p*(1-shift)) < 0.05*p)
                            {
                                auto hann = [](double x)
                                {
                                    x = std::abs(x);
                                    if (x < 1.e-5) return 1.0;
                                    if (std::abs(x - 1.0) < 1.e-5) return 0.5;
                                    const double t = juce::MathConstants<double>::pi * x;
                                    return std::sin(t) / (t * (1.0 - x*x));
                                };
                                value = (float) (p * hann(bin - m - shift) / hann(shift));
                            }
                        }
                    }
                    const int hi = std::min(size / 2 - 1, (int) (bin * half));
                    for (int j = (int) std::ceil(bin / half); j <= hi; ++j)
                        value = std::max(value, w.scratch[j]);
                    peaks[(size_t) i] = std::max(peaks[(size_t) i], value * w.gain);
                }
            }
        }
        for (size_t i = 0; i < peaks.size(); ++i)
            result[i] = std::max(db(peaks[i]), result[i] - fall);
    }

public:
    void update(UserModuleHost& host, CombFrame& frame)
    {
        const auto count = read(host);
        spectrum(0, count, input);
        spectrum(2, count, output);
        frame.inputDb = input;
        frame.outputDb = output;
        frame.hasSignal = *std::max_element(input.begin(), input.end()) > floorDb
                       || *std::max_element(output.begin(), output.end()) > floorDb;
        frame.sampleRateHz = rate > 0 ? rate : 48000.0;
    }

    void update(UserModuleHost& host, DynamicsFrame& frame)
    {
        const int count = read(host);
        std::array<float, 3> peaks {};
        if (count)
        {
            // Tidefold uses first-order low-pass splits at 180 and 3200 Hz.
            // These are input peak markers before the module's Input control.
            const auto coefficient = [&](double hz) {
                const double k = std::tan(juce::MathConstants<double>::pi * std::min(0.45, hz / rate));
                return (float) (k / (1.0 + k));
            };
            const float a = coefficient(180), b = coefficient(3200);
            const int begin = std::max(0, count - (int) (rate * 0.04));
            for (int ch = 0; ch < 2; ++ch)
            {
                float prev = 0, lo = 0, top = 0;
                for (int i = 0; i < count; ++i)
                {
                    const float x = work->samples[ch][i];
                    lo += a * (x + prev - 2 * lo);
                    top += b * (x + prev - 2 * top);
                    prev = x;
                    if (i < begin) continue;
                    peaks[0] = std::max(peaks[0], std::abs(x - top));
                    peaks[1] = std::max(peaks[1], std::abs(top - lo));
                    peaks[2] = std::max(peaks[2], std::abs(lo));
                }
            }
        }
        for (size_t i = 0; i < peaks.size(); ++i)
            bands[i] = std::max(db(peaks[i]), bands[i] - fall);
        frame.bandInDb = bands;
        // Availability, not activity. A connected meter at its floor still
        // owns all three input columns and lets the renderer show IDLE.
        frame.hasBands = true;
    }
};
} // namespace errasynth::moduleviz
