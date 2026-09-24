#pragma once
// Phase 2b: Serum FX rack -> Vital effects.
// Faithful C++ port of serum2vital's `_effects_from_serum1` + the measured laws in
// fx_common.py (GPLv3, Ben Tesser).  Tables are generated into SerumTables.h.
//
// Not covered here: the filter type catalog (filter_map.py) - `apply_filter_target`
// sets vital's filter model/style/blend and remaps resonance; that stays as-is
// (filter_1 defaults to analog 12 dB) until it gets its own pass.

#include "FxpImporter.h"
#include "SerumTables.h"
#include "FxpVitalFilter.h"
#include "json/json.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <utility>
#include <string>
#include <vector>
#include <map>

namespace fxp2vital
{
namespace fx
{
    using json = nlohmann::json;
    using serum_tables::kVitalTempoNames;
    constexpr int kNumTempoNames = 13;

    // ---- shared helpers (mirrors of the serum2vital ones) ------------------
    inline float clamp01(float v) { return juce::jlimit(0.0f, 1.0f, v); }
    inline float hzToNote(float hz) { return 69.0f + 12.0f * std::log2(std::max(hz, 1e-6f) / 440.0f); }
    inline float log2Hz(float hz, float floorHz = 0.01f) { return std::log2(std::max(hz, floorHz)); }
    inline float logHz(float n, float lo, float hi) { return lo * std::pow(hi / lo, n); }
    inline float fxRateHz(float n) { return 20.0f * std::pow(n, 4.0f); }
    inline float delaySeconds(float n) { return (1.0f + 500.0f * std::pow(n, 4.0f)) / 1000.0f; }
    inline float delayOffset(float n) { return 0.5f + n; }
    inline float compMs(float n) { return std::max(0.1f, 1000.0f * n * n); }
    inline int   rateStep(float n) { return (int)std::lround(clamp01(n) * 228.0f); }

    inline int indexed(float value, const int* counts, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            const float scaled = value * (float)counts[i];
            const float r = std::round(scaled);
            if (std::abs(scaled - r) < 0.02f) return (int)r;
        }
        return -1;
    }

    inline int indexed1(float value, int count) { const int c[1] = { count }; return indexed(value, c, 1); }
    inline int indexed2(float value, int c0, int c1) { const int c[2] = { c0, c1 }; return indexed(value, c, 2); }

    // piecewise-linear interpolation / inverse over a generated curve table
    inline float interp(float x, const float (*pts)[2], int n)
    {
        if (n <= 0) return 0.0f;
        if (x <= pts[0][0]) return pts[0][1];
        for (int i = 0; i + 1 < n; ++i)
            if (x <= pts[i + 1][0])
                return pts[i][1] + (x - pts[i][0]) / (pts[i + 1][0] - pts[i][0]) * (pts[i + 1][1] - pts[i][1]);
        return pts[n - 1][1];
    }
    inline float interpInv(float y, const float (*pts)[2], int n)
    {
        if (n <= 0) return 0.0f;
        if (y <= pts[0][1]) return pts[0][0];
        for (int i = 0; i + 1 < n; ++i)
            if (y <= pts[i + 1][1])
                return pts[i + 1][1] > pts[i][1]
                     ? pts[i][0] + (y - pts[i][1]) / (pts[i + 1][1] - pts[i][1]) * (pts[i + 1][0] - pts[i][0])
                     : pts[i + 1][0];
        return pts[n - 1][0];
    }

    template <typename Row, size_t N>
    inline const Row* findRow(const Row (&rows)[N], const std::string& key)
    {
        for (size_t i = 0; i < N; ++i)
            if (key == rows[i].key) return &rows[i];
        return nullptr;
    }

    // ---- wet / mix laws ----------------------------------------------------
    inline float serumWetGain(float wet) { return std::pow(std::sin(0.5f * juce::MathConstants<float>::pi * clamp01(wet)), 2.0f); }
    inline float serumWetToVital(float wet, float scale = 1.0f)
    {
        const float gain = clamp01(scale * serumWetGain(wet));
        return 2.0f / juce::MathConstants<float>::pi * std::asin(gain);
    }

    inline int offsetToSync(float offset)
    {
        if (std::abs(offset - 1.5f) < 0.02f) return 2;                 // dotted
        if (std::abs(offset - 4.0f / 3.0f) < 0.02f) return 3;         // triplet
        return 1;                                                     // tempo
    }

