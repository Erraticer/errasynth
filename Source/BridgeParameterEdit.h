#pragma once
#include <string>
#include <vector>

namespace errasynth_control
{
    struct ParameterChange
    {
        std::string name;
        float before, target, actual;
    };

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
