#pragma once
#include "Serum2Importer.h"
#include "Serum2Ctx.h"
#include "SerumTables.h"
#include "FxpVitalFx.h"          // the fx primitives both Serum paths share
#include "json/json.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <string>
#include <vector>

// Serum 2's effect racks -> Vital's effects.  C++ port of serum2_fx.py
// (GPLv3, Ben Tesser).
//
// Serum 2 stores three racks (`FXRack0` is the main chain, 1 and 2 are FX
// buses) as ordered lists of modules:
//
//     {"type": 5, "FXComp": {"plainParams": {...}}, "kUIParamMixOrGain": 0.0}
//
// `plainParams` is either the string "default" or only the parameters that
// differ from the module defaults, so the generated S2 FX default table is
// load-bearing.  Units are the ones Serum displays (Hz, ms, %, dB, seconds);
// a few knob-position parameters (compressor threshold, filter cutoff,
// distortion cutoff) use the laws measured on Serum 1 -- see FxpVitalFx.h.
//
// Vital owns exactly one instance of each effect, so the first module of a
// kind wins and later ones are reported as a resource conflict.

namespace serum2
{
    namespace s2fx
    {
        using namespace fxp2vital::fx;

        // ---- small units the Serum 2 path needs on top of fx_common -------

        /// Serum's ratio (1:1 .. Limit) -> Vital's 0..1 (1 - 1/r).
        inline float serumRatioToVital(float ratio)
        {
            if (ratio >= 1e5f) return 1.0f;
            return clamp01(1.0f - 1.0f / std::max(ratio, 1.0f));
        }

        /// Serum 2's stored delay seconds -> Vital tempo index (measured ladder).
        inline int delaySecondsToTempoIndex(float seconds, int lo = 4, int hi = 12)
        {
            for (int i = 0; i < serum_tables::kNumS2DelayBounds; ++i)
                if (seconds < serum_tables::kS2DelayBounds[i].bound)
                    return std::max(lo, std::min(hi, serum_tables::kS2DelayBounds[i].index));
            return std::max(lo, std::min(hi, 4));      // 4 bars and beyond
        }

        /// Serum's reverb WIDTH (percent) -> Vital's reverb_stereo_width.
        ///
        /// The manual is explicit that this control runs from collapsed to
        /// maximum: "WIDTH - Expand or collapse the stereo width of the reverb.
        /// 100% means maximum width."  Vital's control spans the same idea, 0 for
        /// mono up to kMaxWidth for wider than the network reaches on its own, so
        /// the two endpoints are what line up.  That puts Serum's maximum at 2.0.
        /// Mapping 100% onto 1.0 instead - the reverb's natural field - would
        /// treat the top of Serum's range as the middle of Vital's and leave every
        /// preset narrower than it asked for.
        constexpr float kSerumReverbWidthMax = 100.0f;
        constexpr float kVitalReverbWidthMax = 2.0f;

        inline float serumReverbWidthToVital(float percent)
        {
            float value = percent * (kVitalReverbWidthMax / kSerumReverbWidthMax);
            return std::max(0.0f, std::min(kVitalReverbWidthMax, value));
        }

        // ---- one rack entry, with defaults filled in ------------------------

        struct Module
        {
            json entry = json::object();
            int position = 0;
            std::string name;            // "FXDelay", ... (the dict key inside the entry)
            json params = json::object();   // plainParams when it is a map

            float get(const char* key, float fallback = 0.0f) const
            {
                auto it = params.find(key);
                if (it != params.end() && it->is_number()) return it->get<float>();
                float d = 0.0f;
                if (serum_tables::s2FxDefaultNum(name.c_str(), key, d)) return d;
                return fallback;
            }

            std::string text(const char* key) const
            {
                auto it = params.find(key);
                if (it != params.end() && it->is_string()) return it->get<std::string>();
                return serum_tables::s2FxDefaultText(name.c_str(), key);
            }

            bool has(const char* key) const { return params.count(key) != 0; }

            bool enabled() const { return get("kParamEnable", 1.0f) > 0.5f; }

            // "FXDelay" -> "Delay"
            std::string shortName() const
            {
                return name.size() > 2 && name.compare(0, 2, "FX") == 0 ? name.substr(2) : name;
            }
        };

        inline std::vector<Module> rackModules(const Patch& patch, int rack)
        {
            std::vector<Module> out;
            const json m = patch.module("FXRack" + std::to_string(rack));
            auto it = m.find("FX");
            if (it == m.end() || !it->is_array()) return out;

            int position = 0;
            for (const auto& entry : *it)
            {
                if (!entry.is_object()) continue;
                Module mod;
                mod.entry = entry;
                mod.position = position++;

                // the module body lives under its FX* key
                for (auto kit = entry.begin(); kit != entry.end(); ++kit)
                {
                    if (kit.key().compare(0, 2, "FX") == 0 && kit->is_object())
                    {
                        mod.name = kit.key();
                        auto pit = kit->find("plainParams");
                        if (pit != kit->end() && pit->is_object()) mod.params = *pit;
                        break;
                    }
                }
                if (mod.name.empty())
                {
                    auto t = entry.find("type");
                    if (t != entry.end() && t->is_number())
                        mod.name = "FXType" + std::to_string(t->get<int>());
                }
                out.push_back(mod);
            }
            return out;
        }