    inline void fxRateSync(int step, int& sync, int& tempo)
    {
        sync = 1; tempo = 0;
        const size_t n = sizeof(serum_tables::kFxRateRuns) / sizeof(serum_tables::kFxRateRuns[0]);
        for (size_t i = 0; i < n; ++i)
            if (step >= serum_tables::kFxRateRuns[i].first)
            {
                sync = serum_tables::kFxRateRuns[i].mode;
                tempo = serum_tables::kFxRateRuns[i].index;
            }
    }

    inline void syncDelay(int tempoIndex, float multiplier, int& sync, int& tempo, int lo = 4, int hi = 12)
    {
        float bestErr = 1e30f;
        sync = 1; tempo = tempoIndex;
        for (int index = lo; index <= hi; ++index)
        {
            const int modes[3] = { 1, 2, 3 };
            const float mult[3] = { 1.0f, 1.5f, 2.0f / 3.0f };
            for (int k = 0; k < 3; ++k)
            {
                const float relative = std::pow(2.0f, (float)(tempoIndex - index)) * mult[k];
                const float err = std::abs(std::log(relative / std::max(multiplier, 1e-3f)));
                if (err < bestErr - 1e-9f) { bestErr = err; sync = modes[k]; tempo = index; }
            }
        }
    }

    inline void chorusLowpass(float hz, float& cutoff, float& spread)
    {
        const float lp = hzToNote(juce::jlimit(30.0f, 20000.0f, hz));
        const float hp = hzToNote(20.0f);
        cutoff = (lp + hp) / 2.0f;
        spread = clamp01((lp - hp) / 2.0f / 96.0f);
    }

    inline std::string delayDivisionText(int step)
    {
        const size_t n = sizeof(serum_tables::kDelaySyncRuns) / sizeof(serum_tables::kDelaySyncRuns[0]);
        for (size_t i = 0; i < n; ++i)
            if (step >= serum_tables::kDelaySyncRuns[i].lo && step <= serum_tables::kDelaySyncRuns[i].hi)
                return serum_tables::kDelaySyncRuns[i].text;
        return n ? serum_tables::kDelaySyncRuns[n - 1].text : std::string("1/4");
    }

    inline int divisionToTempo(const std::string& division)
    {
        const size_t n = sizeof(serum_tables::kVitalTempo) / sizeof(serum_tables::kVitalTempo[0]);
        for (size_t i = 0; i < n; ++i)
            if (division == serum_tables::kVitalTempo[i][0])
                return std::atoi(serum_tables::kVitalTempo[i][1]);
        return 8;
    }

