#pragma once
#include "Serum2Importer.h"
#include "Serum2Ctx.h"
#include "Serum2Samples.h"
#include "producers_module.h"
#include <tuple>
#include "SerumTables.h"
#include "FxpVitalFilter.h"
#include "FxpVitalFx2.h"
#include "FxpVitalConverter.h"   // RefResolver + wavetableToJson: the table loading both paths share
#include "json/json.h"
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

// C++ port of serum2vital's convert_serum2 (mapping.py, GPLv3, Ben Tesser).
//
// Serum 2 is wider than Vital: five oscillator slots (granular / multisample /
// spectral / noise / sub), four envelopes, ten LFOs, eight macros, two voice
// filters and three FX racks.  This maps the parts that have a Vital
// counterpart and reports the rest via notes, mirroring the reference.
//
// Two structural differences from the Serum 1 path:
//   * values are already in real units (Hz, dB, seconds), so no denormalisation
//     table is involved;
//   * a module's plainParams holds only what differs from its defaults, so
//     every read falls back to the generated S2 default table.
//
// FX racks are not handled here yet (see FxpVitalFx.h for the Serum 1 side).

namespace serum2
{
    using json = nlohmann::json;


    // ---- measured formulas (shared with the Serum 1 path) --------------------

    /// Serum's oscillator phase (0..1 of a cycle) -> Vital's phase parameter.
    /// Both start a note at a fixed point when random phase is off, but Serum
    /// reads from index phase*N while Vital reads from (phase+0.5)*N, so
    /// Serum's default of 180 degrees is Vital 0.0.
    inline float phaseToVital(float phase) { return std::fmod(phase + 0.5f, 1.0f); }

    /// Serum's envelope curve (-1..1 after /100) -> Vital's *_power, clamped
    /// the same way the reference does.  `amplitude` adds the measured offset
    /// Serum uses for the amp envelope's attack/decay.
    inline float envPower(float curve, bool isAttack, bool amplitude)
    {
        float base = -serum_tables::kEnvCurveScale * (curve - 0.5f);
        if (amplitude) base += isAttack ? 3.0f : 2.0f;
        return juce::jlimit(-20.0f, 20.0f, base);
    }

    /// Vital's master `volume` from dB (its square-root scale, default -6.02 dB).
    inline float dbToVolume(float db)
    {
        const float v = 80.0f + db;
        return v > 0.0f ? v * v : 0.0f;
    }

    /// Serum 2's master knob -> dB.  The stored value is a plain amplitude, not
    /// a 0..1 knob position: `kParamDirectVol` reaches 1.71, the FX bus volumes
    /// 2.0, portamento 2.61 s and poly count 32, so `plainParams` holds native
    /// units.  Serum 1 is the one that stores a normalised knob (hence its cubic
    /// 60*log10); copying that curve here is what buried the library.
    constexpr float kMasterTaperDbPerDecade = 20.0f;

    /// Where the knob's "no trim" point sits.
    ///
    /// The reference implementation puts it at 0.7 - Serum *1*'s Init position -
    /// and then subtracts another 3 dB, which measures out 17.5 dB below where
    /// Serum 1 imports and native Vital presets land (calib_s2_master.py).
    /// Anchoring on Serum 1's number is the mistake: 0.7 is not Serum 2's norm.
    /// Serum 2's own factory content says what is.  Every one of the 568 presets
    /// that stores the key is factory content (third-party packs leave it out),
    /// and across those the median is 0.227, p95 is 0.62 and the maximum is
    /// 0.885 - a normal designer spread around ~0.2, with nothing near 1.0.  So
    /// no absolute reference is recoverable from the file, and centring the knob
    /// on the library's own median is the honest reading: a typical preset comes
    /// out at the engine default, exactly like the Serum 1 path (which ignores
    /// the master entirely), while relative level between presets is preserved.
    ///
    /// Measured effect: factory median RMS -35.4 dB -> -22.3 dB, against -17.9 dB
    /// for the Serum 1 / native-Vital reference band.
    constexpr float kMasterReference = 0.2267f;

    /// Clamp the resulting trim so an outlier knob cannot drive the output into
    /// the rails (or to silence) on top of whatever the preset's own gains do.
    constexpr float kMasterTrimMinDb = -18.0f, kMasterTrimMaxDb = 12.0f;

    /// Knob value -> dB, relative to the engine's own full scale.
    inline float masterDb(float n)
    {
        return n <= 0.0f ? -200.0f : kMasterTaperDbPerDecade * std::log10(n);
    }

    // ---- LFO ----------------------------------------------------------------

    struct LfoSettings
    {
        bool hzMode = false, dotted = false, triplet = false, anchor = true;
        int  mode = 0;                    // 0 trig, 1 off, 2 env (vital sync_type)
    };

    inline LfoSettings lfoSettings(const json& pp)
    {
        LfoSettings s;
        s.hzMode  = param(pp, "kParamBeatSync", 1.0f) < 0.5f;
        s.dotted  = param(pp, "kParamDotted",   0.0f) > 0.5f;
        s.triplet = param(pp, "kParamTriplets", 0.0f) > 0.5f;
        s.anchor  = param(pp, "kParamAnchored", 1.0f) > 0.5f;
        const std::string mode = text(pp, "kParamMode");
        s.mode = (mode == "Envelope") ? 2 : (mode == "Free" ? 1 : 0);
        return s;
    }

    /// Serum 2's curveData -> the LfoRaw the shared lfoToVital() consumes.
    inline void lfoShape(const json& module, const LfoSettings& settings, serum::LfoRaw& out)
    {
        out.known = true;
        out.hzMode = settings.hzMode;
        out.dotted = settings.dotted;
        out.triplet = settings.triplet;
        out.anchor = settings.anchor;
        out.mode = settings.mode;

        auto it = module.find("curveData");
        bool haveCurve = it != module.end() && it->is_object();
        if (haveCurve)
        {
            const json& cd = *it;
            auto xit = cd.find("xVals");
            haveCurve = xit != cd.end() && xit->is_array() && !xit->empty();
        }
        if (!haveCurve)
        {
            // Serum 2's default shape is the same half-saw as Serum 1's.
            out.xs = { 0.0, 0.5, 1.0 };
            out.ys = { 0.0, 1.0, 1.0 };
            out.curves = { 0.5, 0.5 };
            return;
        }

        const json& cd = *it;
        std::vector<double> xs, ys, curves;
        for (const auto& v : cd["xVals"])      if (v.is_number()) xs.push_back(v.get<double>());
        auto yit = cd.find("yVals");
        if (yit != cd.end() && yit->is_array())
            for (const auto& v : *yit)          if (v.is_number()) ys.push_back(v.get<double>());
        auto cit = cd.find("curveVals");
        if (cit != cd.end() && cit->is_array())
            for (const auto& v : *cit)          if (v.is_number()) curves.push_back(v.get<double>());

        size_t count = xs.size();
        for (size_t i = 0; i < xs.size(); ++i)
            if (xs[i] >= 1.0 - 1e-9) { count = i + 1; break; }

        // both axes have to be trimmed to `count` -- LfoRaw::valid() requires
        // xs.size() == ys.size(), and a mismatch silently falls back to the
        // default triangle
        if (count < xs.size()) xs.resize(count);
        if (count < ys.size()) ys.resize(count);
        if (count > 1 && curves.size() > count - 1) curves.resize(count - 1);
        while (curves.size() < std::max<size_t>(count - 1, 1)) curves.push_back(0.5);

        out.xs = xs;
        out.ys = ys;
        out.curves = curves;
    }

