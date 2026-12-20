#pragma once
#include <algorithm>
#include <cmath>
#include <string>

namespace erra::voices
{
    inline bool isUnison (const std::string& name)
    {
        return name == "osc_1_unison_voices" || name == "osc_2_unison_voices"
            || name == "osc_3_unison_voices";
    }

    // Mirror SynthOscillator and ChorusModule without changing stored automation.
    inline int unison (float value)
    {
        return static_cast<int> (std::clamp (std::round (value), 1.0f, 16.0f));
    }

    inline int chorusPairs (float value)
    {
        return static_cast<int> (std::clamp (value, 1.0f, 4.0f));
    }
}
