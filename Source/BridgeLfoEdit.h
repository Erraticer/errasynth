#pragma once
#include <string>
#include <juce_core/juce_core.h>

namespace errasynth_control
{
    // Called on the message thread. Never expose a partially restored shape to DSP.
    template <class Processor, class Line, class Edit>
    std::string editLfo (Processor& owner, Line& line, Edit edit)
    {
        std::string error;
        auto previous = line.stateToJson();
        owner.beginUndoGesture();
        {
            struct End { Processor& p; ~End() { p.endUndoGesture(); } } end { owner };
            const juce::ScopedLock lock (owner.getCallbackLock());
            try { edit(); }
            catch (...)
            {
                try
                {
                    line.jsonToState (previous);
                    error = "LFO edit failed; restored previous shape";
                }
                catch (...) { error = "LFO edit and rollback failed; inspect shape before continuing"; }
            }
        }
        owner.refreshGui();
        return error;
    }
}
