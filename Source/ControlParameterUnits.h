#pragma once
#include "ControlServerInternal.h"

// Explicit units apply to base controls only. Raw numbers and the engine's
// existing metadata stay on the original scale, including min/max/default.
namespace errasynth_control
{
    enum class ParamUnit { none, envTime, rate, cutoff, master };

    inline ParamUnit parameterUnit (const std::string& name, const vital::ValueDetails& d)
    {
        using D = vital::ValueDetails;
        if (name == "volume" && d.value_scale == D::kSquareRoot)
            return ParamUnit::master;
        if (name.rfind ("env_", 0) == 0 && d.value_scale == D::kQuartic)
            return ParamUnit::envTime;
        if (name.rfind ("lfo_", 0) == 0 && juce::String (name).endsWith ("_frequency")
            && d.value_scale == D::kExponential)
            return ParamUnit::rate;
        if (semitoneFrequencyHz (name, juce::String (d.display_units), 69.0f) > 0)
            return ParamUnit::cutoff;
        return ParamUnit::none;
    }

    inline std::string rateSyncKey (const std::string& name)
    {
        return name.substr (0, name.rfind ('_') + 1) + "sync";
    }

    inline Json physicalValue (ParamUnit kind, double raw)
    {
        switch (kind)
        {
            case ParamUnit::envTime: return Json {{"ms", 1000.0 * raw * raw * raw * raw}};
            case ParamUnit::master:  return Json {{"db", std::sqrt (raw) - 80.0}};
            case ParamUnit::rate:    return Json {{"hz", std::exp2 (raw)}};
            case ParamUnit::cutoff:  return Json {{"hz", 440.0 * std::exp2 ((raw - 69.0) / 12.0)}};
            default: return Json();
        }
    }

    // Only a single explicit unit is accepted. Never guess whether a number
    // is in seconds or milliseconds, or silently write a different scale.
    inline bool parsePhysical (ParamUnit kind, const Json& input, double& raw)
    {
        if (! input.is_object() || input.size() != 1) return false;
        const auto entry = input.begin();
        if (! entry.value().is_number()) return false;
        const double v = entry.value().get<double>();
        if (! std::isfinite (v)) return false;
        const auto& unit = entry.key();
        if (kind == ParamUnit::envTime && (unit == "ms" || unit == "s") && v >= 0)
            raw = std::sqrt (std::sqrt (unit == "ms" ? v / 1000.0 : v));
        else if (kind == ParamUnit::master && unit == "db" && v >= -80)
            raw = (v + 80.0) * (v + 80.0);
        else if (kind == ParamUnit::rate && unit == "hz" && v > 0)
            raw = std::log2 (v);
        else if (kind == ParamUnit::cutoff && unit == "hz" && v > 0)
            raw = 69.0 + 12.0 * std::log2 (v / 440.0);
        else return false;
        return std::isfinite (raw);
    }
}
