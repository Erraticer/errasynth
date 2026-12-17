#pragma once
#include "synth_base.h"
#include "load_save.h"
#include "RenderNote.h"

namespace erra_analysis
{
class OfflineEngine final : public HeadlessSynth
{
public:
    using SynthBase::processAudio;
    using SynthBase::processMidi;
    using SynthBase::processModulationChanges;
    ~OfflineEngine() override { midi_manager_ = nullptr; keyboard_state_ = nullptr; }

    bool restore (const juce::String& snapshot)
    {
        auto state = json::parse (snapshot.toStdString());
        return restore (state);
    }

    bool restore (json& state)
    {
        if (! LoadSave::jsonToState (this, save_info_, state)) return false;
        if (state.count ("tuning")) getTuning()->jsonToState (state["tuning"]);
        return true;
    }
};

}