        /// Serum's Hyper/Dimension as Vital's chorus (or flanger when the chorus
        /// is taken).  Own port: fx_common's version takes the Serum 1 Ctx and
        /// does not report which effect it landed on.  Returns the effect name.
        inline std::string hyperToChorus2(serum2::Ctx& c, float wet, float rateHz,
                                          float detune, int voices, bool retrig,
                                          float dimSize, float dimMix, bool chorusBusy)
        {
            if (retrig)
                c.note("unsupported: Hyper retrig (Vital's chorus LFO cannot restart per note)");

            if (chorusBusy)
            {
                c.set("flanger_on", 1.0f);
                c.set("flanger_dry_wet", wet * 0.5f);
                c.set("flanger_sync", 0.0f);          // SYNC_FREE
                c.set("flanger_frequency", log2Hz(rateHz, 0.01f));
                c.set("flanger_mod_depth", detune * 0.5f);
                c.set("flanger_feedback", 0.0f);
                c.note("resource-conflict: chorus already used, Hyper/Dimension routed to Vital's flanger");
                c.note("approximation: Hyper placed in the flanger (wet halved, detune halved, no feedback)");
                return "flanger";
            }

            c.set("chorus_on", 1.0f);
            c.set("chorus_sync", 0.0f);               // SYNC_FREE
            if (voices <= 0)
            {
                // Dimension only: a static micro-delay widener with a slow wobble.
                c.set("chorus_voices", 1.0f);
                c.set("chorus_mod_depth", 0.05f);
                c.set("chorus_frequency", std::log2(0.3f));
                c.set("chorus_dry_wet", std::min(1.0f, serum_tables::kDIMENSION_WET_SCALE * dimMix));
                c.note("approximation: Dimension expander mapped onto a one-pair chorus with 0.3 Hz / 5 % wobble");
            }
            else
            {
                const int pairs = std::max(1, std::min(3, (voices + 1) / 2));
                c.set("chorus_voices", (float)pairs);
                c.set("chorus_frequency", log2Hz(rateHz, 0.01f));
                c.set("chorus_mod_depth", clamp01(detune));
                c.set("chorus_dry_wet", std::min(1.0f, serum_tables::kHYPER_WET_SCALE * wet
                                                       + serum_tables::kDIMENSION_WET_SCALE * dimMix));
                c.notef("approximation: Hyper (%d voices, %.2f Hz) mapped onto Vital's chorus "
                        "with %d voice pairs", voices, rateHz, pairs);
            }
            c.set("chorus_delay_1", std::log2(0.001f + 0.019f * clamp01(dimSize)));
            c.set("chorus_delay_2", std::log2(0.002f + 0.019f * clamp01(dimSize)));
            c.set("chorus_feedback", 0.0f);
            if (dimMix > 0.0f)
                c.note("approximation: Dimension size/mix folded into the chorus base delays and wet amount");
            return "chorus";
        }

        // ---- which Vital effects are already taken --------------------------

        struct RackState
        {
            serum2::Ctx& conv;
            std::map<std::string, std::string> used;
            std::map<std::string, std::string> eqBands;
            std::vector<std::string> chain;

            explicit RackState(serum2::Ctx& c) : conv(c) {}

            bool claim(const std::string& vital, const Module& m)
            {
                auto it = used.find(vital);
                if (it != used.end())
                {
                    conv.note("resource-conflict: second " + m.shortName() +
                              " module (rack slot " + std::to_string(m.position + 1) +
                              ") dropped, Vital's " + vital + " already holds " + it->second);
                    return false;
                }
                used[vital] = m.shortName();
                chain.push_back(vital);
                return true;
            }

            bool claimBand(const std::string& band, const std::string& label)
            {
                auto it = eqBands.find(band);
                if (it != eqBands.end())
                {
                    conv.note("resource-conflict: " + label + " dropped, Vital's EQ " + band +
                              " band already holds " + it->second);
                    return false;
                }
                eqBands[band] = label;
                if (used.find("eq") == used.end())
                {
                    used["eq"] = label;
                    chain.push_back("eq");
                }
                return true;
            }
        };

        inline void levelOutNote(serum2::Ctx& c, const Module& m)
        {
            if (m.has("kParamLevelOut") && std::abs(m.get("kParamLevelOut") - 0.5f) > 0.02f)
                c.note("unsupported: " + m.shortName() +
                       " output LEVEL dropped (Vital effects have no output trim)");
        }

        // ---- Serum 2 reverb RT60 laws ---------------------------------------