    /// Vital's sync mode, tempo/frequency and trigger type for one LFO.
    inline void applyLfoSettings(Ctx& c, int slot, const LfoSettings& s, float rateNorm)
    {
        c.lfoHzMode[(size_t)(slot - 1)] = s.hzMode;
        const std::string p = "lfo_" + std::to_string(slot);

        if (s.hzMode)
        {
            c.set(p + "_sync", 0.0f);                                   // SYNC_SECONDS
            c.set(p + "_frequency",
                  fxp2vital::log2Hz(serum_tables::lfoHz(rateNorm), std::pow(2.0f, -7.0f)));
        }
        else
        {
            const std::string division =
                fxp2vital::lfoDivision(fxp2vital::rateStep(rateNorm));
            c.set(p + "_tempo", (float)fxp2vital::divisionToTempo(division));
            c.set(p + "_sync", s.dotted ? 2.0f : (s.triplet ? 3.0f : 1.0f));
        }
        c.set(p + "_sync_type", (float)s.mode);
    }

    // ---- oscillator routing -------------------------------------------------

    /// Serum 2 routes each source either straight to the output, into a voice
    /// filter or through an FX bus. A full velocity gate takes precedence
    /// over the static send approximation.
    inline void routing(Ctx& c, const Patch& patch, int slot, float volume,
                        const std::string& what, float& level, float& destination)
    {
        const json r = patch.plainParams("RoutingSlot" + std::to_string(slot));
        std::string destName = text(r, "kParamRoutingDest");
        if (destName.empty())
            destName = (slot == 0) ? "kRoutingDestFilter" : "kRoutingDestDirect";
        destination = serum_tables::s2RoutingDest(destName.c_str(), slot == 0 ? 0.0f : 3.0f);

        // S2 serializes linear amplitude. Our oscillator and sampler both
        // square the knob position when applying it to the raw samples.
        level = std::sqrt(std::max(volume, 0.0f));
        if (level >= 0.05f) return;
        const float send1 = param(r, "kParamFXBus1Level", 0.0f) / 100.0f;
        const float send2 = param(r, "kParamFXBus2Level", 0.0f) / 100.0f;
        if (send1 <= 0.0f && send2 <= 0.0f) return;

        // A send and its return form a pair. The return is a linear amplitude
        // (0.5 by default). Both the oscillator and sampler square their levels.
        const auto global = patch.plainParams("Global0");
        const auto busLevel = [&](float send, const char* key)
        {
            return juce::jlimit(0.0f, 1.0f, send)
                 * std::sqrt(std::max(0.0f, param(global, key, 0.5f)));
        };
        const float bus = std::max(busLevel(send1, "kParamFXBus1Vol"),
                                   busLevel(send2, "kParamFXBus2Vol"));
        if (level == 0.0f)
        {
            // A zero-level oscillator driven over its entire range by velocity
            // must start closed. Adding a static send here saturates the knob
            // before full velocity. Partial / auxiliary routes are ambiguous.
            for (auto it = patch.state.begin(); it != patch.state.end(); ++it)
            {
                if (it.key().compare(0, 7, "ModSlot") != 0 || !it->is_object()
                    || text(*it, "destModuleTypeString") != "Oscillator"
                    || text(*it, "destModuleParamName") != "kParamVolume"
                    || param(*it, "destModuleID", 0.0f) != slot) continue;
                const auto ids = it->find("source");
                if (ids == it->end() || !ids->is_array() || ids->empty() || !ids->at(0).is_number()) continue;
                if (ids->at(0) != 16 || (ids->size() > 1 && ids->at(1) != 0)) continue;
                const auto pp = patch.plainParams(it.key());
                if (flag(pp, "kParamBipolar", false) || param(pp, "kParamAmount", 0.0f) < 100.0f) continue;
                c.notef("approximation: %s uses full velocity modulation; no static FX send added", what.c_str());
                return;
            }
        }
        level = std::max(level, std::min(1.0f, bus));
        c.notef("approximation: %s FX sends folded into level %.1f%% using the stronger return",
                what.c_str(), level * 100.0f);
    }

    // ---- conversion stages --------------------------------------------------

