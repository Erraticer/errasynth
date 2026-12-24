#pragma once
#include "AuditionWav.h"
#include "json/json.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace erra_analysis
{
using PhraseJson = nlohmann::json;

struct PhrasePlan
{
    juce::MidiBuffer events;
    int frames = 0, lastOff = 0, firstNote = 0, firstVelocity = 0;
    double bpm = 120;
    PhraseJson timing;

    // Store the actual sample schedule as the comparison key. Sorting releases
    // first permits adjacent repeats. Preserve caller order for chord voices.
    std::string prepare (const PhraseJson& p, int rate, int channels, double currentBpm)
    {
        if (rate < 16000 || rate > 384000 || channels < 1 || channels > 2)
            return "phrase requires mono/stereo at 16..384 kHz";
        if (! p.is_object() || ! p.count ("notes") || ! p.at ("notes").is_array()
            || p.at ("notes").empty() || p.at ("notes").size() > 128)
            return "phrase needs 1..128 notes";
        for (auto it = p.begin(); it != p.end(); ++it)
            if (it.key() != "notes" && it.key() != "units" && it.key() != "bpm" && it.key() != "tailSeconds")
                return "unexpected phrase field: " + it.key();
        if ((p.count ("units") && ! p.at ("units").is_string())
            || (p.count ("bpm") && ! p.at ("bpm").is_number())
            || (p.count ("tailSeconds") && ! p.at ("tailSeconds").is_number()))
            return "use units string and numeric bpm, tailSeconds";
        const auto units = p.value ("units", std::string ("seconds"));
        bpm = p.value ("bpm", currentBpm);
        const double tail = p.value ("tailSeconds", 1.0);
        if ((units != "beats" && units != "seconds") || ! std::isfinite (bpm)
            || bpm < 20 || bpm > 300 || ! std::isfinite (tail) || tail < 0 || tail > 15)
            return "expected seconds or beats, bpm 20..300, tailSeconds 0..15";
        const double scale = units == "beats" ? 60.0 / bpm : 1.0;
        struct Event { int frame, pitch, velocity; };
        std::vector<Event> sorted;
        for (const auto& n : p.at ("notes"))
        {
            if (! n.is_object() || n.size() != 4 || ! n.count ("note") || ! n.count ("velocity")
                || ! n.count ("start") || ! n.count ("length") || ! n.at ("start").is_number()
                || ! n.at ("length").is_number() || ! n.at ("note").is_number_integer()
                || ! n.at ("velocity").is_number_integer() || n.at ("note") < 0 || n.at ("note") > 127
                || n.at ("velocity") < 1 || n.at ("velocity") > 127)
                return "each note requires note 0..127, velocity 1..127, start and length";
            double start = n.at ("start").get<double>() * scale;
            double end = start + n.at ("length").get<double>() * scale;
            if (! std::isfinite (start) || ! std::isfinite (end) || start < 0 || end <= start || end > 30.0000001)
                return "invalid note time or phrase exceeds 30 seconds";
            int on = juce::roundToInt (rate * start), off = juce::roundToInt (rate * end);
            if (off <= on) return "note shorter than a sample";
            int pitch = n.at ("note").get<int>();
            sorted.push_back ({on, pitch, n.at ("velocity").get<int>()});
            sorted.push_back ({off, pitch, 0});
            lastOff = std::max (lastOff, off);
        }
        frames = lastOff + juce::roundToInt (rate * tail);
        if (frames > 30 * rate || frames < rate / 20 || frames > 5760000)
            return "phrase including tail requires 0.05..30 seconds and at most 5760000 frames";
        std::stable_sort (sorted.begin(), sorted.end(), [] (auto a, auto b) {
            return a.frame != b.frame ? a.frame < b.frame : (a.velocity == 0 && b.velocity != 0);
        });
        firstNote = sorted.front().pitch;
        firstVelocity = sorted.front().velocity;
        bool active[128] {};
        timing = {{"rate", rate}, {"channels", channels}, {"frames", frames}, {"bpm", bpm}};
        for (auto e : sorted)
        {
            if (e.velocity && active[e.pitch]) return "overlapping notes of the same pitch";
            active[e.pitch] = e.velocity != 0;
            events.addEvent (e.velocity ? juce::MidiMessage::noteOn (1, e.pitch, (juce::uint8) e.velocity)
                                        : juce::MidiMessage::noteOff (1, e.pitch), e.frame);
            timing["events"].push_back ({e.frame, e.pitch, e.velocity});
        }
        return {};
    }
};

// BS.1770 K-weighting at the render rate. Keep 100 ms bin sums, avoiding
// an extra copy of long stereo clips. Only full 400 ms gates are measured.
inline double phraseLoudness (const juce::AudioBuffer<float>& buffer, int rate)
{
    const int bins = (int) std::floor (buffer.getNumSamples() * 10.0 / rate);
    if (bins < 4) return -INFINITY;
    std::vector<double> sums ((size_t) bins);
    struct Filter
    {
        double b0, b1, b2, a1, a2, s1 = 0, s2 = 0;
        double process (double x)
        {
            double y = b0*x + s1;
            s1 = b1*x - a1*y + s2;
            s2 = b2*x - a2*y;
            return y;
        }
    };
    const double k = std::tan (juce::MathConstants<double>::pi * 1681.974450955533 / rate);
    const double q = k / 0.7071752369554196, d = 1 + q + k*k;
    const double vh = std::pow (10., 3.999843853973347 / 20.);
    const double vb = std::pow (vh, .4996667741545416);
    const double h = std::tan (juce::MathConstants<double>::pi * 38.13547087602444 / rate);
    const double r = h / .5003270373238773, f = 1 + r + h*h;
    auto boundary = [rate] (int i) { return juce::roundToInt (i * .1 * rate); };
    for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
    {
        Filter shelf {(vh+vb*q+k*k)/d, 2*(k*k-vh)/d, (vh-vb*q+k*k)/d, 2*(k*k-1)/d, (1-q+k*k)/d};
        Filter high {1, -2, 1, 2*(h*h-1)/f, (1-r+h*h)/f};
        auto* data = buffer.getReadPointer (ch);
        for (int i = 0; i < bins; ++i)
        {
            const int end = boundary (i+1);
            double sum = 0;
            for (int j = boundary (i); j < end; ++j)
            {
                const double y = high.process (shelf.process (data[j]));
                sum += y*y;
            }
            sums[(size_t) i] += sum;
        }
    }
    auto gated = [&] (double threshold) {
        double sum = 0;
        int count = 0;
        for (int i = 0; i+3 < bins; ++i)
        {
            const auto* p = sums.data() + i;
            const double power = (p[0]+p[1]+p[2]+p[3]) / (boundary (i+4) - boundary (i));
            if (power > threshold) { sum += power; ++count; }
        }
        return count ? sum/count : 0.0;
    };
    const double floor = std::pow (10., (-70.0 + .691) / 10.);
    auto energy = gated (std::max (floor, gated (floor) * .1));
    return energy > 0 ? -0.691 + 10 * std::log10 (energy) : -INFINITY;
}
}
