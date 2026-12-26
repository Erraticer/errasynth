#pragma once

#include "sample_source.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <vector>

namespace osundo
{
// An undo step owns only the original-rate PCM. The much larger playback
// pyramids can expire as soon as the engine and its readers release them.
// Access to live is confined to the serialized editor/undo path.
class Clip
{
    using Sample = vital::Sample;
    using Data = Sample::SampleData;

public:
    explicit Clip (const std::shared_ptr<Data>& data)
        : live (data), frames (data->length), rate (data->sample_rate), stereo (data->stereo)
    {
        // Imports generally came from Vital's PCM16 representation. Keep that
        // compact form only when the engine's own decoder reproduces every bit.
        // Recorded, floating-point and out-of-range samples stay lossless.
        const auto* left = data->left_buffers[Sample::kUpsampleTimes].get() + Sample::kBufferSamples;
        const auto* right = stereo ? data->right_buffers[Sample::kUpsampleTimes].get() + Sample::kBufferSamples : nullptr;
        packed.resize ((size_t) frames * (stereo ? 2 : 1));
        if (! encode (left, packed.data()) || (right && ! encode (right, packed.data() + frames)))
        {
            std::vector<int16_t>().swap (packed);
            raw.assign (left, left + frames);
            if (right) raw.insert (raw.end(), right, right + frames);
        }
    }

    size_t bytes() const
    {
        return sizeof (*this) + packed.capacity() * sizeof (int16_t) + raw.capacity() * sizeof (float);
    }

    std::shared_ptr<Data> current() const { return live.lock(); }

    bool sameAudio (const Clip& other) const
    {
        return frames == other.frames && rate == other.rate && stereo == other.stereo
            && packed == other.packed && raw == other.raw;
    }

    std::shared_ptr<Data> materialise (std::unique_ptr<Sample>& scratch) const
    {
        if (auto data = current()) return data;
        std::vector<float> decoded;
        if (! packed.empty())
        {
            decoded.resize (packed.size());
            vital::utils::pcmToFloatData (decoded.data(), packed.data(), (int) packed.size());
        }
        const auto* pcm = packed.empty() ? raw.data() : decoded.data();
        if (! scratch) scratch = std::make_unique<Sample>();
        scratch->loadSample (pcm, stereo ? pcm + frames : nullptr, frames, rate);
        const Sample::BankRead bank (*scratch);
        auto data = bank->data.front();
        if (data->length != frames || data->sample_rate != rate || data->stereo != stereo)
            throw std::runtime_error ("Incomplete undo sample");
        live = data;
        return data;
    }

private:
    bool encode (const float* input, int16_t* dst) const
    {
        float check[1024];
        for (int pos = 0; pos < frames; pos += 1024)
        {
            const int count = std::min (1024, frames - pos);
            for (int i = pos; i < pos + count; ++i)
            {
                const float scaled = input[i] * 32767.0f;
                if (! (scaled >= -32768.0f && scaled <= 32767.0f)) return false;
                dst[i] = (int16_t) std::round (scaled);
            }
            vital::utils::pcmToFloatData (check, dst + pos, count);
            if (std::memcmp (input + pos, check, (size_t) count * sizeof (float)) != 0) return false;
        }
        return true;
    }

    mutable std::weak_ptr<Data> live;
    int frames, rate;
    bool stereo;
    std::vector<int16_t> packed;
    std::vector<float> raw;
};

struct SampleState
{
    using Sample = vital::Sample;
    using ClipPtr = std::shared_ptr<const Clip>;
    std::string name;
    std::vector<Sample::Zone> zones;
    std::vector<ClipPtr> clips;

    static bool sameZone (const Sample::Zone& a, const Sample::Zone& b)
    {
        // Derived playback windows are rebuilt on publication.
        const auto& x = a.edit;
        const auto& y = b.edit;
        return a.name == b.name && a.low_key == b.low_key && a.high_key == b.high_key
            && a.root == b.root && a.gain == b.gain
            && a.fine_tune_cents == b.fine_tune_cents && a.pan_offset == b.pan_offset
            && x.in == y.in && x.out == y.out
            && x.fade_in == y.fade_in && x.fade_out == y.fade_out && x.level_db == y.level_db
            && x.curve_in == y.curve_in && x.curve_out == y.curve_out;
    }

    bool matches (const Sample::Bank& bank, const std::string& label) const
    {
        if (name != label || zones.size() != bank.zones.size()) return false;
        for (size_t i = 0; i < zones.size(); ++i)
            if ((clips[i] ? clips[i]->current() : bank.silent) != bank.data[i]
                || ! sameZone (zones[i], bank.zones[i]))
                return false;
        return true;
    }

    // Re-import may allocate fresh playback data for identical PCM. Compare
    // each pair of shared clips once, only for otherwise identical imports.
    bool sameContent (const SampleState& other) const
    {
        if (name != other.name || zones.size() != other.zones.size()) return false;
        std::map<const Clip*, std::set<const Clip*>> checked;
        for (size_t i = 0; i < zones.size(); ++i)
        {
            if (! sameZone (zones[i], other.zones[i])) return false;
            const auto* a = clips[i].get();
            const auto* b = other.clips[i].get();
            if (a == b) continue;
            if (! a || ! b) return false;
            if (checked[a].insert (b).second && ! a->sameAudio (*b)) return false;
        }
        return true;
    }

    static std::shared_ptr<const SampleState> capture (Sample& sample,
                                                       const std::shared_ptr<const SampleState>& previous)
    {
        const Sample::BankRead view (sample);
        const auto& bank = *view.operator->();
        const auto label = sample.getName();
        if (previous && previous->matches (bank, label)) return previous;

        auto state = std::make_shared<SampleState>();
        state->name = label;
        state->zones = bank.zones;
        // Identity comes from pinned immutable PCM, never a path, a name
        // or a version counter. Split regions may reference the same clip.
        std::map<const Sample::SampleData*, ClipPtr> known;
        if (previous)
            for (const auto& clip : previous->clips)
                if (clip)
                    if (auto data = clip->current()) known.emplace (data.get(), clip);
        for (const auto& data : bank.data)
        {
            if (data == bank.silent)
            {
                state->clips.push_back (nullptr);
                continue;
            }
            auto& clip = known[data.get()];
            if (! clip) clip = std::make_shared<Clip> (data);
            state->clips.push_back (clip);
        }
        return state;
    }

    // A null result means the live sample already matches, including its
    // geometry. A parameter undo must leave the selected zone and PCM alone.
    std::unique_ptr<Sample::Bank> prepare (Sample& sample) const
    {
        {
            const Sample::BankRead view (sample);
            if (matches (*view.operator->(), sample.getName())) return {};
        }
        auto next = std::make_unique<Sample::Bank>();
        next->zones = zones;
        std::unique_ptr<Sample> scratch;
        for (const auto& clip : clips)
            next->data.push_back (clip ? clip->materialise (scratch) : nullptr);
        return next;
    }

    size_t metadataBytes() const
    {
        size_t size = sizeof (*this) + name.size() + clips.capacity() * sizeof (ClipPtr)
                      + zones.capacity() * sizeof (Sample::Zone);
        for (const auto& zone : zones) size += zone.name.size();
        return size;
    }
};
}
