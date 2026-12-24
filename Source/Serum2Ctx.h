#pragma once
#include "SerumTables.h"
#include "json/json.h"
#include <cstdarg>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

// The write path shared by the Serum 2 converter and its FX rack port.
//
// Mirrors serum2vital's Conversion: every write is clamped to the range Vital
// declares for the parameter and names Vital does not know are dropped; get()
// falls back to the factory default for keys that were never set.
//
// This lives in its own header because FxpVitalFx2.h needs it while
// Serum2Converter.h includes FxpVitalFx2.h -- keeping Ctx here breaks the cycle.

namespace serum2
{
    using json = nlohmann::json;

    struct Ctx
    {
        json settings = json::object();
        std::vector<std::string> notes;
        std::vector<std::string> dropped;
        std::vector<bool> lfoHzMode = std::vector<bool>(8, false);
        // Serum 2 has two serial warps. Only the selected slot may own
        // modulation of the oscillator's single distortion amount.
        struct WarpBinding { int slot = 0; float scale = 1.0f; };
        WarpBinding warp[3];
        std::vector<std::string> wavetableRefs = std::vector<std::string>(3);
        std::string sampleRef;
        json lfos = json::array();
        std::vector<std::string> macroNames = std::vector<std::string>(4);

        /// Where a Serum knob actually landed in this preset, when the landing
        /// spot is not a property of the knob but of how the preset is wired.
        ///
        /// Vital has one EQ with three bands (low shelf / peak / high shelf) and
        /// Serum has an arbitrary number of FXEQ modules, each with two bands
        /// that can each be any of eleven filter types.  Which Vital band a
        /// given Serum band occupies is therefore decided while the FX rack is
        /// converted - a peak grabs the middle band if it is free, otherwise it
        /// falls back to one of the shelves - and a modulation slot that names
        /// `FXEQ@2.kParamGain1` cannot be resolved from a static table.
        ///
        /// Keyed by serum_tables::s2DestKey(moduleType, moduleId, paramName);
        /// the value is a final Vital name with no "{n}" left to expand.  Every
        /// write is registered only when it actually happened, so a second EQ
        /// that could not claim a band leaves nothing here and its modulations
        /// keep being reported as unsupported rather than being aimed at the
        /// first EQ.
        std::map<std::string, std::string> destOverrides;

        void set(const std::string& name, float value)
        {
            fxp2vital::writeVitalSetting(settings, name, value, &dropped);
        }

        float get(const std::string& name) const
        {
            auto it = settings.find(name);
            if (it != settings.end() && it->is_number()) return it->get<float>();
            return serum_tables::vitalDefault(name.c_str());
        }

        void note(const std::string& text) { notes.push_back(text); }

        void notef(const char* fmt, ...)
        {
            char buf[512];
            va_list ap;
            va_start(ap, fmt);
            std::vsnprintf(buf, sizeof(buf), fmt, ap);
            va_end(ap);
            notes.push_back(buf);
        }
    };
}  // namespace serum2
