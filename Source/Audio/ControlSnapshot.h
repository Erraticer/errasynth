#pragma once
#include "synth_base.h"
#include "modulation_connection_processor.h"

namespace erra
{
// Keep empty slots: modulation amounts and mappings are addressed by slot.
struct ControlSnapshot
{
    json controls, mods, lfos;

    void captureControls (SynthBase& src)
    {
        for (auto& item : src.getControls()) controls[item.first] = item.second->value();
        for (int i = 0; i < vital::kMaxModulationConnections; ++i)
        {
            auto* link = src.getModulationBank().atIndex (i);
            json m {{"source", link->source_name}, {"destination", link->destination_name}};
            auto* line = link->modulation_processor->lineMapGenerator();
            if (! line->linear()) m["line_mapping"] = line->stateToJson();
            mods.push_back (std::move (m));
        }
        for (int i = 0; i < vital::kNumLfos; ++i)
            lfos.push_back (src.getLfoSource (i)->stateToJson());
    }
};
}