        inline float reverbRt60(const std::string& kind, float size, float delay)
        {
            using namespace serum_tables;
            if (kind == "kPlate")   return interp(size, kS2PlateRt60, 7);
            if (kind == "kVintage") return interp(size, kS2VintageRt60, 5);
            if (kind == "kAbyss")
            {
                // pick the SIZE row, then read it at DECAY
                float rowSize = kS2AbyssGrid[0].size;
                float best = std::abs(size - rowSize);
                for (int i = 1; i < kNumS2AbyssRows; ++i)
                {
                    const float d = std::abs(size - kS2AbyssGrid[i].size);
                    if (d < best) { best = d; rowSize = kS2AbyssGrid[i].size; }
                }
                for (int i = 0; i < kNumS2AbyssRows; ++i)
                    if (kS2AbyssGrid[i].size == rowSize)
                        return interp(delay, kS2AbyssGrid[i].pts, kS2AbyssGrid[i].n);
                return 0.0f;
            }
            // Hall, and Space (which could not be rendered): floor by SIZE,
            // then the DECAY knob grows exponentially.
            const float grown = 3.0f * std::exp((delay - 30.0f) / 35.0f);
            return std::min(kReverbMaxRt60, std::max(interp(size, kS2HallFloor, 4), grown));
        }

        inline float vitalDecayForRt60(float rt60, float size)
        {
            // kVITAL_REVERB_SIZE_FACTOR holds 6 rows; the count matters
            const float factor = interp(clamp01(size), serum_tables::kVITAL_REVERB_SIZE_FACTOR, 6);
            const float seconds = std::max(0.05f, rt60) / (1.45f * factor);
            return std::max(-6.0f, std::min(6.0f, std::log2(seconds)));
        }

        // ---- modulation-effect rate ----------------------------------------

        inline void modRate(serum2::Ctx& c, const std::string& prefix, const Module& m,
                            float freqLo, float freqHi)
        {
            const float rate = m.get("kParamRate");
            if (m.get("kParamBeatSync") > 0.5f)
            {
                int sync = 0, index = 0;
                fxRateSync(static_cast<int>(std::lround(clamp01(std::pow(std::max(rate, 0.0f) / 20.0f, 0.25f)) * 228.0f)),
                           sync, index);
                c.set(prefix + "_sync", (float)sync);
                c.set(prefix + "_tempo", (float)std::max(0, std::min(10, index)));
                if (index > 10)
                    c.note("approximation: " + prefix + " synced rate 1/32 clamped to Vital's 1/16");
            }
            else
            {
                c.set(prefix + "_sync", 0.0f);   // SYNC_FREE (0)
                c.set(prefix + "_frequency", std::max(freqLo, std::min(freqHi, std::log2(std::max(rate, 1e-6f)))));
                if (rate < std::pow(2.0f, freqLo))
                    c.notef("approximation: %s rate %.3f Hz is below Vital's minimum, clamped",
                            prefix.c_str(), rate);
            }
        }

        // ---- individual modules ---------------------------------------------

        inline void distortion(serum2::Ctx& c, const Module& m, RackState& state)
        {
            if (!state.claim("distortion", m)) return;
            std::string mode = m.text("kParamMode");
            if (mode.empty()) mode = "kTube";

            int vitalType = 0;
            bool exact = false;
            const float driveDb = distSettings(mode, clamp01(m.get("kParamDrive") / 100.0f), vitalType, exact);
            c.set("distortion_on", 1.0f);
            c.set("distortion_type", (float)vitalType);
            c.set("distortion_drive", driveDb);
            c.set("distortion_mix", serumWetGain(clamp01(m.get("kParamWet") / 100.0f)));

            const std::string key = normaliseDistName(mode);
            if (serum_tables::isDistModeWithoutCounterpart(key))
                c.note("unsupported: distortion mode " + mode +
                       " has no Vital waveshaper; substituted soft clip");
            else if (!exact)
                c.note("approximation: distortion mode " + mode + " mapped onto Vital type " +
                       std::to_string(vitalType));
            if ((key == "xshaper" || key == "xshaperasym") && m.entry.count("flex") != 0)
                c.note("unsupported: X-Shaper custom waveshape curves dropped");
            if (m.has("kParamNumStages"))
                c.note("unsupported: distortion STAGES (kParamNumStages) dropped");

            const int order = (int)std::lround(m.get("kParamPrePost"));
            c.set("distortion_filter_order", (float)std::max(0, std::min(2, order)));
            if (order != 0)
            {
                c.set("distortion_filter_cutoff", serum_tables::kS2DistCutoffMaxNote * clamp01(m.get("kParamFreq")));
                c.set("distortion_filter_blend", 2.0f * clamp01(m.get("kParamLPHP") / 100.0f));
                const float bw = m.get("kParamBW");
                c.set("distortion_filter_resonance", 1.0f - clamp01((bw - 0.075f) / 7.5f));
                c.note("approximation: distortion filter Q derived from Serum's bandwidth knob");
            }
            levelOutNote(c, m);
        }

        inline void flanger(serum2::Ctx& c, const Module& m, RackState& state)
        {
            if (!state.claim("flanger", m)) return;
            c.set("flanger_on", 1.0f);
            c.set("flanger_dry_wet", 0.5f * serumWetGain(clamp01(m.get("kParamWet") / 100.0f)));
            c.set("flanger_mod_depth", clamp01(m.get("kParamDepth") / 100.0f));
            c.set("flanger_feedback", clamp01(m.get("kParamFeedback") / 100.0f));
            c.set("flanger_phase_offset",
                  clamp01(serum_tables::kFLANGER_OFFSET_PER_180 * m.get("kParamWidth") / 180.0f));
            c.set("flanger_center", serum_tables::kFLANGER_CENTER_NOTE);
            modRate(c, "flanger", m, -5.0f, 2.0f);
            levelOutNote(c, m);
        }

