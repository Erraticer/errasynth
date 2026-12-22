#pragma once
#include "PluginProcessor.h"

// Editor and Agent Bridge use the same message-thread gestures.
namespace errasynth::module_edits
{
    // ---- the engine's spelling of a parameter slot, in one place -------------
    //  UserModuleRack builds these names in the engine, the control port takes them
    //  as strings, and this page has to drop onto exactly the same ones. A second
    //  spelling living here would present as "the drag does nothing", with no
    //  error printed anywhere.
    //
    //  SLOT, not position.  The first argument is UserModuleHost::slot() - the
    //  number the module was given when it was loaded and keeps until it is
    //  unloaded - and deliberately NOT where its card sits in the chain.
    //
    //  This used to be the chain position, and the cost was silent: the 64 slot
    //  parameters are the only way a DAW lane or a modulator can reach a user
    //  module, so a lane written against position 1 stayed on position 1.  Drag
    //  two cards past each other and the automation that was shaping one module
    //  was now shaping the other, with nothing on screen to say so.  Binding the
    //  name to the module instead makes a reorder a change of processing order
    //  only, which is what moving a card looks like it should do.
    inline std::string userModSlotName (int slot, int paramIndex)
    {
        return "user_mod_" + std::to_string (slot + 1)
             + "_param_" + std::to_string (paramIndex + 1);
    }

    // pendingValue is the instantaneous DSP value for a routed parameter.
    // Never promote it to the automation base when constructing a control.
    inline void seedModuleBase (ErraSynthAudioProcessor& proc, errasynth::UserModuleHost& host, int param)
    {
        const auto name = userModSlotName (host.slot(), param);
        for (const auto& link : proc.modulationLinks())
            if (link.destination == name)
                return;
        const auto base = host.parameterInfo (param).toNormalized (host.pendingValue (param));
        const auto& controls = proc.engine().getControls();
        if (controls.count (name) && controls.at (name)->value() != base)
            proc.setControlValue (name, base);
    }


    //  ★ 2026-11-16：把一颗控件拖出来的值写进模块。
    //
    //  必须写**两处**，跟 ModuleCard::configureSlotKnob 的 onValueChange 是
    //  同一条理由：模块拿到的是 base + 调制和（UserModuleRack 每块推一次），
    //  槽里存的才是基值。只写模块的话，挂上 LFO 之后下一次推值就把拖出来的
    //  值拽回旧位置 —— 表现是"拖动只管一拍"。
    //
    //  抽成文件级函数而不是在每个控件里写一遍：这里已经有三个入口了
    //  （格位旋钮、谱窗那行旋钮、现在窗口拖动与 chips），四处各写一份的话
    //  "漏掉 setControlValue"这种错只会出现在其中一处，而且只在挂调制时才看得见。
    inline void writeModuleParam (ErraSynthAudioProcessor& proc,
                                  errasynth::UserModuleHost& host,
                                  int param, float raw)
    {
        if (param < 0 || param >= host.numParameters())
            return;

        const auto& info = host.parameterInfo (param);
        const float v = juce::jlimit (info.min, info.max, raw);

        host.setParameter (param, v);
        if (param < vital::UserModuleRack::kSlotParamCount)
            proc.setControlValue (userModSlotName (host.slot(), param), info.toNormalized (v));
    }

    //  How many slots the engine registers per module.  It is not a property of
    //  the module: a module with five parameters still gets eight slots
    //  (user_mod_<k>_param_1..8), because the table registers them
    //  unconditionally - load_save.cpp drops a modulation connection whose
    //  destination it cannot find, so a slot a patch once aimed at has to keep
    //  its name whether or not a module is loaded.  The card grid is built to
    //  this number (four to a row, see ModuleCard::kGridCols) and the editor
    //  names exactly this many when it retires them from the SETTINGS overlay's
    //  MORE catch-all, so the number lives beside the one function that spells
    //  the names rather than being written out at both call sites.
    //
    //  "Per module", not "per position": a slot belongs to a module for as long
    //  as that module is loaded (see UserModuleHost::slot()), so there are as
    //  many slots as there can be modules - kMaxModules is 8, which is why this
    //  is 8.
    inline constexpr int kUserModSlotsPerModule = vital::UserModuleRack::kSlotParamCount;

    inline int append (ErraSynthAudioProcessor& proc, std::unique_ptr<UserModuleHost> host)
    {
        auto* chain = proc.getUserModuleChain();
        if (! chain || ! host) return -1;
        auto* added = host.get();
        proc.beginUndoGesture();
        const int id = chain->addModule (std::move (host));
        if (id >= 0)
            for (int i = 0; i < kUserModSlotsPerModule && i < added->numParameters(); ++i)
                seedModuleBase (proc, *added, i);
        proc.endUndoGesture();
        return id;
    }

    inline bool remove (ErraSynthAudioProcessor& proc, const UserModuleHost& host)
    {
        auto* chain = proc.getUserModuleChain();
        if (! chain || host.isRemoveRequested()) return false;
        const auto links = proc.modulationLinks();
        const int slot = host.slot();
        proc.beginUndoGesture();
        // Keep the latest host automation value in the pre-removal undo state.
        proc.absorbUndoTop();
        const bool removed = chain->removeModule (host.id());
        if (removed)
            for (const auto& link : links)
                for (int i = 0; i < kUserModSlotsPerModule; ++i)
                    if (link.destination == userModSlotName (slot, i))
                    {
                        proc.engine().disconnectModulation (link.source, link.destination);
                        break;
                    }
        proc.endUndoGesture();
        return removed;
    }
}
