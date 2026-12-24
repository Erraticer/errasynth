#pragma once
#include "WaveFrameEdit.h"

namespace wave_design
{
// Reorder existing keys without moving their timeline positions. Scale complex
// bins together to preserve phase. DC, fundamental and Nyquist are never scaled.
struct RecipeKey
{
    Frame samples;
    std::array<float, size * 2> bins {};
    int origin = 0;
    bool dirty = false;
    double brightness = 0;

    void measure()
    {
        double sum = 0, weighted = 0;
        for (int k = 1; k < size/2; ++k)
        {
            double x = bins[2*k], y = bins[2*k+1];
            const double power = x*x + y*y;
            sum += power;
            weighted += power * k;
        }
        brightness = sum > 0 ? weighted / sum : 0;
    }
};

// Work on copies. Bound both memory and FFT work on the editor thread.
inline std::string recipe (WaveSource& source, int first, const J& spec,
                           std::vector<Frame>& output, J& report)
{
    if (first < 0 || ! spec.is_object() || spec.size() != 2 || ! spec.count ("endPosition")
        || ! integer (spec.at ("endPosition"), 0, 256) || ! spec.count ("steps")
        || ! spec.at ("steps").is_array() || spec.at ("steps").empty() || spec.at ("steps").size() > 8)
        return "select existing start and endPosition keys and 1..8 steps";
    int last = first;
    const int end = spec.at ("endPosition").get<int>();
    while (last < source.numFrames() && source.getKeyframe (last)->position() < end) ++last;
    if (last >= source.numFrames() || source.getKeyframe (last)->position() != end || last-first >= 64)
        return "endPosition must be a key at or after position, up to 64 keys per edit";

    const int count = last-first+1;
    auto position = [&] (int i) { return source.getKeyframe (first+i)->position(); };
    juce::dsp::FFT fft (11);
    std::vector<RecipeKey> keys ((size_t) count);
    std::vector<int> order;
    for (int i = 0; i < count; ++i)
    {
        auto& key = keys[i];
        key.origin = position (i);
        std::copy_n (source.getWaveFrame (first+i)->time_domain, size, key.samples.begin());
        for (float x : key.samples)
            if (! std::isfinite (x) || std::abs (x) > 2.00001f) return "invalid source peak";
        std::copy (key.samples.begin(), key.samples.end(), key.bins.begin());
        fft.performRealOnlyForwardTransform (key.bins.data(), true);
        order.push_back (i);
    }
    for (const auto& step : spec.at ("steps"))
    {
        if (! step.is_object() || ! step.count ("op") || ! step.at ("op").is_string())
            return "each recipe step needs an op";
        const auto op = step.at ("op").get<std::string>();
        if (op == "reverse" && step.size() == 1)
            std::reverse (order.begin(), order.end());
        else if (op == "sortBrightness" && step.size() == 1)
        {
            for (auto& key : keys) key.measure();
            std::stable_sort (order.begin(), order.end(), [&] (int a, int b) {
                return keys[a].brightness < keys[b].brightness;
            });
        }
        else if (op == "scale")
        {
            if (! step.count ("gain") || ! bounded (step.at ("gain"), 0, 2)
                || (step.count ("endGain") && (count == 1 || ! bounded (step.at ("endGain"), 0, 2)))
                || ! integer (step.value ("firstBin", J (2)), 2, 1023)
                || ! integer (step.value ("lastBin", J (1023)), 2, 1023)
                || (step.count ("band") && ! step.at ("band").is_string())
                || step.size() != 2 + step.count ("band") + step.count ("endGain")
                                   + step.count ("firstBin") + step.count ("lastBin"))
                return "scale needs gain 0..2, optional endGain for a range, band, firstBin and lastBin 2..1023";
            const int low = step.value ("firstBin", 2), high = step.value ("lastBin", 1023);
            const auto band = step.value ("band", std::string ("all"));
            if (low > high || (band != "all" && band != "odd" && band != "even"))
                return "choose all, odd or even with ascending bin range";
            const float startGain = step.at ("gain").get<float>();
            for (int i = 0; i < count; ++i)
            {
                const float t = count == 1 ? 0.f : float (position (i)-position (0))/(end-position (0));
                const float gain = startGain + t * (step.value ("endGain", startGain)-startGain);
                if (gain == 1.f) continue;
                auto& key = keys[order[i]];
                for (int k = low; k <= high; ++k)
                {
                    if ((band == "odd" && k%2 == 0) || (band == "even" && k%2)) continue;
                    key.bins[2*k] *= gain;
                    key.bins[2*k+1] *= gain;
                    key.dirty = true;
                }
            }
        }
        else return "expected reverse, sortBrightness or scale with no extra fields";
    }
    report["keys"] = J::array();
    int changed = 0;
    for (int i = 0; i < count; ++i)
    {
        auto& key = keys[order[i]];
        key.measure();
        const float fundamental = std::hypot (key.bins[2], key.bins[3]) / (size/2);
        if (key.dirty)
        {
            fft.performRealOnlyInverseTransform (key.bins.data());
            std::copy_n (key.bins.begin(), size, key.samples.begin());
        }
        float peak = 0;
        for (float x : key.samples)
        {
            if (! std::isfinite (x) || std::abs (x) > 2.00001f)
                return "recipe source peak exceeds 2, reduce gain";
            peak = std::max (peak, std::abs (x));
        }
        if (! std::equal (key.samples.begin(), key.samples.end(), source.getWaveFrame (first+i)->time_domain))
            ++changed;
        report["keys"].push_back (J {{"position", position (i)}, {"fromPosition", key.origin},
            {"powerCentroidBin", key.brightness}, {"fundamental", fundamental}, {"peak", peak}});
        output.push_back (key.samples);
    }
    report["changedKeys"] = changed;
    return {};
}
}
