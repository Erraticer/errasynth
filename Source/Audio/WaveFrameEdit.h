#pragma once
#include "WaveDesign.h"
#include "wave_source.h"
#include "wavetable_creator.h"
#include "wavetable_group.h"
#include "wavetable_component_factory.h"
#include <complex>
#include <cstring>

namespace wave_design
{
// Protect the source timeline, including neighbours used for interpolation.
// No rendered buffer or modifier is baked into an edit.
inline std::string revision (WaveSource& source, int slot, int group)
{
    juce::uint64 hash = 14695981039346656037ULL;
    auto mix = [&] (const void* data, size_t bytes) {
        auto* p = static_cast<const unsigned char*> (data);
        while (bytes--) hash = (hash ^ *p++) * 1099511628211ULL;
    };
    int meta[] { slot, group, source.getInterpolationMode(), source.getInterpolationStyle() };
    mix (meta, sizeof meta);
    for (int i = 0; i < source.numFrames(); ++i)
    {
        int pos = source.getKeyframe (i)->position();
        mix (&pos, sizeof pos);
        mix (source.getWaveFrame (i)->time_domain, size * sizeof (float));
    }
    return juce::String::toHexString ((juce::int64) hash).toStdString();
}

inline bool integer (const J& v, int lo, int hi)
{
    return v.is_number_integer() && v >= lo && v <= hi;
}

inline bool bounded (const J& v, double lo, double hi)
{
    return v.is_number() && v >= lo && v <= hi;
}

// FFT coefficients use cosine phase. Expose sine degrees so phase=0
// matches a positive partial from wavetable_generate.
inline std::string spectrum (const J& r, Frame& data, J& result)
{
    constexpr float scale = size / 2;
    constexpr float rad = juce::MathConstants<float>::pi / 180;
    std::array<float, size * 2> buf {};
    juce::dsp::FFT fft (11);
    auto forward = [&] {
        std::copy (data.begin(), data.end(), buf.begin());
        fft.performRealOnlyForwardTransform (buf.data(), true);
    };
    auto phase = [&] (int k) {
        float x = buf[2*k], y = buf[2*k+1];
        return std::hypot (x,y) < scale * 1e-7f ? 0.f : std::atan2 (x,-y) / rad;
    };
    if (r.count ("samples"))
    {
        const auto& samples = r.at ("samples");
        if (! samples.is_array() || samples.size() != size || r.count ("partials"))
            return "provide either 2048 samples in [-1,1] or partials";
        for (int i = 0; i < size; ++i)
        {
            if (! bounded (samples[i], -1, 1)) return "invalid sample";
            data[i] = samples[i].get<float>();
        }
    }
    forward();
    if (r.count ("partials"))
    {
        const auto& edits = r.at ("partials");
        if (! edits.is_array() || edits.empty() || edits.size() > 128)
            return "expected 1..128 partial edits";
        std::array<bool, size/2> seen {};
        for (const auto& e : edits)
        {
            if (! e.is_object() || ! e.count ("bin") || ! integer (e.at ("bin"), 1, size/2-1)
                || (! e.count ("amplitude") && ! e.count ("phaseDeg"))
                || e.size() != 1 + e.count ("amplitude") + e.count ("phaseDeg")
                || (e.count ("amplitude") && ! bounded (e.at ("amplitude"), 0, 2))
                || (e.count ("phaseDeg") && ! bounded (e.at ("phaseDeg"), -180, 180)))
                return "use bin 1..1023 with amplitude 0..2 and/or phaseDeg -180..180";
            int k = e.at ("bin").get<int>();
            if (seen[k]) return "duplicate bin";
            seen[k] = true;
            float a = e.value ("amplitude", std::hypot (buf[2*k], buf[2*k+1]) / scale);
            float angle = e.value ("phaseDeg", phase (k)) * rad;
            buf[2*k] = scale * a * std::sin (angle);
            buf[2*k+1] = -scale * a * std::cos (angle);
        }
        fft.performRealOnlyInverseTransform (buf.data());
        std::copy_n (buf.begin(), size, data.begin());
        forward();
    }
    float peak = 0;
    for (auto x : data)
    {
        if (! std::isfinite (x)) return "non-finite source";
        peak = std::max (peak, std::abs (x));
    }
    if (r.count ("partials") && peak > 2.00001f) return "source peak exceeds 2; reduce amplitudes";
    result["sourcePeak"] = peak;
    if (r.value ("includeSamples", false)) result["samples"] = data;
    const int start = r.value ("firstBin", 1);
    for (int k = start; k < std::min (size/2, start + r.value ("bins", 12)); ++k)
        result["spectrum"].push_back (J{{"bin", k}, {"amplitude", std::hypot (buf[2*k],buf[2*k+1])/scale},
                                       {"phaseDeg", phase (k)}});
    return {};
}
}
