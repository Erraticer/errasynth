#pragma once
// Serum filter type -> Vital filter slot.  C++ port of serum2vital's
// filter_map.py + mapping.apply_filter_target (GPLv3, Ben Tesser).
//
// The 96-entry catalog itself is *generated* into SerumTables.h from
// filter_map.SERUM1_FILTER_NAMES, so only the runtime half lives here: the VAR
// knob rules (apply_var), the comb feedback polarity folded into resonance
// (map_resonance) and the slot writing order.  Keeping the table generated is
// what stops it drifting from the reference.
//
// `Ctx` is a template parameter so the same code serves the main converter and
// the FX rack; the only requirements are set(name, value) and get(name), where
// get() falls back to Vital's factory default for keys that were never set
// (matching Conversion.get in the reference).

#include "SerumTables.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace fxp2vital
{
namespace flt
{
    // ---- primitives (mirrors of the serum2vital ones) ----------------------

    inline float clamp01(float v) { return std::max(0.0f, std::min(1.0f, v)); }

    /// Serum's 0..1 cutoff knob (8 Hz .. 22.05 kHz, log) as a Vital MIDI note.
    /// Used for the secondary stage's cutoff, which the reference drives from the
    /// VAR knob rather than from the linear VAR-note law.
    inline float serumCutoffToNote(float normalised)
    {
        const float hz = 8.0f * std::pow(22050.0f / 8.0f, normalised);
        return 69.0f + 12.0f * std::log2(std::max(hz, 1e-6f) / 440.0f);
    }

    /// A Serum 0..1 frequency-type VAR knob as a Vital MIDI cutoff note.
    inline float varToCutoffNote(float var)
    {
        return std::max(serum_tables::kCutoffMinNote,
                        std::min(serum_tables::kCutoffMaxNote,
                                 var * serum_tables::kSerumCutoffMaxNote));
    }

    /// Serum resonance (0..1) -> Vital filter_N_resonance for this target.
    /// Vital's plain comb styles derive the feedback sign from resonance
    /// (0.5 = none), so Serum's +/- comb types are folded into it here.
    template <typename Target>
    inline float mapResonance(const Target& t, float resonance)
    {
        resonance = clamp01(resonance);
        if (t.model == serum_tables::kFilterModelComb && t.style % 3 == serum_tables::kCombLhComb)
            return 0.5f + 0.5f * resonance * (t.resonancePolarity >= 0 ? 1.0f : -1.0f);
        return resonance;
    }

    // ---- ordered parameter list -------------------------------------------
    // Python's dict.update(): overwrite in place, append when new.  The order
    // does not reach the preset (a JSON object is unordered for our purposes)
    // but it keeps the port easy to compare against the reference.
    using ParamList = std::vector<std::pair<std::string, float>>;

    inline void upsert(ParamList& list, const std::string& key, float value)
    {
        for (auto& kv : list)
            if (kv.first == key) { kv.second = value; return; }
        list.push_back({ key, value });
    }

    /// Extra slot parameters derived from Serum's VAR knob (keys have no
    /// filter_N_ prefix).  Mirrors filter_map.apply_var.
    template <typename Target>
    inline void applyVar(const Target& t, float var,
                         float cutoffNote, ParamList& out)
    {
        using namespace serum_tables;
        var = clamp01(var);

        if (t.varRole == kVarRole_morph_blend)
        {
            upsert(out, "blend", std::min(2.0f, 2.0f * var));
            return;
        }

        if (t.varRole == kVarRole_gain)
        {
            const float gain = 2.0f * var - 1.0f;      // -1 cut .. 0 flat .. +1 boost
            const float amount = std::abs(gain);
            if (amount < 1e-6f) { upsert(out, "mix", 0.0f); return; }
            if (gain > 0.0f)
            {
                // boost: dry + pass band
                upsert(out, "style", (float)t.style);
                upsert(out, "blend", t.blend);
                upsert(out, "mix", amount);
                return;
            }
            if (t.blend == kBlendBand)
            {
                upsert(out, "style", (float)kStyleNotchBlend);
                upsert(out, "blend", kBlendNotch);
                upsert(out, "mix", amount);
                return;
            }
            upsert(out, "style", (float)t.style);
            upsert(out, "blend", kBlendHigh - t.blend);
            upsert(out, "mix", amount);
            return;
        }

        if (t.varRole == kVarRole_formant)
        {
            upsert(out, "formant_transpose", (2.0f * var - 1.0f) * kFormantTransposeRange);
            return;
        }

        if (t.varRole == kVarRole_width)
        {
            upsert(out, "resonance", clamp01(1.0f - var));   // wider notch = less resonance
            return;
        }

        if (t.varRole == kVarRole_comb_freq)
        {
            const float combNote = varToCutoffNote(var);
            upsert(out, "cutoff", combNote);
            upsert(out, "blend_transpose",
                   std::max(kBlendTransposeMin, std::min(kBlendTransposeMax, cutoffNote - combNote)));
            return;
        }

        if (t.varRole == kVarRole_feedback_filter)
        {
            if (t.style >= kCombBandComb)
            {
                // HL WID: widen the feedback band around the comb cutoff
                upsert(out, "blend", std::min(2.0f, 2.0f * var));
                upsert(out, "blend_transpose", 0.0f);
                return;
            }
            const float filterNote = varToCutoffNote(var);
            upsert(out, "blend_transpose",
                   std::max(kBlendTransposeMin, std::min(kBlendTransposeMax, filterNote - cutoffNote)));
            return;
        }

        if (t.varRole == kVarRole_thru)
        {
            upsert(out, "mix", std::max(0.0f, std::min(1.0f, 1.0f - 0.5f * var)));
            return;
        }

        if (t.varRole == kVarRole_damp)
        {
            upsert(out, "blend", kBlendLow);
            upsert(out, "blend_transpose", kBlendTransposeMax * (1.0f - var));
            return;
        }

        // none / second_cutoff / scream / boeuf: nothing to add
    }

    /// Write one already-resolved target into a Vital filter slot.  Shared by
    /// the Serum 1 (indexed) and Serum 2 (named) catalogs, whose targets carry
    /// the same field names.  `var` is Serum's normalised 0..1 VAR knob and
    /// `cutoffNote` the already converted Vital cutoff of this slot.
    template <typename Ctx, typename Target>
    inline void applyResolvedTarget(Ctx& c, const std::string& prefix, const Target& target,
                                    float var, float cutoffNote)
    {
        using namespace serum_tables;

        // slot_params(): the static part, in the reference's key order
        ParamList params;
        params.push_back({ "model", (float)target.model });
        params.push_back({ "style", (float)target.style });
        params.push_back({ "blend", target.blend });
        if (target.blendTranspose != kFilterNoValue) params.push_back({ "blend_transpose", target.blendTranspose });
        if (target.formantX      != kFilterNoValue) params.push_back({ "formant_x", target.formantX });
        if (target.formantY      != kFilterNoValue) params.push_back({ "formant_y", target.formantY });
        if (target.mixHint       != kFilterNoValue) params.push_back({ "mix", target.mixHint });
        if (target.driveHintDb   != kFilterNoValue) params.push_back({ "drive", target.driveHintDb });

        applyVar(target, var, cutoffNote, params);

        for (const auto& kv : params)
        {
            // a mix hint only ever lowers the mix, never raises what Serum set
            if (kv.first == "mix" && c.get(prefix + "_mix") < kv.second) continue;
            c.set(prefix + "_" + kv.first, kv.second);
        }

        c.set(prefix + "_resonance", mapResonance(target, c.get(prefix + "_resonance")));

        if (target.secondModel >= 0 && target.secondStyle >= 0 && prefix == "filter_1")
        {
            // Dual SVF: the secondary response goes to Vital filter 2 in series.
            c.set("filter_2_on", 1.0f);
            c.set("filter_2_filter_input", 1.0f);
            c.set("filter_2_model", (float)target.secondModel);
            c.set("filter_2_style", (float)target.secondStyle);
            c.set("filter_2_blend", target.secondBlend);
            c.set("filter_2_cutoff", serumCutoffToNote(var));
            c.set("filter_2_resonance", c.get("filter_1_resonance"));
            c.set("filter_2_mix", c.get("filter_1_mix"));
        }
    }

    /// A Serum 1 filter slot as a Vital one (indexed catalog).
    template <typename Ctx>
    inline void applyFilterTarget(Ctx& c, const std::string& prefix, int filterIndex,
                                  float var, float cutoffNote)
    {
        using namespace serum_tables;
        if (filterIndex < 0 || filterIndex >= kNumSerum1Filters) return;
        applyResolvedTarget(c, prefix, kSerum1FilterTargets[filterIndex], var, cutoffNote);
    }

    /// A Serum 2 filter slot as a Vital one (named catalog).
    template <typename Ctx>
    inline void applyS2FilterTarget(Ctx& c, const std::string& prefix,
                                    const serum_tables::S2FilterTarget& target,
                                    float var, float cutoffNote)
    {
        applyResolvedTarget(c, prefix, target, var, cutoffNote);
    }

    /// Serum's stored 0..1 filter-menu value -> menu index, or -1.
    inline int serumFilterIndex(float value)
    {
        const int counts[3] = { 95, 89, 88 };
        for (int i = 0; i < 3; ++i)
        {
            const float scaled = value * (float)counts[i];
            const float rounded = std::round(scaled);
            if (std::abs(scaled - rounded) < 0.02f) return (int)rounded;
        }
        return -1;
    }
}  // namespace flt
}  // namespace fxp2vital
