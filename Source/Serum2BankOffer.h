#pragma once
#include <juce_core/juce_core.h>
#include <cstdint>

namespace serum2
{
    // Transient estimate for a single browser action. Never written to a preset.
    struct BankOffer
    {
        juce::File file;
        juce::Time modified;
        uint64_t epoch = 0;
        uint64_t playback = 0;
        uint64_t encoded = 0;
        int oscillator = 0;
        int zones = 0;
        bool replacesNoise = false;

        bool sameCostAndLayer (const BankOffer& other) const
        {
            return playback == other.playback && encoded == other.encoded
                && oscillator == other.oscillator && zones == other.zones
                && replacesNoise == other.replacesNoise;
        }
    };
}
