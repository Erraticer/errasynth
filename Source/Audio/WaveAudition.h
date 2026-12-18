#pragma once
#include "AnalysisSnapshot.h"
#include "WaveFrameEdit.h"

namespace erra_analysis
{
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