        inline void phaser(serum2::Ctx& c, const Module& m, RackState& state)
        {
            if (!state.claim("phaser", m)) return;
            c.set("phaser_on", 1.0f);
            c.set("phaser_dry_wet", serumWetGain(clamp01(m.get("kParamWet") / 100.0f)));
            c.set("phaser_feedback", clamp01(m.get("kParamFeedback") / 100.0f));
            c.set("phaser_center", hzToNote(m.get("kParamFreq")));
            c.set("phaser_mod_depth", 48.0f * clamp01(m.get("kParamDepth") / 100.0f));
            c.set("phaser_phase_offset",
                  clamp01(serum_tables::kPHASER_OFFSET_PER_180 * m.get("kParamWidth") / 180.0f));
            modRate(c, "phaser", m, -5.0f, 2.0f);
            if (m.has("kParamNumPoles"))
                c.note("unsupported: phaser POLES count dropped (Vital's phaser has a fixed stage count)");
            if (m.has("kParamDepth2"))
                c.note("unsupported: phaser DEPTH 2 (stage offset) dropped");
            levelOutNote(c, m);
        }

        inline void chorus(serum2::Ctx& c, const Module& m, RackState& state)
        {
            if (!state.claim("chorus", m)) return;
            c.set("chorus_on", 1.0f);
            c.set("chorus_voices", 2.0f);          // Serum: two stereo pairs
            c.set("chorus_dry_wet", serumWetToVital(clamp01(m.get("kParamWet") / 100.0f)));

            const char* keys[2] = { "kParamDelay", "kParamDelay2" };
            const char* vitalKeys[2] = { "chorus_delay_1", "chorus_delay_2" };
            for (int i = 0; i < 2; ++i)
            {
                const float ms = std::max(m.get(keys[i]), 1.0f);
                c.set(vitalKeys[i], std::log2(ms / 1000.0f));
                if (m.get(keys[i]) < 1.0f)
                    c.note(std::string("approximation: chorus Delay") + (i ? "2" : "") +
                           " below 1 ms raised to Vital's 1 ms minimum");
            }
            c.set("chorus_mod_depth", clamp01(m.get("kParamDepth") / serum_tables::kS2ChorusDepthMaxMs));
            c.set("chorus_feedback", std::max(-0.95f, std::min(0.95f, m.get("kParamFeedback") / 100.0f)));

            // Serum's chorus FILTER is a low-pass on the wet path
            float cutoff = 0.0f, spread = 0.0f;
            chorusLowpass(m.get("kParamFilt"), cutoff, spread);
            c.set("chorus_cutoff", cutoff);
            c.set("chorus_spread", spread);
            if (m.get("kParamFiltMode") > 0.5f)
            {
                const float lp = hzToNote(20000.0f);
                const float hp = hzToNote(std::max(20.0f, m.get("kParamFilt")));
                c.set("chorus_cutoff", (lp + hp) / 2.0f);
                c.set("chorus_spread", clamp01((lp - hp) / 2.0f / 96.0f));
            }
            modRate(c, "chorus", m, -6.0f, 3.0f);
            levelOutNote(c, m);
        }

        inline void delay(serum2::Ctx& c, const Module& m, RackState& state)
        {
            if (!state.claim("delay", m)) return;
            c.set("delay_on", 1.0f);
            c.set("delay_feedback", std::max(-1.0f, std::min(1.0f, m.get("kParamFeedback") / 100.0f)));
            c.set("delay_filter_cutoff", hzToNote(m.get("kParamFreq")));
            c.set("delay_filter_spread", clamp01((m.get("kParamBW") - 0.75f) / 7.5f));
            c.note("approximation: delay filter width derived from Serum's Q (bandwidth) knob");

            const int mode = (int)std::lround(m.get("kParamMode"));
            const bool linked = m.get("kParamLink") > 0.5f;
            float timeL = m.get("kParamTimeL"), timeR = m.get("kParamTimeR");
            float offL = m.get("kParamOffsetL"), offR = m.get("kParamOffsetR");
            if (linked) { timeR = timeL; offR = offL; }
            const bool same = std::abs(timeL * offL - timeR * offR) <=
                              0.02f * std::max(timeL * offL, 1e-6f);

            float wetScale = 1.0f;
            if (mode == 1)                                   // ping-pong
            {
                c.set("delay_style", 2.0f);
                wetScale = 0.707f;    // Vital's ping-pong echoes sit 3 dB above its plain delay
            }
            else if (mode == 2)                              // tap
            {
                c.set("delay_style", 0.0f);
                timeL = timeR; offL = offR;
                c.note("approximation: Tap->Delay mode mapped onto a mono delay using the right-channel time");
            }
            else
            {
                c.set("delay_style", same ? 0.0f : 1.0f);
            }
            c.set("delay_dry_wet", serumWetToVital(clamp01(m.get("kParamWet") / 100.0f), wetScale));

            const bool synced = m.get("kParamBeatSync") > 0.5f;
            const float times[2] = { timeL, timeR };
            const float offsets[2] = { offL, offR };
            const char* prefixes[2] = { "delay", "delay_aux" };
            for (int i = 0; i < 2; ++i)
            {
                if (synced)
                {
                    int sync = 0, tempo = 0;
                    syncDelay(delaySecondsToTempoIndex(times[i]), offsets[i], sync, tempo);
                    c.set(std::string(prefixes[i]) + "_sync", (float)sync);
                    c.set(std::string(prefixes[i]) + "_tempo", (float)tempo);
                }
                else
                {
                    c.set(std::string(prefixes[i]) + "_sync", 0.0f);   // SYNC_FREE (0)
                    const float f = std::log2(1.0f / std::max(times[i] * offsets[i], 1e-4f));
                    c.set(std::string(prefixes[i]) + "_frequency", std::max(-2.0f, std::min(9.0f, f)));
                }
            }
            if (m.has("kParamHQ"))
                c.note("unsupported: delay High Quality switch dropped");
            levelOutNote(c, m);
        }

