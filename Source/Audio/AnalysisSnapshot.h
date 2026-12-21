#pragma once
#include "OfflineEngine.h"
#include "ControlSnapshot.h"
#include "sample_source.h"
#include "wavetable.h"
#include "modulation_connection_processor.h"
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

namespace erra_analysis
{
// The audio engine only needs the rendered table. Retain no pointer into
// the editor, including when an edit replaces a table with the same frame count.
struct RenderedTable
{
    using Table = vital::Wavetable;
    int frames = 0;
    float ratio = 0, rate = 0;
    bool shepard = false;
    std::vector<unsigned char> bytes;

    void capture (Table& table)
    {
        const auto& d = *table.getAllData();
        frames = d.num_frames;
        ratio = d.frequency_ratio;
        rate = d.sample_rate;
        shepard = table.isShepardTable();
        bytes.resize ((size_t) frames * (sizeof d.wave_data[0] + sizeof d.frequency_amplitudes[0]
                                     + sizeof d.normalized_frequencies[0] + sizeof d.phases[0]));
        auto* ptr = bytes.data();
        auto copy = [&] (const auto& array) {
            const auto n = frames * sizeof array[0];
            std::memcpy (ptr, array.get(), n);
            ptr += n;
        };
        copy (d.wave_data);
        copy (d.frequency_amplitudes);
        copy (d.normalized_frequencies);
        copy (d.phases);
    }

    void apply (Table& table) const
    {
        table.setNumFrames (frames);
        table.setFrequencyRatio (ratio);
        table.setSampleRate (rate);
        table.setShepardTable (shepard);
        const auto& d = *table.getAllData();
        auto* ptr = bytes.data();
        auto copy = [&] (const auto& array) {
            const auto n = frames * sizeof array[0];
            std::memcpy (array.get(), ptr, n);
            ptr += n;
        };
        copy (d.wave_data);
        copy (d.frequency_amplitudes);
        copy (d.normalized_frequencies);
        copy (d.phases);
    }
};

// Internal current-engine transfer, never a preset format. The same owner
// and rate are required before reusing a bank. Edits also bump bankVersion.
struct AnalysisSnapshot : erra::ControlSnapshot
{
    json tuning;
    std::unique_ptr<vital::Sample::Bank> sample;
    using Tables = std::array<RenderedTable, vital::kNumOscillators>;
    explicit AnalysisSnapshot (Tables& buffers) : tables (buffers) {}
    Tables& tables;
    int bankVersion = -1;
    bool ready = false;

    struct RenderTempo
    {
        double bpm = 120.0;
        bool useCapturedControl = false;
    };

    // Called under the callback lock after captureControls. Pattern transport
    // has a separate clock. Without a host, keep the same raw float as export.
    RenderTempo renderTempo (double hostBpm) const
    {
        if (std::isfinite (hostBpm) && hostBpm > 0.0 && hostBpm <= std::numeric_limits<float>::max())
            return { hostBpm, false };

        const auto it = controls.find ("beats_per_minute");
        if (it != controls.end() && it->is_number())
        {
            const double bps = it->get<double>();
            if (std::isfinite (bps) && bps >= 0.3333333 && bps <= 5.0)
                return { bps * 60.0, true };
        }
        return {};
    }

    void captureControls (SynthBase& src)
    {
        ControlSnapshot::captureControls (src);
        tuning = src.getTuning()->stateToJson();
        bankVersion = src.getSample()->getBankVersion();
    }

    void capture (SynthBase& src, int priorBank)
    {
        captureControls (src);
        auto* bank = src.getSample();
        if (bankVersion != priorBank) sample = bank->captureForAnalysis();
        for (int i = 0; i < vital::kNumOscillators; ++i)
            tables[i].capture (*src.getWavetable (i));
        ready = true;
    }

    void apply (OfflineEngine& dst)
    {
        LoadSave::loadControls (&dst, controls);
        LoadSave::loadModulations (&dst, mods);
        if (sample) dst.getSample()->applyForAnalysis (std::move (sample));
        for (int i = 0; i < vital::kNumOscillators; ++i)
            tables[i].apply (*dst.getWavetable (i));
        LoadSave::loadLfos (&dst, lfos);
        dst.checkOversampling();
        dst.getTuning()->jsonToState (tuning);
    }
};
}