    inline void convertOscillators(Ctx& c, const Patch& patch)
    {
        const int pairs[3][2] = { { 0, 1 }, { 1, 2 }, { 2, 3 } };
        for (const auto& pair : pairs)
        {
            const int src = pair[0], slot = pair[1];
            const std::string mod = "Oscillator" + std::to_string(src);
            const std::string pfx = "osc_" + std::to_string(slot);
            const json pp = patch.plainParams(mod);

            const bool enabled = flag(pp, "kParamEnable", src == 0);
            c.set(pfx + "_on", enabled ? 1.0f : 0.0f);
            if (!enabled) continue;

            const std::string kind = patch.oscType(src);
            if (kind != "kOsc_Wavetable" && kind != "kOsc_Sample" && kind != "kOsc_MultiSample")
                c.note("unsupported: oscillator " + std::to_string(src + 1) + " uses Serum 2's " +
                       serum2::oscTypeLabel(kind) +
                       " engine; converted as a wavetable oscillator only");

            float level = 0.0f, destination = 0.0f;
            routing(c, patch, src,
                    param(pp, "kParamVolume", serum_tables::s2Default("Oscillator", "kParamVolume", 0.5625f)),
                    "oscillator " + std::to_string(src + 1), level, destination);
            c.set(pfx + "_level", level);
            c.set(pfx + "_destination", destination);
            c.set(pfx + "_pan", param(pp, "kParamPan", 0.0f) / 50.0f);
            // Serum 2 splits pitch into an octave switch and a semitone control
            // named kParamPitch (there is no kParamSemi).
            c.set(pfx + "_transpose",
                  12.0f * param(pp, "kParamOctave", 0.0f) + param(pp, "kParamPitch", 0.0f));
            c.set(pfx + "_tune", param(pp, "kParamFine", 0.0f) / 100.0f);
            c.set(pfx + "_unison_voices",
                  (float)std::max(1, (int)std::lround(param(pp, "kParamUnison", 1.0f))));
            c.set(pfx + "_unison_detune",
                  10.0f * std::sqrt(std::max(0.0f, param(pp, "kParamDetune", 0.2f))));
            c.set(pfx + "_stereo_spread", param(pp, "kParamDetuneWid", 100.0f) / 100.0f);
            const std::string stack = text(pp, "kParamUnisonStack");
            if (!stack.empty())
                c.set(pfx + "_stack_style", (float)serum_tables::s2StackStyle(stack.c_str()));

            // ---- wavetable sub-module ----
            const json wt = patch.module(mod);
            auto wto = wt.find("WTOsc" + std::to_string(src));
            if (wto != wt.end() && wto->is_object())
            {
                auto ref = wto->find("relativePathToWT");
                if (ref != wto->end() && ref->is_string())
                    c.wavetableRefs[(size_t)(slot - 1)] = ref->get<std::string>();

                json wp = json::object();
                auto wpit = wto->find("plainParams");
                if (wpit != wto->end() && wpit->is_object()) wp = *wpit;

                c.set(pfx + "_random_phase", param(wp, "kParamRandomPhase", 100.0f) / 100.0f);
                c.set(pfx + "_phase",
                      phaseToVital(param(wp, "kParamInitialPhase", 180.0f) / 360.0f));

                // kParamTablePos is a 1-based frame index, so normalise it
                // against the table's own frame count before scaling to 0..256.
                int frames = 1;
                auto nf = wto->find("numFrames");
                if (nf != wto->end() && nf->is_number_integer())
                    frames = std::max(1, nf->get<int>() / 2048);
                const float position =
                    (param(wp, "kParamTablePos", 1.0f) - 1.0f) / (float)std::max(frames - 1, 1);
                c.set(pfx + "_wave_frame",
                      256.0f * juce::jlimit(0.0f, 1.0f, std::max(0.0f, position)));

                if (kind != "kOsc_Wavetable") continue;
                const std::string label = "oscillator " + std::to_string(slot);
                for (int stage = 1; stage <= 2; ++stage)
                {
                    const auto warp = text(wp, stage == 1 ? "kParamWarpMenu" : "kParamWarpMenu2");
                    if (warp.empty()) continue;
                    auto& binding = c.warp[src];
                    if (binding.slot != 0)
                    {
                        c.note("conflict: " + label + " second warp slot '" + warp +
                               "' dropped (one warp per oscillator)");
                        break;
                    }
                    int vitalType = 0;
                    bool exact = false;
                    if (!serum_tables::s2Warp(warp.c_str(), vitalType, exact))
                    {
                        c.note("unsupported: " + label + " warp " + std::to_string(stage) + " '" +
                               warp + "' has no equivalent; skipped");
                        continue;
                    }

                    // Both WTOsc base amounts are fractions. ModSlot.kParamAmount
                    // is in percent, converted separately in convertModulations.
                    const auto raw = param(wp, stage == 1 ? "kParamWarp" : "kParamWarp2", 0.0f);
                    const float amount = juce::jlimit(0.0f, 1.0f, raw);
                    const bool pos = warp == "kBendPos" || warp == "kASYMPos";
                    const bool neg = warp == "kBendNeg" || warp == "kASYMNeg";
                    binding = { stage, pos ? 0.5f : (neg ? -0.5f : 1.0f) };
                    c.set(pfx + "_distortion_type", (float)vitalType);
                    c.set(pfx + "_distortion_amount", (pos || neg ? 0.5f : 0.0f) + binding.scale * amount);
                    if (stage == 2)
                        c.note("approximation: " + label + " uses warp 2 alone (one warp per oscillator)");
                    if (!exact)
                        c.note("approximation: " + label + " warp '" + warp +
                               "' -> Vital distortion type " + std::to_string(vitalType));
                }
            }
        }
    }

    // ProducersModule evaluates an oscillator only after its FM/RM source.
    // Mapping Serum's extra sources onto three slots can form a cycle. Even
    // zero depth still establishes that dependency and stalls the whole chain.
    inline void resolveWarpCycle(Ctx& c, const Patch& patch)
    {
        int source[3] = { -1, -1, -1 };
        const auto prefix = [](int i) { return "osc_" + std::to_string(i + 1); };
        for (int i = 0; i < 3; ++i)
        {
            const auto type = (int)c.get(prefix(i) + "_distortion_type");
            if (vital::SynthOscillator::isFirstModulation(type))
                source[i] = vital::ProducersModule::getFirstModulationIndex(i);
            if (vital::SynthOscillator::isSecondModulation(type))
                source[i] = vital::ProducersModule::getSecondModulationIndex(i);
        }

        // Only rank edges in the cycle. A dependent carrier may be silent
        // right now even though dropping its own Warp would not fix the loop.
        for (int start = 0; start < 3; ++start)
        {
            int i = start;
            bool seen[3] = {};
            while (i >= 0 && !seen[i])
            {
                seen[i] = true;
                i = source[i];
            }
            if (i < 0) continue;

            bool driven[3] = {};
            for (auto it = patch.state.begin(); it != patch.state.end(); ++it)
            {
                if (it.key().compare(0, 7, "ModSlot") != 0 || !it->is_object()
                    || text(*it, "destModuleTypeString") != "WTOsc") continue;
                const auto id = param(*it, "destModuleID", 0.0f);
                if (!(id >= 0 && id < 3) || id != (int)id) continue;
                const int osc = (int)id;
                const auto target = c.warp[osc].slot == 2 ? "kParamWarp2" : "kParamWarp";
                if (text(*it, "destModuleParamName") == target
                    && std::abs(param(patch.plainParams(it.key()), "kParamAmount", 0.0f)) >= 1e-6f)
                    driven[osc] = true;
            }
            // Prefer a dormant edge. Protect animated depths, then stronger
            // carriers. On an exact tie retain the earlier oscillator's Warp.
            const auto priority = [&](int n)
            {
                const float amount = c.get(prefix(n) + "_distortion_amount");
                return std::make_tuple(driven[n] || amount > 0.0f, driven[n],
                                       c.get(prefix(n) + "_level"), amount, -n);
            };
            int drop = i;
            for (int other = source[i]; other != i; other = source[other])
                if (priority(other) < priority(drop)) drop = other;

            c.notef("conflict: oscillator %d warp %d from oscillator %d skipped to prevent a silent FM/RM cycle",
                    drop + 1, c.warp[drop].slot, source[drop] + 1);
            c.set(prefix(drop) + "_distortion_type", 0.0f);
            c.set(prefix(drop) + "_distortion_amount", 0.0f);
            c.warp[drop] = {}; // Do not attach its modulation to a disabled or different warp.
            return; // With three oscillators and no self-edges there is at most one cycle.
        }
    }