        inline void compressor(serum2::Ctx& c, const Module& m, RackState& state)
        {
            if (!state.claim("compressor", m)) return;
            c.set("compressor_on", 1.0f);
            c.set("compressor_mix", clamp01(m.get("kParamWet") / 100.0f));
            c.set("compressor_attack", compTimeToVital(m.get("kParamAttack"), true));
            c.set("compressor_release", compTimeToVital(m.get("kParamRelease"), false));

            const float threshDb = compThresholdDb(m.get("kParamThresh"));
            const float ratio = serumRatioToVital(m.get("kParamRatio"));
            if (m.get("kParamRatio") >= 1e5f)
                c.note("approximation: Serum's Limit mode mapped onto a 1:inf compressor ratio");
            const float makeupDb = 20.0f * std::log10(std::max(m.get("kParamMakeup"), 1e-3f));
            const float below = clamp01(m.get("kParamRatioBelow"));

            const bool multiband = m.get("kParamMultiband") > 0.5f;
            c.set("compressor_enabled_bands", multiband ? 0.0f : 3.0f);

            const char* bands[3] = { "low", "band", "high" };
            const char* suffixes[3] = { "0", "1", "2" };
            for (int i = 0; i < 3; ++i)
            {
                const std::string ratioKey = std::string("kParamRatio") + suffixes[i];
                const std::string belowKey = std::string("kParamRatioBelow") + suffixes[i];
                const float bandRatio = m.has(ratioKey.c_str()) ? clamp01(m.get(ratioKey.c_str())) : ratio;
                const float bandBelow = m.has(belowKey.c_str()) ? clamp01(m.get(belowKey.c_str())) : below;

                float upper = 0.0f, lower = 0.0f, lowerRatio = 0.0f, gain = 0.0f;
                if (multiband)
                {
                    MbBand v = mbBandSettings(threshDb, bandRatio, bands[i]);
                    upper = v.upperThreshold;
                    lower = v.lowerThreshold;
                    lowerRatio = std::max(v.lowerRatio, bandBelow);
                    gain = makeupDb + m.get((std::string("kParamGain") + suffixes[i]).c_str())
                         + v.gain + mbBandGainDb(m.get((std::string("kParamThreshUD") + suffixes[i]).c_str()));
                }
                else
                {
                    upper = std::max(-80.0f, std::min(0.0f, threshDb + serum_tables::kCOMP_THRESHOLD_OFFSET_DB));
                    lower = (bandBelow > 0.0f) ? std::max(-80.0f, upper - 10.0f) : -80.0f;
                    lowerRatio = bandBelow;
                    gain = makeupDb;
                }
                const std::string p = std::string("compressor_") + bands[i];
                c.set(p + "_upper_threshold", upper);
                c.set(p + "_lower_threshold", lower);
                c.set(p + "_upper_ratio", bandRatio);
                c.set(p + "_lower_ratio", lowerRatio);
                c.set(p + "_gain", std::max(-30.0f, std::min(30.0f, gain)));
            }

            if (multiband)
            {
                if (m.has("kParamXoverLow") || m.has("kParamXoverHi"))
                    c.note("unsupported: compressor crossover frequencies dropped (Vital's bands are fixed)");
            }
            else
            {
                bool anyBelow = below > 0.0f;
                for (int i = 0; i < 3 && !anyBelow; ++i)
                    anyBelow = m.has((std::string("kParamRatioBelow") + suffixes[i]).c_str());
                if (anyBelow)
                    c.note("approximation: Serum's BELOW ratio mapped onto Vital's lower (upward) "
                           "ratio, 10 dB under the threshold");
            }
            if (m.has("kParamDeadband0"))
                c.note("unsupported: compressor deadband settings dropped");
            levelOutNote(c, m);
        }

