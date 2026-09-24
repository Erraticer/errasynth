#pragma once
#include "SerumTables.h"
#include "json/json.h"
#include <cstdarg>
#include <cstdio>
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
        std::vector<std::string> wavetableRefs = std::vector<std::string>(3);
        std::string sampleRef;
        json lfos = json::array();
        std::vector<std::string> macroNames = std::vector<std::string>(4);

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
