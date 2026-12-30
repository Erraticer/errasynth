#pragma once

#include "json/json.h"
#include <cmath>

namespace erra_analysis
{
inline constexpr double phraseHeadroomDb = 2.0;

// Full-window sample magnitude before A/B gain. An overshoot alone
// cannot establish clipping further down the signal path.
inline nlohmann::json rawPhraseLevel (float peak)
{
    using Json = nlohmann::json;
    if (! std::isfinite (peak) || peak < 0) return nullptr;
    Json level {{"overFullScale", peak > 1.0f}, {"samplePeakDbFS", nullptr}};
    if (peak > 0)
    {
        const double db = 20.0 * std::log10 (static_cast<double> (peak));
        level["samplePeakDbFS"] = db;
        if (db > -phraseHeadroomDb)
            level["suggestedCutDb"] = std::ceil ((db + phraseHeadroomDb) * 10.0) / 10.0;
    }
    return level;
}
}