        inline void reverb(serum2::Ctx& c, const Module& m, RackState& state)
        {
            if (!state.claim("reverb", m)) return;
            std::string kind = m.text("kParamType");
            if (kind.empty()) kind = "kPlate";
            const float size = clamp01(m.get("kParamSize") / 100.0f);

            c.set("reverb_on", 1.0f);
            const float wetScale = (kind == "kPlate") ? serum_tables::kS2_PLATE_WET_SCALE
                                                       : serum_tables::kREVERB_WET_SCALE;
            c.set("reverb_dry_wet", serumWetToVital(clamp01(m.get("kParamWet") / 100.0f), wetScale));
            c.set("reverb_size", size);

            const float rt60 = reverbRt60(kind, m.get("kParamSize"), m.get("kParamDelay"));
            c.set("reverb_decay_time", vitalDecayForRt60(rt60, size));
            c.set("reverb_delay", std::max(0.0f, std::min(0.3f, m.get("kParamPreDelay"))));
            if (m.get("kParamPreDelay") > 0.3f)
                c.note("approximation: reverb pre-delay clamped to Vital's 300 ms maximum");
            if (m.get("kParamPreDelayBeatSync") > 0.5f)
                c.note("unsupported: reverb pre-delay tempo sync dropped");

            float preHigh = 0.0f, preLow = 0.0f;
            reverbTone(0.75f * clamp01(m.get("kParamFreqB") / 100.0f),
                       0.8f * clamp01(m.get("kParamFreq") / 100.0f), preHigh, preLow);
            c.set("reverb_pre_high_cutoff", preHigh);
            c.set("reverb_pre_low_cutoff", preLow);
            c.set("reverb_high_shelf_gain", 0.0f);

            if (kind != "kPlate" && kind != "kHall")
                c.note("approximation: Serum reverb type " + kind.substr(1) +
                       " rendered with Vital's single reverb algorithm");
            if (kind == "kSpace")
                c.note("approximation: Space reverb could not be measured; Hall decay law used");
            // Serum's width is a percentage from collapsed to maximum and Vital's
            // control spans the same range, so the two endpoints are aligned -
            // see serumReverbWidthToVital.
            if (m.has("kParamWidth"))
                c.set("reverb_stereo_width", serumReverbWidthToVital(m.get("kParamWidth")));
            if (m.has("kParamFeedback") && m.get("kParamFeedback") > 0.0f)
                c.note("unsupported: " + kind.substr(1) + " reverb FEEDBACK dropped");
            const char* extras[3] = { "kParamMode", "kParamVintageScale", "kParamVintageScaleB" };
            for (const char* key : extras)
                if (m.has(key))
                    c.note("unsupported: reverb " + kind.substr(1) + " extra control " +
                           (key + 6) + " dropped");
            levelOutNote(c, m);
        }

        inline void eqBand(serum2::Ctx& c, RackState& state, const Module& m, const char* side)
        {
            const bool low = std::strcmp(side, "low") == 0;
            const char* n = low ? "1" : "2";
            const std::string typeKey = std::string("kParamType") + n;
            const std::string freqKey = std::string("kParamFreq") + n;
            const std::string gainKey = std::string("kParamGain") + n;
            const std::string resoKey = std::string("kParamReso") + n;

            const int kind = (int)std::lround(m.get(typeKey.c_str()));
            const float hz = m.get(freqKey.c_str()), gain = m.get(gainKey.c_str());
            const float q = clamp01(m.get(resoKey.c_str()) / 100.0f);
            const std::string label = std::string("EQ ") + side + " band (" + std::to_string(kind) + ")";

            if (kind == 1)                    // peak
            {
                if (state.claimBand("band", label))
                {
                    c.set("eq_band_mode", 0.0f);
                    c.set("eq_band_cutoff", hzToNote(hz));
                    c.set("eq_band_gain", std::max(-15.0f, std::min(15.0f, gain)));
                    c.set("eq_band_resonance", eqResonance(q, "peak"));
                }
                else if (state.claimBand(side, label))
                {
                    c.set(std::string("eq_") + side + "_mode", 0.0f);
                    c.set(std::string("eq_") + side + "_cutoff",
                          hzToNote(hz) + serum_tables::kEQ_SHELF_SHIFT_SEMITONES);
                    c.set(std::string("eq_") + side + "_gain", std::max(-15.0f, std::min(15.0f, gain)));
                    c.set(std::string("eq_") + side + "_resonance", 0.0f);
                    c.note("approximation: EQ " + std::string(side) +
                           " peak band rendered as a shelf (Vital's peak band was taken)");
                }
                else
                {
                    return;
                }
            }
            else
            {
                if (!state.claimBand(side, label)) return;
                c.set(std::string("eq_") + side + "_mode", kind == 2 ? 1.0f : 0.0f);
                c.set(std::string("eq_") + side + "_cutoff",
                      kind == 2 ? hzToNote(hz) : hzToNote(hz) + serum_tables::kEQ_SHELF_SHIFT_SEMITONES);
                c.set(std::string("eq_") + side + "_gain",
                      kind == 2 ? 0.0f : std::max(-15.0f, std::min(15.0f, gain)));
                c.set(std::string("eq_") + side + "_resonance",
                      eqResonance(q, kind == 2 ? "pass" : "shelf"));
            }
            if (std::abs(gain) > 15.0f && kind != 2)
                c.notef("approximation: EQ gain %+.1f dB clamped to Vital's +/-15 dB", gain);
        }

