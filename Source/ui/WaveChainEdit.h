#pragma once
#include "../PluginProcessor.h"
#include "../BridgeWaveEdit.h"
#include "wavetable_creator.h"
#include "wavetable_group.h"
#include "wavetable_component_factory.h"
#include "wavetable_component.h"
#include "wavetable_keyframe.h"
#include <memory>

namespace osui::wavechain
{
    using Factory = WavetableComponentFactory;
    enum Action { newSource = 1, duplicate, moveUp, moveDown, remove, addFirst = 10, presetFirst = 30 };

    struct Target
    {
        int group, component, key;
    };

    // Values use the native keyframe units. Only the named fields change.
    inline const char* presetName (int type, int choice)
    {
        static constexpr const char* labels[][3] = {
            { "Phase 45 degrees", "Phase 90 degrees", "Phase 180 degrees" },
            { "Window edges 10%", "Window edges 25%", "Window edges 40%" },
            { "Cutoff bin 4", "Cutoff bin 16", "Cutoff bin 64" },
            { "Slew 0.05", "Slew 0.20", "Slew 0.50" },
            { "Fold 1x", "Fold 2x", "Fold 4x" },
            { "Horizontal warp -2", "Horizontal warp 0", "Horizontal warp +2" }
        };
        static_assert (Factory::kNumComponentTypes - Factory::kBeginModifierTypes == 6);
        return labels[type - Factory::kBeginModifierTypes][choice];
    }

    inline void setPreset (WavetableComponent& component, int key, int choice)
    {
        auto* frame = component.getFrameAt (key);
        auto data = frame->stateToJson();
        switch (component.getType())
        {
            case Factory::kPhaseModifier: data["phase"] = juce::MathConstants<float>::pi * (1 << choice) / 4; break;
            case Factory::kWaveWindow:
                data["left_position"] = 0.10f + choice * 0.15f;
                data["right_position"] = 0.90f - choice * 0.15f;
                break;
            case Factory::kFrequencyFilter: data["cutoff"] = 2.0f + 2 * choice; break;
            case Factory::kSlewLimiter:
                data["up_run_rise"] = data["down_run_rise"] = choice == 0 ? 0.05f : choice == 1 ? 0.2f : 0.5f;
                break;
            case Factory::kWaveFolder: data["fold_boost"] = float (1 << choice); break;
            case Factory::kWaveWarp: data["horizontal_power"] = float (2 * choice - 2); break;
            default: return;
        }
        frame->jsonToState (data);
    }

    inline bool allowed (WavetableCreator& creator, Target t, int action)
    {
        if (action == newSource) return true;
        if (t.group < 0 || t.group >= creator.numGroups()) return false;
        auto* g = creator.getGroup (t.group);
        if (t.component < 0 || t.component >= g->numComponents()) return false;
        auto* c = g->getComponent (t.component);
        const bool modifier = t.component > 0 && c->getType() >= Factory::kBeginModifierTypes;
        if (action >= addFirst && action < addFirst + Factory::numModifierTypes()) return true;
        if (action == remove) return modifier || (t.component == 0 && creator.numGroups() > 1);
        if (action == duplicate) return modifier || t.component == 0;
        if (! modifier) return false;
        if (action == moveUp) return t.component > 1;
        if (action == moveDown) return t.component + 1 < g->numComponents();
        return action >= presetFirst && action < presetFirst + 3 && t.key >= 0 && t.key < c->numFrames();
    }

    inline bool apply (ErraSynthAudioProcessor& owner, WavetableCreator& creator, Target& t, int action)
    {
        if (! allowed (creator, t, action)) return false;
        auto next = t;
        const auto error = errasynth_control::editWave (owner, creator, [&] {
            if (action == newSource || (action == duplicate && t.component == 0))
            {
                auto source = std::make_unique<WavetableGroup>();
                if (action == duplicate) source->jsonToState (creator.getGroup (t.group)->stateToJson());
                else source->loadDefaultGroup();
                creator.addGroup (source.release());
                next = { creator.numGroups() - 1, 0, 0 };
            }
            else if (action == remove && t.component == 0)
            {
                creator.removeGroup (t.group);
                next.group = std::min (t.group, creator.numGroups() - 1);
            }
            else
            {
                auto* g = creator.getGroup (t.group);
                auto* c = g->getComponent (t.component);
                if (action == remove)
                {
                    g->removeComponent (t.component);
                    next.component = std::min (t.component, g->numComponents() - 1);
                }
                else if (action == moveUp) { g->moveUp (t.component); --next.component; }
                else if (action == moveDown) { g->moveDown (t.component); ++next.component; }
                else if (action >= presetFirst) setPreset (*c, t.key, action - presetFirst);
                else
                {
                    auto type = action == duplicate ? c->getType() : Factory::getModifierType (action - addFirst);
                    std::unique_ptr<WavetableComponent> mod (Factory::createComponent (type));
                    if (action == duplicate) mod->jsonToState (c->stateToJson());
                    else
                    {
                        mod->insertNewKeyframe (0);
                        setPreset (*mod, 0, type == Factory::kWaveWarp ? 2 : 1);
                    }
                    g->addComponent (mod.release());
                    next.component = g->numComponents() - 1;
                }
            }
            creator.render();
        });
        if (! error.empty()) return false;
        t = next;
        return true;
    }
}