    inline void convertSubAndNoise(Ctx& c, const Patch& patch)
    {
        const json sub = patch.plainParams("Oscillator4");
        if (flag(sub, "kParamEnable", false) && c.get("osc_3_on") < 0.5f)
        {
            c.set("osc_3_on", 1.0f);
            float level = 0.0f, destination = 0.0f;
            routing(c, patch, 4, param(sub, "kParamVolume", 0.5625f), "sub oscillator", level, destination);
            c.set("osc_3_level", level);
            c.set("osc_3_destination", destination);
            c.set("osc_3_transpose", 12.0f * param(sub, "kParamOctave", 0.0f));

            const json so = patch.module("Oscillator4");
            const std::string shape = text(so, "SubOsc4");
            json sp = json::object();
            auto it = so.find("SubOsc4");
            if (it != so.end() && it->is_object())
            {
                auto pit = it->find("plainParams");
                if (pit != it->end() && pit->is_object()) sp = *pit;
            }
            (void)shape;
            c.wavetableRefs[2] = serum_tables::s2SubShapeFile(text(sp, "kParamShape").empty()
                                                              ? nullptr
                                                              : text(sp, "kParamShape").c_str());
            c.set("osc_3_phase", phaseToVital(param(sp, "kParamInitialPhase", 180.0f) / 360.0f));
            c.set("osc_3_random_phase", 0.0f);
        }
        else if (flag(sub, "kParamEnable", false))
        {
            c.note("conflict: Serum 2 sub oscillator dropped (Vital's third oscillator is taken by oscillator 3)");
        }

        const json noise = patch.plainParams("Oscillator3");
        if (flag(noise, "kParamEnable", false))
        {
            c.set("sample_on", 1.0f);
            float level = 0.0f, destination = 0.0f;
            routing(c, patch, 3, param(noise, "kParamVolume", 0.5625f), "noise oscillator", level, destination);
            c.set("sample_level", level);
            c.set("sample_destination", destination);
            c.set("sample_pan", param(noise, "kParamPan", 0.0f) / 50.0f);
            c.set("sample_loop", 1.0f);

            const json nm = patch.module("Oscillator3");
            auto it = nm.find("NoiseOsc3");
            if (it != nm.end() && it->is_object())
            {
                auto ref = it->find("relativePathToNoiseSample");
                if (ref != it->end() && ref->is_string())
                    c.sampleRef = ref->get<std::string>();
            }
        }
    }

    inline void convertEnvelopes(Ctx& c, const Patch& patch)
    {
        for (int src = 0; src < 4; ++src)
        {
            const int slot = src + 1;
            const std::string pfx = "env_" + std::to_string(slot);
            const json pp = patch.plainParams("Env" + std::to_string(src));

            const float attack  = param(pp, "kParamAttack",  serum_tables::s2Default("Env", "kParamAttack", 0.005f));
            const float decay   = param(pp, "kParamDecay",   serum_tables::s2Default("Env", "kParamDecay", 2.0f));
            const float release = param(pp, "kParamRelease", serum_tables::s2Default("Env", "kParamRelease", 0.075f));
            const float hold    = param(pp, "kParamHold",    0.0f);
            const float sustain = param(pp, "kParamSustain", serum_tables::s2Default("Env", "kParamSustain", 1.0f));

            // Serum 2 stores seconds; Vital stores seconds ** (1/4).
            c.set(pfx + "_attack",  std::pow(std::max(attack, 0.0f), 0.25f));
            c.set(pfx + "_hold",    std::min(serum_tables::kEnvHoldMax, std::pow(std::max(hold, 0.0f), 0.25f)));
            c.set(pfx + "_decay",   std::pow(std::max(decay, 0.0f), 0.25f));
            c.set(pfx + "_release", std::pow(std::max(release, 0.0f), 0.25f));
            c.set(pfx + "_sustain", sustain);

            const bool amp = (slot == 1);
            const char* keys[3] = { "kParamCurve1", "kParamCurve2", "kParamCurve3" };
            const char* vitalKeys[3] = { "attack_power", "decay_power", "release_power" };
            for (int i = 0; i < 3; ++i)
            {
                const float curve = param(pp, keys[i], serum_tables::s2Default("Env", keys[i], 50.0f)) / 100.0f;
                c.set(pfx + "_" + vitalKeys[i],
                      envPower(curve, std::strcmp(vitalKeys[i], "attack_power") == 0, amp));
            }
        }
    }

    /// A filter slot's static parameters plus the VAR-derived extras, written
    /// in the reference's order.  Unknown types fall back to the reference's
    /// own "unsupported" placeholder (analog 12 dB LP with a zero mix hint).
    inline void convertFilter(Ctx& c, const Patch& patch, int src, int slot)
    {
        namespace flt = fxp2vital::flt;
        const std::string pfx = "filter_" + std::to_string(slot);
        const json pp = patch.plainParams("VoiceFilter" + std::to_string(src));

        const bool enabled = flag(pp, "kParamEnable", false);
        c.set(pfx + "_on", enabled ? 1.0f : 0.0f);
        if (!enabled) return;

        const float cutoff = fxp2vital::serumCutoffToNote(param(pp, "kParamFreq", 1.0f));
        c.set(pfx + "_cutoff", cutoff);
        c.set(pfx + "_resonance", param(pp, "kParamReso", 10.0f) / 100.0f);
        c.set(pfx + "_drive", 20.0f * param(pp, "kParamDrive", 0.0f) / 100.0f);
        c.set(pfx + "_mix", param(pp, "kParamWet", 100.0f) / 100.0f);
        c.set(pfx + "_filter_input", 0.0f);
        c.set(pfx + "_keytrack", param(pp, "kParamKeyTrack", 0.0f) / 100.0f);

        // kParamType is absent when the filter sits at its default, which the
        // reference spells "MgL12" (a Moog-style 24 dB ladder).
        std::string typeName = text(pp, "kParamType");
        if (typeName.empty()) typeName = "MgL12";
        const float var = param(pp, "kParamVar", 0.0f) / 100.0f;
        const serum_tables::S2FilterTarget* target = serum_tables::s2FilterTarget(typeName.c_str());

        if (target == nullptr)
        {
            c.set(pfx + "_model", 0.0f);
            c.set(pfx + "_style", 0.0f);
            c.set(pfx + "_mix", 0.0f);
            c.note("unsupported: Serum 2 filter '" + typeName +
                   "' has no Vital filter counterpart; analog 12 dB low-pass placeholder "
                   "(mix hint 0 keeps the sound dry)");
            return;
        }

        flt::applyS2FilterTarget(c, pfx, *target, var, cutoff);

        if (std::strcmp(target->fidelity, "exact") != 0 && target->note[0] != '\0')
            c.note(std::string(target->fidelity) + ": filter '" + typeName + "' -> " + target->note);
    }