        inline void eq(serum2::Ctx& c, const Module& m, RackState& state)
        {
            c.set("eq_on", 1.0f);
            eqBand(c, state, m, "low");
            eqBand(c, state, m, "high");
            levelOutNote(c, m);
        }

        inline void filter(serum2::Ctx& c, const Module& m, RackState& state)
        {
            if (!state.claim("filter_fx", m)) return;
            std::string name = m.text("kParamType");
            if (name.empty()) name = "MgL6";
            const serum_tables::S2FxFilter* mapping = serum_tables::s2FxFilter(name.c_str());

            c.set("filter_fx_on", 1.0f);
            if (mapping == nullptr)
            {
                // the reference's own fallback: an analog 12 dB low-pass
                c.set("filter_fx_model", 0.0f);
                c.set("filter_fx_style", 0.0f);
                c.set("filter_fx_blend", 0.0f);
            }
            else
            {
                c.set("filter_fx_model", (float)mapping->model);
                c.set("filter_fx_style", (float)mapping->style);
            }
            c.set("filter_fx_cutoff", serum_tables::kS2FilterCutoffMaxNote * clamp01(m.get("kParamFreq")));
            c.set("filter_fx_resonance", clamp01(m.get("kParamReso") / 100.0f));
            c.set("filter_fx_drive", 20.0f * clamp01(m.get("kParamDrive") / 100.0f));
            c.set("filter_fx_mix", clamp01(m.get("kParamWet") / 100.0f));

            if (mapping != nullptr)
            {
                if (mapping->morph)
                {
                    c.set("filter_fx_blend", 2.0f * clamp01(m.get("kParamVar") / 100.0f));
                    c.note("approximation: FX filter " + name + " morph driven by Serum's VAR knob");
                }
                else
                {
                    c.set("filter_fx_blend", mapping->blend);
                    if (m.has("kParamVar"))
                        c.note("unsupported: FX filter " + name + " VAR knob dropped");
                }
                if (!mapping->supported)
                    c.note("unsupported: FX filter type " + name +
                           " has no Vital model; substituted an analog 12 dB low-pass");
                else if (!mapping->exact)
                    c.note("approximation: FX filter type " + name + " mapped onto Vital " +
                           mapping->label);
            }
            if (m.has("kParamStereo"))
                c.note("unsupported: FX filter PAN (cutoff offset) dropped");
            levelOutNote(c, m);
        }

        inline void hyper(serum2::Ctx& c, const Module& m, RackState& state)
        {
            const int voices = (int)std::lround(m.get("kParamUnison"));
            const bool chorusBusy = state.used.find("chorus") != state.used.end();
            if (chorusBusy && state.used.find("flanger") != state.used.end())
            {
                c.note("resource-conflict: Hyper/Dimension dropped, both chorus and flanger already used");
                return;
            }
            const std::string target = hyperToChorus2(
                c,
                clamp01(m.get("kParamWet") / 100.0f),
                20.0f * std::pow(clamp01(m.get("kParamRate") / 100.0f), 4.0f),
                clamp01(m.get("kParamDetune") / 100.0f),
                voices,
                m.get("kParamRetrig") > 0.5f,
                clamp01(m.get("kParamDimESize") / 100.0f),
                clamp01(m.get("kParamDimEWet") / 100.0f),
                chorusBusy);
            state.used[target] = m.shortName();
            state.chain.push_back(target);

            const char* keys[2] = { "kParamLevelOut", "kParamDimELevelOut" };
            for (const char* key : keys)
                if (m.has(key) && std::abs(m.get(key) - 0.5f) > 0.02f)
                    c.note("unsupported: Hyper/Dimension output LEVEL dropped");
        }

        inline void convolution(serum2::Ctx& c, const Module& m, RackState& state)
        {
            std::string ir = "embedded IR";
            auto it = m.entry.find(m.name);
            if (it != m.entry.end() && it->is_object())
            {
                auto r = it->find("relativePathToIR");
                if (r == it->end()) r = it->find("pathToIR");
                if (r != it->end() && r->is_string()) ir = r->get<std::string>();
            }

            auto owner = state.used.find("reverb");
            if (owner != state.used.end())
            {
                c.note("resource-conflict: Convolve (" + ir + ") dropped, Vital's reverb already holds " +
                       owner->second);
                return;
            }
            state.used["reverb"] = "Conv";
            state.chain.push_back("reverb");

            c.set("reverb_on", 1.0f);
            c.set("reverb_dry_wet", clamp01(m.get("kParamWet") / 100.0f));
            c.set("reverb_size", clamp01(0.5f * m.get("kParamSize") / 100.0f));
            if (m.has("kParamDecay"))
                c.set("reverb_decay_time",
                      std::max(-6.0f, std::min(6.0f, std::log2(std::max(m.get("kParamDecay"), 0.02f)))));
            if (m.has("kParamPredelay"))
                c.set("reverb_delay", std::max(0.0f, std::min(0.3f, m.get("kParamPredelay"))));
            const float tone = m.get("kParamTone");
            if (tone < 0.0f)
                c.set("reverb_high_shelf_gain", -6.0f * clamp01(-tone / 100.0f));
            if (m.has("kParamDamping"))
                c.set("reverb_high_shelf_cutoff",
                      128.0f * (1.0f - 0.5f * clamp01(m.get("kParamDamping") / 100.0f)));
            c.note("approximation: Convolve (" + ir + ") rendered with Vital's algorithmic reverb");

            const char* keys[3] = { "kParamIpTrim", "kParamAttack", "kParamMinPhase" };
            const char* labels[3] = { "input trim", "attack", "min-phase" };
            for (int i = 0; i < 3; ++i)
                if (m.has(keys[i]))
                    c.note(std::string("unsupported: Convolve ") + labels[i] + " dropped");
            levelOutNote(c, m);
        }

