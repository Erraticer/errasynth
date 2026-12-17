#pragma once
#include <string>

namespace errasynth_control
{
    // Message thread only. Do not reuse source/key pointers after restoration.
    template <class Processor, class Creator, class Edit>
    std::string editWave (Processor& owner, Creator& creator, Edit edit)
    {
        auto previous = creator.stateToJson();
        owner.beginUndoGesture();
        const bool suspended = owner.isSuspended();
        owner.suspendProcessing (true);
        std::string error;
        try { edit(); }
        catch (...)
        {
            try
            {
                creator.jsonToState (previous);
                error = "wavetable edit failed; restored previous table";
            }
            catch (...) { error = "wavetable edit and rollback failed; inspect slot before continuing"; }
        }
        owner.suspendProcessing (suspended);
        owner.endUndoGesture();
        owner.refreshGui();
        return error;
    }
}
