#pragma once
#include "OfflineEngine.h"
#include "sample_source.h"
#include "wavetable.h"
#include "modulation_connection_processor.h"
#include <array>
#include <cstring>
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
struct AnalysisSnapshot
{
    json controls, mods, lfos, tuning;
    std::unique_ptr<vital::Sample::Bank> sample;
    using Tables = std::array<RenderedTable, vital::kNumOscillators>;
    explicit AnalysisSnapshot (Tables& buffers) : tables (buffers) {}
    Tables& tables;
    int bankVersion = -1;
    bool ready = false;

    void captureControls (SynthBase& src)
    {
        for (auto& item : src.getControls()) controls[item.first] = item.second->value();
        for (int i = 0; i < vital::kMaxModulationConnections; ++i)
        {
            auto* link = src.getModulationBank().atIndex (i);
            json m {{"source", link->source_name}, {"destination", link->destination_name}};
            auto* line = link->modulation_processor->lineMapGenerator();
            if (! line->linear()) m["line_mapping"] = line->stateToJson();
            mods.push_back (std::move (m));
        }
        for (int i = 0; i < vital::kNumLfos; ++i)
            lfos.push_back (src.getLfoSource (i)->stateToJson());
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