        inline void utility(serum2::Ctx& c, const Module& m, RackState& state)
        {
            bool mapped = false;
            const float hpf = m.get("kParamHPF"), lpf = m.get("kParamLPF");
            if (m.has("kParamHPF") && hpf > 1.0f && state.claimBand("low", "Utility HPF"))
            {
                c.set("eq_on", 1.0f);
                c.set("eq_low_mode", 1.0f);
                c.set("eq_low_cutoff", hzToNote(hpf));
                c.set("eq_low_gain", 0.0f);
                mapped = true;
            }
            if (m.has("kParamLPF") && lpf < 19999.0f && state.claimBand("high", "Utility LPF"))
            {
                c.set("eq_on", 1.0f);
                c.set("eq_high_mode", 1.0f);
                c.set("eq_high_cutoff", hzToNote(lpf));
                c.set("eq_high_gain", 0.0f);
                mapped = true;
            }
            if (mapped)
                c.note("approximation: Utility HPF/LPF rendered with Vital's EQ pass bands");

            const char* keys[5] = { "kParamWidth", "kParamBalance", "kParamLFMono",
                                    "kParamPolarityL", "kParamPolarityR" };
            const char* labels[5] = { "stereo WIDTH", "PAN", "mono bass",
                                      "polarity invert", "polarity invert" };
            for (int i = 0; i < 5; ++i)
                if (m.has(keys[i]))
                    c.note(std::string("unsupported: Utility ") + labels[i] + " dropped");
            levelOutNote(c, m);
        }

        inline void unsupportedModule(serum2::Ctx& c, const Module& m, RackState&)
        {
            std::string label;
            if (m.name == "FXBode")        label = "Bode frequency shifter";
            else if (m.name == "FXSplit")  label = "Splitter L/H (its branches are flattened into the chain)";
            else if (m.name == "FXSplit3") label = "Splitter L/M/H (its branches are flattened into the chain)";
            else if (m.name == "FXSplitMS") label = "Splitter M/S (its branches are flattened into the chain)";
            else label = m.shortName();

            // Deliberately terse: the note is shown to whoever imported the preset
            // and they only need to know the module went missing. The parameter
            // list that module carried is the specification for adding it, but
            // that is engineering detail - tools/missing_modules.py reads it out
            // of the preset library offline, which is cheaper than a rebuild and
            // keeps this message readable.
            c.note("unsupported: " + label + " dropped");
        }

        // ---- entry point ----------------------------------------------------

        inline void convertFxRacks(const Patch& patch, serum2::Ctx& c)
        {
            RackState state(c);

            for (const auto& m : rackModules(patch, 0))
            {
                if (!m.enabled())
                {
                    c.note("bypassed " + m.shortName() + " module skipped");
                    continue;
                }
                if      (m.name == "FXDistortion") distortion(c, m, state);
                else if (m.name == "FXFlanger")    flanger(c, m, state);
                else if (m.name == "FXPhaser")     phaser(c, m, state);
                else if (m.name == "FXChorus")     chorus(c, m, state);
                else if (m.name == "FXDelay")      delay(c, m, state);
                else if (m.name == "FXComp")       compressor(c, m, state);
                else if (m.name == "FXReverb")     reverb(c, m, state);
                else if (m.name == "FXEQ")         eq(c, m, state);
                else if (m.name == "FXFilter")     filter(c, m, state);
                else if (m.name == "FXHyperD")     hyper(c, m, state);
                else if (m.name == "FXConv")       convolution(c, m, state);
                else if (m.name == "FXUtils")      utility(c, m, state);
                else if (m.name == "FXBode" || m.name == "FXSplit"
                         || m.name == "FXSplit3" || m.name == "FXSplitMS")
                    unsupportedModule(c, m, state);
                else
                    c.note("unsupported: unknown FX module " + m.name + " dropped");
            }

            c.set("effect_chain_order",
                  encodeEffectOrder(vitalChainFromRack(state.chain)));

            for (int bus = 1; bus <= 2; ++bus)
            {
                const auto modules = rackModules(patch, bus);
                if (modules.empty()) continue;
                std::string types;
                for (size_t i = 0; i < modules.size(); ++i)
                {
                    if (i) types += ", ";
                    types += modules[i].shortName();
                }
                c.note("unsupported: FX bus " + std::to_string(bus) + " with " + types);
            }
        }
    }  // namespace s2fx
}  // namespace serum2
