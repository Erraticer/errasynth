#pragma once
#include "AnalysisSnapshot.h"
#include "WaveFrameEdit.h"

namespace erra_analysis
{
// Append an editable modifier to each group, always from the captured table.
inline json warpedTable (const json& source, double power)
{
    auto table = source;
    // Phase warping can introduce substantial DC on asymmetric frames.
    // Use the native per-frame correction in both preview and commit.
    table["remove_all_dc"] = true;
    const json key {{"position", 0}, {"horizontal_power", power}, {"vertical_power", 0.0}};
    const json warp {{"type", "Wave Warp"}, {"interpolation_style", 1},
                     {"horizontal_asymmetric", false}, {"vertical_asymmetric", false},
                     {"keyframes", json::array ({key})}};
    for (auto& group : table.at ("groups")) group.at ("components").push_back (warp);
    return table;
}

// Message thread only. Compare editor sources too, including keyframes that
// render identically. Do not serialise sample PCM or retain editor pointers.
inline json sourceIds (SynthBase& src)
{
    json ids = json::array();
    for (int i = 0; i < vital::kNumOscillators; ++i)
    {
        const auto data = src.getWavetableCreator (i)->stateToJson().dump();
        ids.push_back (juce::String::fromUTF8 (data.c_str()).hashCode64());
    }
    return ids;
}

inline json auditionGuard (const AnalysisSnapshot& state, const json& sources,
                           const juce::String& name, int rate, double bpm)
{
    return json {{"controls", state.controls}, {"mods", state.mods}, {"lfos", state.lfos},
                 {"tuning", state.tuning}, {"bank", state.bankVersion}, {"sources", sources},
                 {"preset", name.toStdString()}, {"rate", rate}, {"bpm", bpm}};
}
}
