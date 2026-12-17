#pragma once
#include "AudioAnalyzer.h"
#include "json/json.h"

namespace erra_analysis
{
inline nlohmann::json noteReport (juce::AudioBuffer<float>& scratch, double rate,
                                  double seconds, int note, float velocity)
{
    using Json = nlohmann::json;
    Json out = Json::parse (erra_analysis::analysisToJson (scratch, rate, seconds, note, velocity).toStdString());
    if (seconds > 5.0)
    {
        // One uninterrupted note. Full-window levels include the start of
        // each slice; spectral measurements use the normal settled window.
        Json segments = Json::array();
        const int step = juce::jmax (1, (int) std::lround (rate));
        for (int start = 0; start < scratch.getNumSamples(); start += step)
        {
            const int count = juce::jmin (step, scratch.getNumSamples() - start);
            juce::AudioBuffer<float> view (scratch.getArrayOfWritePointers(),
                                           scratch.getNumChannels(), start, count);
            const auto stats = Json::parse (erra_analysis::analysisToJson (
                view, rate, count / rate, note, velocity).toStdString());
            Json segment {{"startSeconds", start / rate}, {"frames", count}};
            for (const auto* key : { "fullRms", "fullPeak", "stereoWidth", "centroidHz", "silent" })
                if (stats.count (key)) segment[key] = stats[key];
            segments.push_back (std::move (segment));
        }
        out["segments"] = std::move (segments);
    }
    out["ok"] = true;
    return out;
}
}
