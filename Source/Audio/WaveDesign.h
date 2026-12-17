#pragma once
#include "FxpVitalConverter.h"
#include "WavetableFileFormat.h"
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <cmath>

namespace wave_design
{
using J = nlohmann::json;
constexpr int size = 2048;
using Frame = std::array<float, size>;

inline bool amplitudes (const J& values, std::vector<double>& out)
{
    if (! values.is_array() || values.empty() || values.size() > 128) return false;
    bool audible = false;
    for (const auto& a : values)
    {
        if (! a.is_number()) return false;
        const double value = a.get<double>();
        if (! std::isfinite (value) || std::abs (value) > 1) return false;
        audible |= std::abs (value) > 1e-6;
        out.push_back (value);
    }
    return audible;
}

// Sine partials indexed from the fundamental. Use one gain for both ends so
// relative amplitude survives interpolation. No live engine or file access.
inline bool generate (const J& request, J& table)
{
    std::vector<double> start, end;
    if (! request.count ("harmonics") || ! amplitudes (request.at ("harmonics"), start))
        return false;
    const bool morph = request.count ("endHarmonics") != 0;
    if (morph && ! amplitudes (request.at ("endHarmonics"), end)) return false;
    if (request.count ("frames") && (! request.at ("frames").is_number_integer()
        || request.at ("frames") < 1 || request.at ("frames") > 256)) return false;
    const int frames = request.value ("frames", morph ? 16 : 1);
    if (morph != (frames > 1)) return false;
    if (request.count ("name") && ! request.at ("name").is_string()) return false;
    const auto name = request.value ("name", std::string ("Harmonics"));
    if (name.empty() || name.size() > 128) return false;
    if (! morph) end = start;
    Frame a {}, b {}, data {};
    float peak = 0;
    for (int i = 0; i < size; ++i)
    {
        double x = 0, y = 0;
        for (size_t h = 0; h < std::max (start.size(), end.size()); ++h)
        {
            const double partial = std::sin (juce::MathConstants<double>::twoPi * (h + 1) * i / size);
            if (h < start.size()) x += partial * start[h];
            if (h < end.size()) y += partial * end[h];
        }
        a[i] = (float) x;
        b[i] = (float) y;
        peak = std::max (peak, std::max (std::abs (a[i]), std::abs (b[i])));
    }
    if (peak <= 0) return false;
    table = fxp2vital::defaultWavetable (name.c_str());
    auto& source = table["groups"][0]["components"][0];
    source["interpolation_style"] = 1;
    auto& keys = source["keyframes"];
    keys = J::array();
    for (int f = 0; f < frames; ++f)
    {
        const double t = frames == 1 ? 0 : (double) f / (frames - 1);
        for (int i = 0; i < size; ++i)
            data[i] = (float) (((1 - t) * a[i] + t * b[i]) / peak);
        keys.push_back (J{{"position", (int) std::lround (255 * t)}, {"interpolation", 1},
                          {"wave_data", fxp2vital::b64 (data.data(), size)}});
    }
    return true;
}

struct Features
{
    double centroid = 0, movement = 0;
    int frames = 0;
};

// Only rank direct waveform sources. A modifier stack cannot be represented
// by its unmodified keyframes. Do not instantiate it on the live oscillator.
inline bool measure (const juce::File& file, juce::AudioFormatManager& formats,
                     juce::dsp::FFT& fft, Features& result)
{
    std::unique_ptr<juce::AudioFormatReader> reader;
    J table;
    const J* keys = nullptr;
    if (file.hasFileExtension ("wav"))
    {
        reader.reset (formats.createReaderFor (file));
        if (! reader || reader->lengthInSamples % size != 0) return false;
        result.frames = (int) std::min<juce::int64> (256, reader->lengthInSamples / size);
    }
    else
    {
        if (file.getSize() > 16 * 1024 * 1024) return false;
        if (! errawt::unwrapOnLoad (J::parse (file.loadFileAsString().toStdString()), table))
            return false;
        const auto& groups = table.at ("groups");
        if (groups.size() != 1) return false;
        const auto& components = groups.at (0).at ("components");
        if (components.size() != 1 || components.at (0).at ("type") != "Wave Source") return false;
        keys = &components.at (0).at ("keyframes");
        if (! keys->is_array()) return false;
        result.frames = (int) keys->size();
    }
    if (result.frames <= 0) return false;
    std::array<double, size / 2 + 1> previous {};
    const int probes = std::min (5, result.frames);
    for (int n = 0; n < probes; ++n)
    {
        const int frame = n * (result.frames - 1) / std::max (1, probes - 1);
        std::array<float, size * 2> data {};
        if (reader)
        {
            float* channels[] = { data.data() };
            if (! reader->read (channels, 1, (juce::int64) frame * size, size)) return false;
        }
        else
        {
            juce::MemoryOutputStream bytes;
            if (! juce::Base64::convertFromBase64 (bytes, juce::String (keys->at (frame).at ("wave_data").get<std::string>()))
                || bytes.getDataSize() != size * sizeof (float)) return false;
            std::memcpy (data.data(), bytes.getData(), bytes.getDataSize());
        }
        fft.performFrequencyOnlyForwardTransform (data.data(), true);
        double energy = 0, weighted = 0;
        for (int k = 1; k <= size / 2; ++k)
        {
            const double power = (double) data[k] * data[k];
            energy += power;
            weighted += power * k;
        }
        if (! std::isfinite (energy) || energy < 1e-12) return false;
        result.centroid += weighted / energy / probes;
        for (int k = 1; k <= size / 2; ++k)
        {
            const double fraction = (double) data[k] * data[k] / energy;
            if (n) result.movement += 0.5 * std::abs (fraction - previous[k]) / (probes - 1);
            previous[k] = fraction;
        }
    }
    return true;
}
}