    // ---- distortion --------------------------------------------------------
    inline std::string normaliseDistName(const std::string& name)
    {
        std::string key;
        for (char c : name)
            if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) key += c;
            else if (c >= 'A' && c <= 'Z') key += (char)(c - 'A' + 'a');
        if (!key.empty() && key[0] == 'k') key = key.substr(1);
        return key;
    }

    struct DistModeInfo { int type = 0; bool exact = false; };

    inline DistModeInfo distModeInfo(const std::string& name)
    {
        const std::string key = normaliseDistName(name);
        const size_t n = sizeof(serum_tables::kDistModes) / sizeof(serum_tables::kDistModes[0]);
        for (size_t i = 0; i < n; ++i)
            if (key == serum_tables::kDistModes[i].name)
                return { serum_tables::kDistModes[i].type, serum_tables::kDistModes[i].exact == 1 };
        return { 0, false };
    }

    inline float distSettings(const std::string& modeName, float knob, int& vitalType, bool& exact)
    {
        const std::string key = normaliseDistName(modeName);
        knob = clamp01(knob);
        const DistModeInfo info = distModeInfo(modeName);
        vitalType = info.type;
        exact = info.exact;

        if (const auto* row = findRow(serum_tables::kDistFoldDrive, key))
            return interp(knob, row->pts, row->n);
        if (key == "downsample") return -27.0f + 40.0f * knob;
        if (key == "bitcrush")   return -30.0f + 45.0f * knob;

        const auto* levelRow = findRow(serum_tables::kDistSerumLevel, key);
        if (levelRow == nullptr) levelRow = findRow(serum_tables::kDistSerumLevel, std::string("tube"));
        const float level = levelRow ? interp(knob, levelRow->pts, levelRow->n) : 0.0f;

        const std::string tkey = std::to_string(vitalType);
        const auto* vrow = findRow(serum_tables::kVitalDriveLevel, tkey);
        if (vrow == nullptr) vrow = findRow(serum_tables::kVitalDriveLevel, std::string("1"));
        const float drive = vrow ? interpInv(level, vrow->pts, vrow->n) : 0.0f;
        return juce::jlimit(-30.0f, 30.0f, drive);
    }

    // ---- compressor --------------------------------------------------------
    inline float compThresholdDb(float knob)
    {
        knob = clamp01(knob);
        const int n = (int)(sizeof(serum_tables::kCompThresholdTable) / sizeof(serum_tables::kCompThresholdTable[0]));
        for (int i = 0; i + 1 < n; ++i)
        {
            const float x1 = serum_tables::kCompThresholdTable[i + 1][0];
            if (knob <= x1)
            {
                const float x0 = serum_tables::kCompThresholdTable[i][0];
                const float y0 = serum_tables::kCompThresholdTable[i][1];
                const float y1 = serum_tables::kCompThresholdTable[i + 1][1];
                const float t = x1 > x0 ? (knob - x0) / (x1 - x0) : 0.0f;
                return y0 + t * (y1 - y0);
            }
        }
        return -120.0f;
    }
    inline float compTimeToVital(float ms, bool attack)
    {
        const float base = attack ? 1.4f : 28.0f;
        return clamp01((std::log(std::max(ms, 0.05f) / base) + 4.0f) / 8.0f);
    }
    inline float compMakeupDb(float knob) { return 20.0f * std::log10(1.0f + 31.0f * clamp01(knob) * clamp01(knob)); }

    inline float mbRatioScale(float ratio) { return clamp01(ratio / 0.75f); }
    inline float mbBandTrimDb(const std::string& band)
    {
        if (band == "low") return -1.5f;      // fx_common.MB_BAND_TRIM_DB
        if (band == "band") return -3.5f;
        return 1.5f;                          // "high"
    }
    inline float mbThresholdGainDb(float thresholdDb, float ratio)
    {
        const float scale = mbRatioScale(ratio);
        return std::max(-22.0f, scale * serum_tables::kMB_THRESHOLD_GAIN_SLOPE
                                 * std::min(0.0f, thresholdDb - serum_tables::kMB_REFERENCE_THRESHOLD_DB));
    }
    inline float mbBandGainDb(float percent)
    {
        return juce::jlimit(-12.0f, 10.0f, 33.0f * std::log10(std::max(percent, 5.0f) / 100.0f));
    }
    struct MbBand { float upperThreshold, lowerThreshold, upperRatio, lowerRatio, gain; };
    inline MbBand mbBandSettings(float thresholdDb, float ratio, const std::string& band)
    {
        const float scale = mbRatioScale(ratio);
        const float upper = juce::jlimit(-80.0f, 0.0f, thresholdDb + serum_tables::kMB_UPPER_OFFSET_DB);
        const float gain = scale * mbBandTrimDb(band) + (1.0f - scale) * serum_tables::kMB_UNITY_GAIN_DB
                         + mbThresholdGainDb(thresholdDb, ratio);
        return { upper, std::max(-80.0f, upper - serum_tables::kMB_LOWER_GAP_DB),
                 clamp01(ratio), serum_tables::kMB_LOWER_RATIO * scale, gain };
    }

    // ---- EQ ---------------------------------------------------------------
    inline float eqResonance(float q, const std::string& kind)
    {
        const int np = (int)(sizeof(serum_tables::kEQ_PEAK_RESONANCE) / sizeof(serum_tables::kEQ_PEAK_RESONANCE[0]));
        const int na = (int)(sizeof(serum_tables::kEQ_PASS_RESONANCE) / sizeof(serum_tables::kEQ_PASS_RESONANCE[0]));
        if (kind == "peak") return clamp01(interp(q, serum_tables::kEQ_PEAK_RESONANCE, np));
        if (kind == "pass") return clamp01(interp(q, serum_tables::kEQ_PASS_RESONANCE, na));
        return 0.0f;
    }

    // ---- reverb -----------------------------------------------------------
    inline float serum1ReverbRt60(float size, float decaySeconds)
    {
        const int nf = (int)(sizeof(serum_tables::kSERUM1_REVERB_FLOOR) / sizeof(serum_tables::kSERUM1_REVERB_FLOOR[0]));
        const float floorRt = interp(clamp01(size), serum_tables::kSERUM1_REVERB_FLOOR, nf);
        if (decaySeconds >= 12.4f) return serum_tables::kREVERB_MAX_RT60;
        return std::min(serum_tables::kREVERB_MAX_RT60,
                        std::max(floorRt, 2000.0f / std::pow(12.5f - decaySeconds, 3.0f)));
    }
    inline float vitalDecayForRt60(float rt60, float size)
    {
        const int nv = (int)(sizeof(serum_tables::kVITAL_REVERB_SIZE_FACTOR) / sizeof(serum_tables::kVITAL_REVERB_SIZE_FACTOR[0]));
        const float seconds = std::max(0.05f, rt60) / (1.45f * interp(clamp01(size), serum_tables::kVITAL_REVERB_SIZE_FACTOR, nv));
        return juce::jlimit(-6.0f, 6.0f, std::log2(seconds));
    }
    inline void reverbTone(float hicut, float locut, float& preHigh, float& preLow)
    {
        preHigh = 128.0f - 35.0f * clamp01(hicut);
        preLow = 30.0f + 60.0f * clamp01(locut);
    }

    // ---- effect order ------------------------------------------------------
    inline std::string serumToVitalEffect(const std::string& name)
    {
        const size_t n = sizeof(serum_tables::kSerumToVitalEffect) / sizeof(serum_tables::kSerumToVitalEffect[0]);
        for (size_t i = 0; i < n; ++i)
            if (name == serum_tables::kSerumToVitalEffect[i][0])
                return serum_tables::kSerumToVitalEffect[i][1];
        return name;
    }
    inline int vitalEffectIndex(const std::string& name)
    {
        for (int i = 0; i < serum_tables::kNumVitalEffects; ++i)
            if (name == serum_tables::kVitalEffects[i]) return i;
        return -1;
    }
    inline std::vector<std::string> vitalChainFromRack(const std::vector<std::string>& rack)
    {
        std::vector<std::string> chain;
        for (const auto& name : rack)
        {
            const std::string vital = serumToVitalEffect(name);
            if (vitalEffectIndex(vital) >= 0 &&
                std::find(chain.begin(), chain.end(), vital) == chain.end())
                chain.push_back(vital);
        }
        for (int i = 0; i < serum_tables::kNumVitalEffects; ++i)
            if (std::find(chain.begin(), chain.end(), std::string(serum_tables::kVitalEffects[i])) == chain.end())
                chain.push_back(serum_tables::kVitalEffects[i]);
        return chain;
    }
    // utils::encodeOrderToFloat: factorial-number-system code
    inline float encodeEffectOrder(const std::vector<std::string>& order)
    {
        std::vector<int> indices;
        for (const auto& n : order) indices.push_back(vitalEffectIndex(n));
        float code = 0.0f;
        for (size_t i = 1; i < indices.size(); ++i)
        {
            int lower = 0;
            for (size_t j = 0; j < i; ++j)
                if (indices[i] < indices[j]) ++lower;
            code = code * (float)(i + 1) + (float)lower;
        }
        return code;
    }

    // Serum rack module order, from serum1.FX_ORDER_NAMES
    inline const char* const* fxOrderNames(int& count)
    {
        static const char* const names[] = { "distortion", "flanger", "phaser", "chorus", "delay",
                                            "compressor", "reverb", "eq", "filter", "hyper" };
        count = 10;
        return names;
    }

    // ---- context -----------------------------------------------------------
    struct Ctx
    {
        json& settings;
        const std::map<int, float>& P;
        bool chorusBusy = false;
        // names Vital does not know about (the write is skipped, as in the reference)
        std::vector<std::string>* dropped = nullptr;

        void set(const std::string& k, float v) { writeVitalSetting(settings, k, v, dropped); }
        /// like the reference's Conversion.get: the stored value, else Vital's default
        float get(const std::string& k) const
        {
            auto it = settings.find(k);
            return it != settings.end() ? it->get<float>() : serum_tables::vitalDefault(k.c_str());
        }
    };

    // local copies of the named-parameter accessors (this header is included
    // before FxpVitalConverter's own helpers exist)
    inline float r(const std::map<int, float>& P, const char* name)
    {
        const int i = serum_tables::paramIndex(name);
        if (i < 0) return 0.0f;
        auto it = P.find(i);
        return it == P.end() ? serum::normalisedDefault(i) : it->second;
    }
    inline float d(const std::map<int, float>& P, const char* name)
    {
        const int i = serum_tables::paramIndex(name);
        if (i < 0) return 0.0f;
        const auto& pr = serum_tables::kParamRanges[i];
        return pr.lo + (pr.hi - pr.lo) * r(P, name);
    }

    inline void fxRate(Ctx& c, const std::string& prefix, bool synced, float rate)
    {
        if (synced)
        {
            int sync = 1, tempo = 0;
            fxRateSync(rateStep(rate), sync, tempo);
            c.set(prefix + "_sync", (float)sync);
            c.set(prefix + "_tempo", (float)juce::jlimit(0, 10, tempo));
        }
        else
        {
            c.set(prefix + "_sync", 0.0f);   // SYNC_SECONDS
            c.set(prefix + "_frequency", log2Hz(fxRateHz(rate), std::pow(2.0f, -6.0f)));
        }
    }

    // ---- the port of mapping._effects_from_serum1 --------------------------
    inline void hyperToChorus(Ctx& c, float wet, float rateHz, float detune, int voices,
                              float dimSize, float dimMix)
    {
        if (c.chorusBusy)
        {
            c.set("flanger_on", 1.0f);
            c.set("flanger_dry_wet", wet * 0.5f);
            c.set("flanger_sync", 0.0f);
            c.set("flanger_frequency", log2Hz(rateHz, 0.01f));
            c.set("flanger_mod_depth", detune * 0.5f);
            c.set("flanger_feedback", 0.0f);
            return;
        }
        c.set("chorus_on", 1.0f);
        c.set("chorus_sync", 0.0f);
        if (voices <= 0)
        {
            c.set("chorus_voices", 1.0f);
            c.set("chorus_mod_depth", 0.05f);
            c.set("chorus_frequency", std::log2(0.3f));
            c.set("chorus_dry_wet", std::min(1.0f, serum_tables::kDIMENSION_WET_SCALE * dimMix));
        }
        else
        {
            c.set("chorus_voices", (float)std::max(1, std::min(3, (voices + 1) / 2)));
            c.set("chorus_frequency", log2Hz(rateHz, 0.01f));
            c.set("chorus_mod_depth", clamp01(detune));
            c.set("chorus_dry_wet", std::min(1.0f, serum_tables::kHYPER_WET_SCALE * wet
                                                   + serum_tables::kDIMENSION_WET_SCALE * dimMix));
        }
        c.set("chorus_delay_1", std::log2(0.001f + 0.019f * clamp01(dimSize)));
        c.set("chorus_delay_2", std::log2(0.002f + 0.019f * clamp01(dimSize)));
        c.set("chorus_feedback", 0.0f);
    }

    inline void applyEffects(Ctx& c, const serum::Preset& sp)
    {
        const auto& P = c.P;

        // --- reverb ---
        if (r(P, "Rev Enable") > 0.5f)
        {
            c.set("reverb_on", 1.0f);
            c.set("reverb_dry_wet", serumWetToVital(d(P, "Verb Wet") / 100.0f, serum_tables::kREVERB_WET_SCALE));
            const float size = d(P, "VerbSize") / 100.0f;
            c.set("reverb_size", size);
            const float rt60 = serum1ReverbRt60(size, d(P, "VerbDecay"));
            c.set("reverb_decay_time", vitalDecayForRt60(rt60, size));
            float preHigh = 0.0f, preLow = 0.0f;
            reverbTone(d(P, "VerbHiCt") / 100.0f, d(P, "VerbLoCt") / 100.0f, preHigh, preLow);
            c.set("reverb_pre_high_cutoff", preHigh);
            c.set("reverb_pre_low_cutoff", preLow);
            c.set("reverb_high_shelf_gain", 0.0f);
            c.set("reverb_chorus_amount", d(P, "VerbSpinDepth") / 100.0f);
            c.set("reverb_chorus_frequency", log2Hz(fxRateHz(r(P, "VerbSpinRate")), std::pow(2.0f, -8.0f)));
        }

        // --- delay ---
        if (r(P, "Dly Enable") > 0.5f)
        {
            c.set("delay_on", 1.0f);
            c.set("delay_feedback", d(P, "Dly_Feed") / 100.0f);
            const int modeIndex = indexed1(r(P, "Dly_Mode"), 2);
            const std::string mode = serum_tables::kDelayModeNames[juce::jlimit(0, 2, std::max(modeIndex, 0))];
            const bool linked = r(P, "Dly_Link") > 0.5f;
            float wetScale = 1.0f;
            if (mode == "Ping-Pong") { c.set("delay_style", 2.0f); wetScale = 0.707f; }
            else if (mode == "Tap->Delay") c.set("delay_style", 0.0f);
            else c.set("delay_style", linked ? 0.0f : 1.0f);
            c.set("delay_dry_wet", serumWetToVital(d(P, "Dly_Wet") / 100.0f, wetScale));

            const bool synced = r(P, "Dly_BPM_Sync") > 0.5f;
            const char* sides[2][3] = { { "Dly_TimL", "Dly_Off L", "" }, { "Dly_TimR", "Dly_Off R", "aux_" } };
            for (int s = 0; s < 2; ++s)
            {
                const char* timeParam = linked ? "Dly_TimL" : sides[s][0];
                const char* offParam = linked ? "Dly_Off L" : sides[s][1];
                // the key is the channel slot ("" / "aux_") regardless of linking:
                // Serum stores both sides' time even when they are linked
                const std::string key = sides[s][2];
                const std::string pfx = std::string("delay_") + key;
                const float time = r(P, timeParam);
                const float multiplier = delayOffset(r(P, offParam));
                if (synced)
                {
                    const int tempoIndex = divisionToTempo(delayDivisionText(rateStep(time)));
                    int sync = 1, tempo = tempoIndex;
                    syncDelay(tempoIndex, multiplier, sync, tempo);
                    c.set(pfx + "sync", (float)sync);
                    c.set(pfx + "tempo", (float)tempo);
                }
                else
                {
                    const float seconds = juce::jlimit(0.001f, 4.0f, delaySeconds(time) * multiplier);
                    c.set(pfx + "sync", 0.0f);
                    c.set(pfx + "frequency", std::log2(1.0f / seconds));
                }
            }
            c.set("delay_filter_cutoff", hzToNote(logHz(r(P, "Dly_Freq"), 40.0f, 18000.0f)));
            c.set("delay_filter_spread", (d(P, "Dly_BW") - 0.8f) / 7.4f);
        }

        // --- chorus ---
        if (r(P, "Cho Enable") > 0.5f)
        {
            c.set("chorus_on", 1.0f);
            c.chorusBusy = true;
            c.set("chorus_dry_wet", serumWetToVital(d(P, "Cho_Wet") / 100.0f));
            c.set("chorus_feedback", 0.95f * r(P, "Cho_Feed"));
            c.set("chorus_mod_depth", std::pow(r(P, "Cho_Dep"), 2.0f));
            c.set("chorus_voices", 2.0f);
            c.set("chorus_delay_1", std::log2(std::max(0.001f, 0.02f * std::pow(r(P, "Cho_Dly"), 2.0f))));
            c.set("chorus_delay_2", std::log2(std::max(0.001f, 0.02f * std::pow(r(P, "Cho_Dly2"), 2.0f))));
            float cutoff = 0.0f, spread = 0.0f;
            chorusLowpass(logHz(r(P, "Cho_Filt"), 50.0f, 20000.0f), cutoff, spread);
            c.set("chorus_cutoff", cutoff);
            c.set("chorus_spread", spread);
            fxRate(c, "chorus", r(P, "Cho_BPM_Sync") > 0.5f, r(P, "Cho_Rate"));
        }

        // --- distortion ---
        if (r(P, "Dist Enable") > 0.5f)
        {
            c.set("distortion_on", 1.0f);
            c.set("distortion_mix", serumWetGain(d(P, "Dist_Wet") / 100.0f));
            const int modeIndex = indexed2(r(P, "Dist_Mode"), 15, 12);
            const std::string mode = (modeIndex >= 0 && modeIndex < 16)
                                   ? serum_tables::kDistModeNames[modeIndex] : std::string("Tube");
            int vitalType = 0; bool exact = false;
            const float driveDb = distSettings(mode, r(P, "Dist_Drv"), vitalType, exact);
            c.set("distortion_drive", driveDb);
            c.set("distortion_type", (float)vitalType);
            const int prePost = juce::jmax(0, indexed1(r(P, "Dist_PrePost"), 2));
            c.set("distortion_filter_order", (float)prePost);
            if (prePost)
            {
                c.set("distortion_filter_cutoff", hzToNote(logHz(r(P, "Dist_Freq"), 8.0f, 13290.0f)));
                c.set("distortion_filter_resonance", r(P, "Dist_BW"));
                c.set("distortion_filter_blend", 2.0f * r(P, "Dist_L/B/H"));
            }
        }

        // --- phaser ---
        if (r(P, "Phs Enable") > 0.5f)
        {
            c.set("phaser_on", 1.0f);
            c.set("phaser_dry_wet", serumWetGain(d(P, "Phs_Wet") / 100.0f));
            c.set("phaser_feedback", d(P, "Phs_Feed") / 100.0f);
            c.set("phaser_center", hzToNote(logHz(r(P, "Phs_Frq"), 20.0f, 18000.0f)));
            c.set("phaser_mod_depth", 48.0f * d(P, "Phs_Dpth") / 100.0f);
            c.set("phaser_phase_offset", serum_tables::kPHASER_OFFSET_PER_180 * d(P, "Phs_Stereo") / 180.0f);
            fxRate(c, "phaser", r(P, "Phs_BPM_Sync") > 0.5f, r(P, "Phs_Rate"));
        }

        // --- flanger ---
        if (r(P, "Flg Enable") > 0.5f)
        {
            c.set("flanger_on", 1.0f);
            c.set("flanger_dry_wet", 0.5f * serumWetGain(d(P, "Flg_Wet") / 100.0f));
            c.set("flanger_feedback", 2.0f * d(P, "Flg_Feed") / 100.0f - 1.0f);
            c.set("flanger_mod_depth", d(P, "Flg_Dep") / 100.0f);
            c.set("flanger_center", serum_tables::kFLANGER_CENTER_NOTE);
            c.set("flanger_phase_offset", serum_tables::kFLANGER_OFFSET_PER_180 * d(P, "Flg_Stereo") / 180.0f);
            fxRate(c, "flanger", r(P, "Flg_BPM_Sync") > 0.5f, r(P, "Flg_Rate"));
        }

        // --- compressor ---
        if (r(P, "Comp Enable") > 0.5f)
        {
            c.set("compressor_on", 1.0f);
            c.set("compressor_mix", d(P, "Comp_Wet") / 100.0f);
            c.set("compressor_attack", compTimeToVital(compMs(r(P, "Cmp_Att")), true));
            c.set("compressor_release", compTimeToVital(compMs(r(P, "Cmp_Rel")), false));
            float threshold = compThresholdDb(r(P, "Cmp_Thr"));
            const float ratio = r(P, "Cmp_Rat");
            const float makeup = compMakeupDb(r(P, "CmpGain"));
            const bool multiband = r(P, "CmpMBnd") > 0.5f;
            c.set("compressor_enabled_bands", multiband ? 0.0f : 3.0f);
            if (multiband)
            {
                const char* bands[3] = { "low", "band", "high" };
                const char* knobs[3] = { "CompMB L", "CompMB M", "CompMB H" };
                for (int b = 0; b < 3; ++b)
                {
                    const MbBand v = mbBandSettings(threshold, ratio, bands[b]);
                    const std::string bp = std::string("compressor_") + bands[b];
                    c.set(bp + "_upper_threshold", v.upperThreshold);
                    c.set(bp + "_lower_threshold", v.lowerThreshold);
                    c.set(bp + "_upper_ratio", v.upperRatio);
                    c.set(bp + "_lower_ratio", v.lowerRatio);
                    const float gain = makeup + v.gain + mbBandGainDb(d(P, knobs[b]));
                    c.set(bp + "_gain", juce::jlimit(-30.0f, 30.0f, gain));
                }
            }
            else
            {
                threshold += serum_tables::kCOMP_THRESHOLD_OFFSET_DB;
                const char* bands[3] = { "low", "band", "high" };
                for (int b = 0; b < 3; ++b)
                {
                    const std::string bp = std::string("compressor_") + bands[b];
                    c.set(bp + "_upper_threshold", juce::jlimit(-80.0f, 0.0f, threshold));
                    c.set(bp + "_upper_ratio", clamp01(ratio));
                    c.set(bp + "_lower_threshold", -80.0f);
                    c.set(bp + "_lower_ratio", 0.0f);
                    c.set(bp + "_gain", juce::jlimit(-30.0f, 30.0f, makeup));
                }
            }
        }

        // --- EQ ---
        if (r(P, "EQ Enable") > 0.5f)
        {
            c.set("eq_on", 1.0f);
            const int lowType = juce::jmax(0, indexed1(r(P, "EQ TypL"), 2));
            const int highType = juce::jmax(0, indexed1(r(P, "EQ TypH"), 2));
            const float lowNote = hzToNote(logHz(r(P, "EQ FrqL"), 22.0f, 20000.0f));
            const float highNote = hzToNote(logHz(r(P, "EQ FrqH"), 22.0f, 20000.0f));
            const float lowQ = d(P, "EQ Q L") / 100.0f;
            const float highQ = d(P, "EQ Q H") / 100.0f;
            const float shift = serum_tables::kEQ_SHELF_SHIFT_SEMITONES;
            if (lowType == 1)
            {
                c.set("eq_band_cutoff", lowNote);
                c.set("eq_band_gain", d(P, "EQ VolL"));
                c.set("eq_band_resonance", eqResonance(lowQ, "peak"));
            }
            else
            {
                c.set("eq_low_mode", lowType == 2 ? 1.0f : 0.0f);
                c.set("eq_low_cutoff", lowType == 2 ? lowNote : lowNote + shift);
                c.set("eq_low_gain", d(P, "EQ VolL"));
                c.set("eq_low_resonance", eqResonance(lowQ, lowType == 2 ? "pass" : "shelf"));
            }
            if (highType == 1)
            {
                if (lowType == 1)
                {
                    c.set("eq_high_mode", 0.0f);
                    c.set("eq_high_cutoff", highNote + shift);
                    c.set("eq_high_gain", d(P, "EQ VolH"));
                    c.set("eq_high_resonance", 0.0f);
                }
                else
                {
                    c.set("eq_band_cutoff", highNote);
                    c.set("eq_band_gain", d(P, "EQ VolH"));
                    c.set("eq_band_resonance", eqResonance(highQ, "peak"));
                }
            }
            else
            {
                c.set("eq_high_mode", highType == 2 ? 1.0f : 0.0f);
                c.set("eq_high_cutoff", highType == 2 ? highNote : highNote + shift);
                c.set("eq_high_gain", d(P, "EQ VolH"));
                c.set("eq_high_resonance", eqResonance(highQ, highType == 2 ? "pass" : "shelf"));
            }
        }

        // --- FX filter ---
        if (r(P, "FX Fil Enable") > 0.5f)
        {
            c.set("filter_fx_on", 1.0f);
            const float cutoff = hzToNote(8.0f * std::pow(22050.0f / 8.0f, r(P, "FX Fil Freq")));
            c.set("filter_fx_cutoff", cutoff);
            c.set("filter_fx_resonance", d(P, "FX Fil Reso") / 100.0f);
            c.set("filter_fx_drive", 20.0f * d(P, "FX Fil Drive") / 100.0f);
            c.set("filter_fx_mix", d(P, "FX Fil Wet") / 100.0f);
            const int idx = flt::serumFilterIndex(r(P, "FX Fil Type"));
            if (idx >= 0) flt::applyFilterTarget(c, "filter_fx", idx, r(P, "FX Fil Var"), cutoff);
        }

        // --- Hyper / Dimension ---
        if (r(P, "Hyp Enable") > 0.5f)
        {
            int n = 0;
            const int hv = indexed1(r(P, "Hyp_Unison"), 7);
            (void)n;
            hyperToChorus(c, r(P, "Hyp_Wet"), fxRateHz(r(P, "Hyp_Rate")), r(P, "Hyp_Detune"),
                          hv >= 0 ? hv : 4, r(P, "HypDim_Size"), r(P, "HypDim_Mix"));
        }

        // --- effect chain order ---
        if (!sp.fxOrder.empty())
        {
            int count = 0;
            const char* const* names = fxOrderNames(count);
            std::vector<std::pair<int, std::string>> pairs;
            for (int i = 0; i < count && i < (int)sp.fxOrder.size(); ++i)
                pairs.push_back({ sp.fxOrder[i], names[i] });
            std::stable_sort(pairs.begin(), pairs.end(),
                             [](const auto& a, const auto& b) { return a.first < b.first; });
            std::vector<std::string> rack;
            for (const auto& p : pairs) rack.push_back(p.second);
            c.set("effect_chain_order", encodeEffectOrder(vitalChainFromRack(rack)));
        }
    }

}  // namespace fx
}  // namespace fxp2vital