    inline void convertLfos(Ctx& c, const Patch& patch)
    {
        json lfoArray = json::array();
        for (int src = 0; src < 8; ++src)
        {
            const std::string name = "LFO" + std::to_string(src);
            const json module = patch.module(name);
            const json pp = patch.plainParams(name);
            const LfoSettings settings = lfoSettings(pp);

            const std::string kind = text(pp, "kParamType");
            if (!kind.empty() && kind != "Path")
                c.note("approximation: LFO " + std::to_string(src + 1) + " is a Serum 2 '" + kind +
                       "' generator; converted as a shaped LFO");

            serum::LfoRaw shape;
            lfoShape(module, settings, shape);
            lfoArray.push_back(fxp2vital::lfoToVital(shape, "Serum LFO " + std::to_string(src + 1),
                                                    /*invertY=*/true, /*closeLoop=*/false));

            const float rate = param(pp, "kParamRate", serum_tables::s2Default("LFO", "kParamRate", 6.25f));
            // both modes store 100 * knob**4
            const float rateNorm = juce::jlimit(0.0f, 1.0f, std::pow(std::max(rate, 0.0f) / 100.0f, 0.25f));
            applyLfoSettings(c, src + 1, settings, rateNorm);

            const float rise = param(pp, "kParamRise", 0.0f);
            if (rise != 0.0f) c.set("lfo_" + std::to_string(src + 1) + "_fade_time", std::min(4.0f, rise));
            const float delay = param(pp, "kParamDelay", 0.0f);
            if (delay != 0.0f) c.set("lfo_" + std::to_string(src + 1) + "_delay_time", std::min(4.0f, delay));
            if (pp.count("kParamPhase") != 0)
                c.set("lfo_" + std::to_string(src + 1) + "_phase",
                      std::fmod(param(pp, "kParamPhase", 0.0f) / 360.0f, 1.0f));
        }
        if (!patch.plainParams("LFO8").empty() || !patch.plainParams("LFO9").empty())
            c.note("unsupported: Serum 2 LFOs 9-10 have no Vital counterpart and were dropped");

        c.lfos = lfoArray;
    }

    inline void convertMacrosAndGlobal(Ctx& c, const Patch& patch)
    {
        for (int src = 0; src < 4; ++src)
        {
            const std::string name = "Macro" + std::to_string(src);
            const json pp = patch.plainParams(name);
            c.set("macro_control_" + std::to_string(src + 1), param(pp, "kParamValue", 0.0f) / 100.0f);

            const json m = patch.module(name);
            auto it = m.find("name");
            if (it != m.end() && it->is_string())
            {
                const std::string v = it->get<std::string>();
                const size_t a = v.find_first_not_of(" \t\r\n");
                const size_t b = v.find_last_not_of(" \t\r\n");
                if (a != std::string::npos) c.macroNames[(size_t)src] = v.substr(a, b - a + 1);
            }
        }
        for (int src = 4; src < 8; ++src)
        {
            if (!patch.plainParams("Macro" + std::to_string(src)).empty())
            {
                c.note("approximation: macros 5-8 have no live controls; auxiliary uses are frozen at saved values");
                break;
            }
        }

        const json g = patch.plainParams("Global0");
        const float poly = param(g, "kParamPolyCount", 0.0f);
        if (poly != 0.0f) c.set("polyphony", juce::jlimit(1.0f, 32.0f, poly));
        if (flag(g, "kParamMonoToggle", false))
        {
            c.set("polyphony", 1.0f);
            c.set("legato", flag(g, "kParamLegato", false) ? 1.0f : 0.0f);
        }
        const float porta = param(g, "kParamPortamentoTime", 0.0f);
        if (porta != 0.0f)
            c.set("portamento_time", std::max(-10.0f, std::log2(std::max(1e-3f, porta))));
        const float bend = param(g, "kParamBendRangeUp", 0.0f);
        if (bend != 0.0f) c.set("pitch_bend_range", std::abs(bend));
    }

