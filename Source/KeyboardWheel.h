#pragma once
#include "PluginProcessor.h"

#if ! ERRA_FX_ONLY
namespace osui
{
// One per editor wheel. Message thread only. Call end() on mouse-up,
// capture loss and hiding. The processor must outlive the editor.
class KeyboardWheel final
{
public:
    enum Kind { Pitch, Mod };
    KeyboardWheel (ErraSynthAudioProcessor& processor, Kind k)
        : proc (processor), pitch (k == Pitch),
          lane (pitch ? proc.engine().bend : proc.engine().modulation),
          bridge (proc.findBridge (pitch ? "pitch_wheel" : "mod_wheel")) {}
    ~KeyboardWheel() { end(); }

    float raw() const { return lane.display.load(); }

    bool begin()
    {
        if (notifying) return false;
        end();
        if (! bridge || proc.isSuspended()) return false;
        lane.touched.store (true);
        revision = ++lane.revision;
        parameterWrites = lane.parameterWrites;
        needsCentre = false;
        active = true;
        notifying = true;
        bridge->beginChangeGesture();
        finishNotification();
        return active;
    }

    bool setRaw (float value)
    {
        if (! active || notifying || ! std::isfinite (value)) return false;
        value = juce::jlimit (pitch ? -1.f : 0.f, 1.f, value);
        bool accepted = false;
        {
            const juce::ScopedLock lock (proc.getCallbackLock());
            // A preset replacement invalidates the modulation gesture
            // without claiming manual control of the PROJECT lane.
            if (lane.revision == revision && (pitch || lane.parameterWrites == parameterWrites)
                && ! proc.isSuspended())
            {
                auto& e = proc.engine();
                if (pitch)
                {
                    e.midiBendMask.store (0);
                    e.mousePitch.store (bridge->convertToPluginValue (value));
                    e.pitchWheelGuiChanged (value);
                }
                else
                {
                    e.valueChanged ("mod_wheel", value);
                    e.modWheelGuiChanged (value);
                }
                lane.display.store (value);
                ++lane.notifyEpoch;
                accepted = true;
            }
        }
        if (accepted)
        {
            // Already applied. Do not hold ValueBridge's source_changed_
            // across callbacks: an overlapping host write must still land.
            needsCentre = pitch && value != 0.f;
            notifying = true;
            bridge->sendValueChangedMessageToListeners (bridge->convertToPluginValue (value));
            finishNotification();
        }
        else end();
        return accepted;
    }

    void end()
    {
        if (! active) return;
        // JUCE delivers parameter listeners before processor listeners.
        // A nested end must not overtake the in-flight drag notification.
        if (notifying) { endRequested = true; return; }
        active = false;
        lane.touched.store (false);
        notifying = true;
        if (pitch)
        {
            const juce::ScopedLock lock (proc.getCallbackLock());
            auto& e = proc.engine();
            if (revision == lane.revision && e.mousePitch.exchange (-1.f) >= 0.f)
            {
                e.pitchWheelGuiChanged (0.f);
                e.valueChanged ("pitch_wheel", 0.f);
                lane.display.store (0.f);
            }
        }
        // A hardware takeover / mode reset releases the mouse automation
        // without writing into the engine. Never echo an incoming host edit.
        if (needsCentre && lane.parameterWrites == parameterWrites)
            bridge->sendValueChangedMessageToListeners (0.5f);
        bridge->endChangeGesture();
        notifying = false;
    }

private:
    ErraSynthAudioProcessor& proc;
    const bool pitch;
    VitalEngine::Wheel& lane;
    ValueBridge* const bridge;
    unsigned revision = 0, parameterWrites = 0;
    bool active = false, notifying = false, endRequested = false, needsCentre = false;

    void finishNotification()
    {
        notifying = false;
        if (endRequested) { endRequested = false; end(); }
    }
    JUCE_DECLARE_NON_COPYABLE (KeyboardWheel)
};
}
#endif
