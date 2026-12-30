#pragma once
#include <cmath>
#include <string>
#include <vector>

namespace errasynth_control
{
    struct ParameterChange
    {
        std::string name;
        float before, target, actual;
    };

    // Only a candidate for the existing whole-state check at undo settlement.
    // A real tempo edit can be overwritten by the next host block, so compare
    // the value at the write as well as the original request and readback.
    inline bool unchangedForClockCheck (const ParameterChange& edit, float atWrite,
                                        double bpmBefore, double bpmAfter)
    {
        if (edit.before != edit.target || atWrite != edit.target || edit.actual != edit.target)
            return false;
        if (edit.name != "beats_per_minute") return true;
        // Vital stores beats per second, even though the control is named BPM.
        return bpmBefore == bpmAfter && bpmBefore > 0 && std::isfinite (bpmBefore)
            && edit.target == static_cast<float> (bpmBefore) / 60.0f;
    }

    // Message thread. Host notifications already delivered cannot be recalled.
    template <class Write>
    std::string writeParameters (std::vector<ParameterChange>& changes, Write write)
    {
        if (changes.empty()) return {};
        size_t attempted = 0;
        try
        {
            for (auto& item : changes)
            {
                ++attempted;
                if (! write (item.name, item.target, item.actual))
                    break;
                if (attempted == changes.size()) return {};
            }
        }
        catch (...) {}
        bool restored = true;
        while (attempted > 0)
        {
            auto& item = changes[--attempted];
            float out = 0;
            try
            {
                if (! write (item.name, item.before, out) || out != item.before)
                    restored = false;
            }
            catch (...) { restored = false; }
        }
        return restored ? "batch failed; previous values restored"
                        : "batch rollback incomplete; read back before retrying";
    }

    template <class Processor, class Write>
    std::string editParameters (Processor& processor, std::vector<ParameterChange>& changes, Write write)
    {
        processor.beginUndoGesture();
        struct End { Processor& p; ~End() { p.endUndoGesture(); } } end { processor };
        return writeParameters (changes, write);
    }
}