    /// Serum 2 addresses its modulation targets semantically (module type +
    /// parameter name), so this is a straight walk over the ModSlot modules.
    inline void convertModulations(Ctx& c, const Patch& patch, int instrumentSlot = -1)
    {
        using namespace serum_tables;

        json modulations = json::array();
        auto addModulation = [&](const std::string& source, const std::string& dest,
                                 float amount, bool bipolar) -> int
        {
            if (modulations.size() >= 64) return -1;
            const int index = (int)modulations.size() + 1;
            json m;
            m["source"] = source;
            m["destination"] = dest;
            modulations.push_back(m);
            c.set("modulation_" + std::to_string(index) + "_amount", amount);
            c.set("modulation_" + std::to_string(index) + "_bipolar", bipolar ? 1.0f : 0.0f);
            return index;
        };

        // A single destination cannot be shared by Serum's oscillator C and Sub.
        // Keep the same ownership as convertSubAndNoise, including disabled C.
        const bool subInThird = flag(patch.plainParams("Oscillator4"), "kParamEnable", false)
                             && !flag(patch.plainParams("Oscillator2"), "kParamEnable", false);
        // the reference walks ModSlot names sorted by (length, name)
        std::vector<std::string> names;
        for (auto it = patch.state.begin(); it != patch.state.end(); ++it)
            if (it.key().compare(0, 7, "ModSlot") == 0) names.push_back(it.key());
        std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b)
        {
            if (a.size() != b.size()) return a.size() < b.size();
            return a < b;
        });

        // When a bank cannot be loaded, all its fallback oscillators may
        // start at zero and rely entirely on saved macro positions. Preserve
        // those levels only if there is no other active level or live gate.
        bool macroOnly = instrumentSlot < 0;
        for (const auto* voice : { "osc_1", "osc_2", "osc_3", "sample" })
            if (c.get(std::string(voice) + "_on") > 0.5f && c.get(std::string(voice) + "_level") > 0)
                macroOnly = false;
        if (macroOnly)
            for (const auto& name : names)
            {
                const auto& mod = patch.module(name);
                const auto src = mod.find("source");
                if (text(mod, "destModuleTypeString") == "Oscillator"
                    && text(mod, "destModuleParamName") == "kParamVolume"
                    && src != mod.end() && src->is_array() && !src->empty()
                    && src->at(0).is_number() && *serum_tables::s2SourceName(src->at(0).get<int>()))
                    macroOnly = false;
            }
        std::map<std::string, float> frozenLevels;
        for (const auto& name : names)
        {
            auto sit = patch.state.find(name);
            if (sit == patch.state.end() || !sit->is_object()) continue;
            const json& slot = *sit;

            auto srcIt = slot.find("source");
            if (srcIt == slot.end() || !srcIt->is_array() || srcIt->empty()) continue;

            const int sourceId = srcIt->at(0).is_number() ? srcIt->at(0).get<int>() : 0;
            const int auxId = (srcIt->size() > 1 && srcIt->at(1).is_number())
                            ? srcIt->at(1).get<int>() : 0;

            // A sampled instrument may be silent until macro 5-8 opens it.
            // Retain the saved snapshot for simple unipolar level routes only.
            if ((instrumentSlot >= 0 || macroOnly) && sourceId >= 29 && sourceId <= 32 && auxId == 0
                && text(slot, "destModuleTypeString") == "Oscillator"
                && text(slot, "destModuleParamName") == "kParamVolume")
            {
                const auto pp = patch.plainParams(name);
                const float id = param(slot, "destModuleID", 0);
                if (id >= 0 && id <= 4 && id == (int)id && !flag(pp, "kParamBipolar", false)
                    && (id == instrumentSlot || (macroOnly && !(id == 2 && subInThird)
                                                           && !(id == 4 && !subInThird))))
                {
                    const auto target = id == instrumentSlot || id == 3 ? std::string("sample")
                                      : "osc_" + std::to_string(id == 4 ? 3 : (int)id + 1);
                    if (c.get(target + "_on") < 0.5f) continue;
                    const auto macro = patch.plainParams("Macro" + std::to_string(sourceId - 25));
                    frozenLevels[target + "_level"] += juce::jlimit(0.0f, 1.0f, param(macro, "kParamValue", 0) / 100.0f)
                                                      * param(pp, "kParamAmount", 0) / 100.0f;
                    c.notef("approximation: macro %d frozen into %s level", sourceId - 24, target.c_str());
                    continue;
                }
            }

            const std::string source = serum_tables::s2SourceName(sourceId);
            if (source.empty())
            {
                if (sourceId >= 29 && sourceId <= 32)
                    c.note("unsupported: modulations from Serum 2 macros 5-8 dropped (Vital has 4 macros)");
                else if (sourceId >= 14 && sourceId <= 15)
                    c.note("unsupported: modulations from Serum 2 LFOs 9-10 dropped (Vital has 8 LFOs)");
                else if (const char* u = serum_tables::s2UnsupportedSource(sourceId))
                    c.note(std::string("unsupported: Serum 2 source '") + u +
                           "' has no Vital equivalent; routing dropped");
                else
                    c.notef("unknown: Serum 2 modulation source id %d not identified; routing dropped", sourceId);
                continue;
            }

            auto mtIt = slot.find("destModuleTypeString");
            auto pnIt = slot.find("destModuleParamName");
            const std::string moduleType = (mtIt != slot.end() && mtIt->is_string())
                                         ? mtIt->get<std::string>() : std::string();
            const std::string paramName  = (pnIt != slot.end() && pnIt->is_string())
                                         ? pnIt->get<std::string>() : std::string();
            int moduleIndex = 0;
            auto miIt = slot.find("destModuleID");
            if (miIt != slot.end() && miIt->is_number()) moduleIndex = miIt->get<int>();
            if (instrumentSlot >= 0 && ((moduleType == "Oscillator" && moduleIndex == 3)
                || (moduleType == "WTOsc" && moduleIndex == instrumentSlot)))
            {
                c.note("conflict: " + name + " dropped because its target was replaced by an instrument sample");
                continue;
            }
            if ((moduleType == "Oscillator" && moduleIndex == 4 && !subInThird)
                || ((moduleType == "Oscillator" || moduleType == "WTOsc") && moduleIndex == 2 && subInThird))
            {
                c.note("conflict: " + name + " skipped because its target does not own oscillator 3");
                continue;
            }
            const int n = moduleIndex + 1;

            // A target is normally one Vital parameter, but some Serum knobs are
            // read by several of them at once (the compressor's makeup is added
            // to all three band gains), so this is a list.
            std::vector<std::string> destinations;
            // Some targets only know where they went once the rack is converted:
            // a Serum EQ band lands on whichever Vital band was still free, so
            // `FXEQ@2.kParamGain1` is not answerable from a static table.  The
            // rack runs before this function now and records every write that
            // actually happened; a miss falls through to the table.
            const auto overrideIt = c.destOverrides.find(
                serum_tables::s2DestKey(moduleType.c_str(), moduleIndex, paramName.c_str()));
            float warpScale = 1.0f;
            if (moduleType == "WTOsc" && (paramName == "kParamWarp" || paramName == "kParamWarp2"))
            {
                const int stage = paramName == "kParamWarp" ? 1 : 2;
                if (moduleIndex < 0 || moduleIndex >= 3 || c.warp[moduleIndex].slot != stage)
                {
                    c.note("unsupported: modulation to oscillator " + std::to_string(n) +
                           " warp " + std::to_string(stage) + " skipped (slot not imported)");
                    continue;
                }
                warpScale = c.warp[moduleIndex].scale;
                destinations.push_back("osc_" + std::to_string(n) + "_distortion_amount");
            }
            else if (overrideIt != c.destOverrides.end())
            {
                destinations.push_back(overrideIt->second);   // already a final Vital name
            }
            else if (const auto* fan = serum_tables::s2FanOutEntry(moduleType.c_str(),
                                                                  paramName.c_str()))
            {
                for (const char* const* d = fan->vital; d != nullptr && *d != nullptr; ++d)
                    destinations.push_back(*d);
            }
            else
            {
                const char* tmpl = serum_tables::s2DestVital(moduleType.c_str(), paramName.c_str());
                if (tmpl == nullptr)
                {
                    c.note("unsupported: modulation destination " + moduleType + "." + paramName +
                           " has no Vital equivalent");
                    continue;
                }

                std::string destination;
                const std::string t = tmpl;
                if (instrumentSlot >= 0 && moduleType == "Oscillator" && moduleIndex == instrumentSlot)
                {
                    const auto leaf = t.substr(t.rfind('_') + 1);
                    if (leaf != "level" && leaf != "pan" && leaf != "transpose" && leaf != "tune")
                    {
                        c.note("unsupported: sample layer has no " + paramName + " modulation");
                        continue;
                    }
                    destination = "sample_" + leaf;
                }
                else if (moduleType == "Oscillator" && (n == 4 || n == 5))
                {
                    // Serum 2 slot 4 is the noise oscillator, slot 5 the sub.
                    const size_t first = t.find('_');
                    const std::string leaf = (first == std::string::npos) ? t : t.substr(t.find('_', first + 1) + 1);
                    destination = (n == 4 ? "sample_" : "osc_3_") + leaf;
                }
                else if (t == "lfo_{n}_rate")
                {
                    const bool hz = (n >= 1 && n <= 8) && c.lfoHzMode[(size_t)(n - 1)];
                    destination = "lfo_" + std::to_string(n) + (hz ? "_frequency" : "_tempo");
                }
                else
                {
                    destination = t;
                    const size_t pos = destination.find("{n}");
                    if (pos != std::string::npos) destination.replace(pos, 3, std::to_string(n));
                }
                destinations.push_back(destination);
            }

            bool anyValid = false;
            for (const auto& d : destinations)
            {
                if (serum_tables::vitalRange(d.c_str()) == nullptr)
                    c.note("unsupported: modulation destination '" + d +
                           "' is outside Vital's parameter set");
                else
                    anyValid = true;
            }
            if (!anyValid) continue;

            json params = json::object();
            auto ppIt = slot.find("plainParams");
            if (ppIt != slot.end() && ppIt->is_object()) params = *ppIt;

            float amount = param(params, "kParamAmount", 0.0f);
            if (std::abs(amount) < 1e-6f) continue;
            amount *= warpScale * serum_tables::s2AmountScale(moduleType.c_str(), paramName.c_str());
            const bool bipolar = flag(params, "kParamBipolar", false);

            std::string aux;
            if (auxId >= 29 && auxId <= 32)
            {
                // Dropping a multiplier silently applies the route at full depth.
                const auto macro = patch.plainParams("Macro" + std::to_string(auxId - 25));
                const float scale = juce::jlimit(0.0f, 1.0f, param(macro, "kParamValue", 0.0f) / 100.0f);
                amount *= scale;
                c.notef("approximation: auxiliary macro %d frozen at %.2f%%", auxId - 24, scale * 100.0f);
                if (std::abs(amount) < 1e-6f) continue;
            }
            else if (auxId != 0)
            {
                aux = serum_tables::s2SourceName(auxId);
                if (aux.empty())
                {
                    if (const char* u = serum_tables::s2UnsupportedSource(auxId))
                        c.note(std::string("approximation: aux source '") + u +
                               "' has no Vital counterpart; routing applied without it");
                    else
                        c.notef("unknown: Serum 2 aux source id %d not identified; routing applied without it",
                                auxId);
                }
            }

            const std::string vitalSrc = fxp2vital::tableGet(serum_tables::kSourceToVital, source);
            if (vitalSrc.empty())
            {
                c.note("unsupported: modulation source '" + source +
                       "' has no Vital counterpart; routing dropped");
                continue;
            }

            std::string vitalAux;
            if (!aux.empty())
            {
                vitalAux = fxp2vital::tableGet(serum_tables::kSourceToVital, aux);
                if (vitalAux.empty())
                    c.note("approximation: aux source '" + aux +
                           "' has no Vital counterpart; routing applied without it");
            }

            for (const auto& destination : destinations)
            {
                if (!vitalAux.empty())
                {
                    // Serum multiplies source by aux; Vital can modulate a
                    // routing's own amount, so the primary amount starts at zero
                    // and the aux drives it (an amount spans -1..1, hence the
                    // halving).  Each branch carries its own aux routing.
                    const int index = addModulation(vitalSrc, destination, 0.0f, bipolar);
                    if (index >= 0)
                        addModulation(vitalAux, "modulation_" + std::to_string(index) + "_amount",
                                      amount / 200.0f, false);
                }
                else
                {
                    addModulation(vitalSrc, destination, amount / 100.0f, bipolar);
                }
            }
        }

        for (const auto& trim : frozenLevels)
            c.set(trim.first, juce::jlimit(0.0f, 1.0f, c.get(trim.first) + trim.second));

        // vital's loader reads source and destination for every entry
        while (modulations.size() < 64)
        {
            json m;
            m["source"] = "";
            m["destination"] = "";
            modulations.push_back(m);
        }
        c.settings["modulations"] = modulations;
    }

    /// Serum 2 names its tables exactly the way Serum 1 does: a path to a .wav
    /// that lives outside the preset.  The newer S2 tables sit in a "S2 Tables"
    /// folder inside the same Tables root, while the reference still leads with
    /// the Serum 1 layout ("/Analog/Basic Mg.wav"), so that prefix goes back on.
    /// Measured over the library: 1313 references in 626 presets, every one of
    /// them present on disk.
    ///
    /// Without this the oscillator names a table and gets none - Vital keeps
    /// whatever the previous preset left in the creators the array never reaches,
    /// so a Serum 2 preset sounded like whichever preset came before it.
    inline void convertWavetables(Ctx& c, const fxp2vital::RefResolver& refs,
                                  std::vector<std::string>* missing)
    {
        c.settings["wavetables"] = fxp2vital::threeSlotWavetables(
            refs, c.wavetableRefs[0].c_str(), c.wavetableRefs[1].c_str(),
            c.wavetableRefs[2].c_str(), missing);
    }

    inline int loadInstrument(Ctx& c, const Patch& patch, const juce::File& library, json& sample,
                              instrument::BankTrial* trial = nullptr)
    {
        std::vector<std::pair<float, int>> choices;
        const bool noise = c.get("sample_on") > 0.5f;
        for (int i = 0; i < 3; ++i)
        {
            const auto kind = patch.oscType(i);
            if (kind != "kOsc_Sample" && kind != "kOsc_MultiSample") continue;
            const auto pp = patch.plainParams("Oscillator" + std::to_string(i));
            if (!flag(pp, "kParamEnable", i == 0)) continue;
            const auto pfx = "osc_" + std::to_string(i + 1);
            bool required = false;
            for (int j = 0; j < 3; ++j)
            {
                const int type = (int)c.get("osc_" + std::to_string(j + 1) + "_distortion_type");
                required |= (vital::SynthOscillator::isFirstModulation(type)
                            && vital::ProducersModule::getFirstModulationIndex(j) == i)
                         || (vital::SynthOscillator::isSecondModulation(type)
                            && vital::ProducersModule::getSecondModulationIndex(j) == i);
            }
            if (required || (noise && c.get("sample_level") > 0.0f
                              && c.get("sample_level") >= c.get(pfx + "_level")))
            {
                c.notef("conflict: oscillator %d %s kept as wavetable approximation to preserve %s",
                        i + 1, oscTypeLabel(kind).c_str(), required ? "FM/RM" : "noise");
                continue;
            }
            // Prefer a pitched zone map to an auxiliary one-shot. Use the
            // saved level to break ties and keep A/B/C order at equal levels.
            choices.emplace_back((kind == "kOsc_MultiSample" ? 2.0f : 0.0f) + c.get(pfx + "_level"), i);
        }
        std::stable_sort(choices.begin(), choices.end(), [](auto a, auto b) { return a.first > b.first; });
        int owner = -1;
        // Only try a larger bank after every ordinary candidate failed.
        // Keep the original ranking, including all FM/RM and noise exclusions.
        std::vector<std::pair<int, size_t>> retry;
        auto attempt = [&](int i, bool expanded, size_t note)
        {
            const auto kind = oscTypeLabel(patch.oscType(i));
            const auto pfx = "osc_" + std::to_string(i + 1);
            if (owner >= 0 && expanded) return;
            if (owner >= 0)
            {
                c.notef("conflict: oscillator %d %s kept as wavetable approximation (sample bank occupied)",
                        i + 1, kind.c_str());
                return;
            }
            std::string why;
            json bank;
            bool over = false;
            const int shift = juce::jlimit(-48, 48, (int)c.get(pfx + "_transpose"));
            if (expanded) trial->offer.replacesNoise = noise;
            if (!instrument::load(patch, library, i, shift, bank, why, trial, expanded, &over))
            {
                if (expanded)
                {
                    c.notes.at(note) = "unsupported: oscillator " + std::to_string(i + 1)
                        + " " + kind + " engine kept as wavetable approximation (" + why + ")";
                    return;
                }
                if (over && trial && trial->expand) retry.emplace_back(i, c.notes.size());
                c.notef("unsupported: oscillator %d %s engine kept as wavetable approximation (%s)",
                        i + 1, kind.c_str(), why.c_str());
                return;
            }
            if (expanded && trial->inspect)
            {
                owner = i; // Stop at the first eligible bank without assigning the sample slot.
                return;
            }
            if (expanded)
                c.notes.at(note) = "approximation: experimental whole sample bank ("
                    + std::to_string(trial->bytes) + " of 268435456 playback bytes)";
            if (noise) c.note("conflict: noise replaced by instrument sample (one sample bank)");
            sample = std::move(bank);
            owner = i;
            c.set(pfx + "_on", 0.0f);
            for (const auto* suffix : { "_level", "_pan", "_destination", "_transpose", "_tune" })
                c.set(std::string("sample") + suffix, c.get(pfx + suffix));
            c.set("sample_on", 1.0f);
            c.set("sample_keytrack", 1.0f);
            c.set("sample_loop", 0.0f);
            c.set("sample_random_phase", 0.0f);
            c.notef("approximation: oscillator %d %s loaded in sampler (one-shot, no per-layer warp or unison)",
                    i + 1, kind.c_str());
            if (kind == "MultiSample")
                c.notef("approximation: %d zones at velocity 96, first round robin, no per-region tuning or envelopes",
                        (int)sample.at("zones").size());
        };
        for (const auto& choice : choices) attempt(choice.second, false, 0);
        if (owner < 0)
            for (const auto& entry : retry) attempt(entry.first, true, entry.second);
        return owner;
    }

    /// Whole preset: module order mirrors the reference (oscillators, sub and
    /// noise, envelopes, filters, LFOs, macros and global, FX, modulations).
    inline Ctx convert(const Patch& patch,
                       const fxp2vital::LibraryRoots& roots = {},
                       std::vector<std::string>* missing = nullptr,
                       instrument::BankTrial* trial = nullptr)
    {
        Ctx c;
        const fxp2vital::RefResolver refs(roots,
                                          fxp2vital::Prefixes::tablesOnly({ "S2 Tables/" }));

        // ---- master volume ----
        // The knob is a trim around the shipped library's own norm, so a typical
        // preset lands where the Serum 1 path already lands (the engine default)
        // and the relative level between presets survives.  See kMasterReference.
        {
            const json g = patch.plainParams("Global0");
            const float master = param(g, "kParamMasterVolume",
                                       serum_tables::s2Default("Global", "kParamMasterVolume", 0.25f));
            const float mdb = juce::jlimit(kMasterTrimMinDb, kMasterTrimMaxDb,
                                           masterDb(std::max(master, 1e-3f))
                                               - masterDb(kMasterReference));
            c.set("volume", dbToVolume(-6.02f + mdb));
        }

        convertOscillators(c, patch);
        convertWavetables(c, refs, missing);
        convertSubAndNoise(c, patch);
        resolveWarpCycle(c, patch);
        convertEnvelopes(c, patch);
        convertFilter(c, patch, 0, 1);
        convertFilter(c, patch, 1, 2);
        convertLfos(c, patch);
        convertMacrosAndGlobal(c, patch);
        // The racks run before the modulations, not after.  Which Vital band a
        // Serum EQ band occupies is decided while the rack is converted (a peak
        // takes the middle band when it is free and falls back to a shelf when
        // it is not), so the slots that name `FXEQ.kParamGain1` can only be
        // resolved from what the rack actually wrote - see Ctx::destOverrides.
        // Nothing in the rack conversion reads modulation state, and settings is
        // a key-sorted object, so only the order of the notes changes.
        s2fx::convertFxRacks(patch, c);

        c.settings["lfos"] = c.lfos;

        // ---- noise oscillator's sample ----
        // Serum's noise is a loaded .wav, and Vital's equivalent is its sample
        // layer.  `sampleRef` used to be collected and then dropped on the floor,
        // so every Serum 2 preset that used the noise oscillator came out with
        // sample_on = 1 and an empty sample - i.e. silent.  462 presets in the
        // factory library name one, and none of them live in the Serum 2 pack
        // (it has no Noises folder), which is what the fallback root is for.
        json sample = { { "name", "" }, { "length", 0 },
                        { "sample_rate", 44100 }, { "samples", "" } };
        if (! c.sampleRef.empty())
        {
            bool amb = false;
            const auto f = refs.find(juce::String(c.sampleRef), true, &amb);
            if (f.existsAsFile())
            {
                fxp2vital::sampleToJson(f, f.getFileNameWithoutExtension(), sample);
            }
            else
            {
                if (missing != nullptr)
                    missing->push_back((amb ? std::string(fxp2vital::kAmbiguousPrefix)
                                            : std::string()) + c.sampleRef);
                c.note("approximation: noise sample '" + c.sampleRef
                       + (amb ? "' matches more than one file; the noise oscillator was turned off"
                              : "' not found; the noise oscillator was turned off"));
            }
        }
        // A sample Vital cannot decode would leave the layer silent anyway, so
        // report the dropped oscillator rather than pretend it is playing.
        if (c.get("sample_on") > 0.5f && sample["length"].get<int>() <= 0)
        {
            c.set("sample_on", 0.0f);
            if (c.sampleRef.empty())
                c.note("approximation: noise oscillator dropped (no sample named)");
        }
        const int instrumentSlot = loadInstrument(c, patch, roots.boundary, sample, trial);
        convertModulations(c, patch, instrumentSlot);
        c.settings["sample"] = std::move(sample);

        // Vital always writes these two; a fourth random_values entry corrupts
        // its loader, so exactly three of each.
        const json tri = { { "name", "Triangle" }, { "num_points", 3 },
                           { "points", json::array({ 0.0, 1.0, 0.5, 0.0, 1.0, 1.0 }) },
                           { "powers", json::array({ 0.0, 0.0, 0.0 }) },
                           { "smooth", false } };
        c.settings["custom_warps"] = json::array({ tri, tri, tri });
        c.settings["random_values"] = json::array({ json{ { "seed", 0 } },
                                                    json{ { "seed", 0 } },
                                                    json{ { "seed", 0 } } });
        return c;
    }
}
