#pragma once
#include "Serum2Importer.h"
#include "Serum2Ctx.h"
#include "Serum2BankOffer.h"
#include "FxpVitalConverter.h"
#include <filesystem>
#include <sstream>
#include <array>
#include <map>
#include <cmath>
#include <cstdint>
#include <functional>

// Serum 2 instruments share one physical sample bank with the noise oscillator.
// Build an entire bank before transferring any controls or changing ownership.
namespace serum2::instrument
{
    namespace fs = std::filesystem;

    inline juce::File resolve(const juce::File& library, const std::string& ref)
    {
        if (library == juce::File() || ref.empty() || ref.size() > 4096
            || ref.find_first_of(":\r\n") != std::string::npos
            || ref.find('\0') != std::string::npos) return {};
        auto rel = ref;
        std::replace(rel.begin(), rel.end(), '\\', '/');
        if (rel.front() == '/') return {};
        const auto path = fs::u8path(rel).lexically_normal();
        if (path.empty() || (*path.begin() != "Samples" && *path.begin() != "Multisamples")) return {};
        std::error_code ec;
        const auto base = fs::canonical(fs::u8path(library.getFullPathName().toStdString()), ec);
        if (ec) return {};
        const auto file = fs::canonical(base / path, ec);
        if (ec || !fs::is_regular_file(file, ec)) return {};
        const auto inside = file.lexically_relative(base);
        if (inside.empty() || (*inside.begin() != "Samples" && *inside.begin() != "Multisamples")) return {};
        const auto utf8 = file.u8string();
        juce::File f(juce::String::fromUTF8(reinterpret_cast<const char*>(utf8.data()), (int)utf8.size()));
        return f.hasFileExtension("flac;wav;aif;aiff") ? f : juce::File();
    }

    struct Region
    {
        int lo = 0, hi = 127, root = 60, minVel = 0, maxVel = 127, seq = 1;
        int offset = 0, end = -1;
        float gain = 1.0f;
        std::string file;
    };

    // The embedded factory dialect is line-oriented, with sample= last.
    // Never execute directives or load an external definition from preset text.
    inline bool readRegion(const std::string& line, Region& r)
    {
        const auto sample = line.find("sample=");
        if (sample != std::string::npos) r.file = line.substr(sample + 7);
        std::istringstream fields(line.substr(0, sample));
        fields.imbue(std::locale::classic());
        for (std::string part; fields >> part;)
        {
            const auto pos = part.find('=');
            if (pos == std::string::npos) return false;
            const auto key = part.substr(0, pos);
            std::istringstream value(part.substr(pos + 1));
            value.imbue(std::locale::classic());
            if (key == "key") { value >> r.root; r.lo = r.hi = r.root; }
            else if (key == "lokey") value >> r.lo;
            else if (key == "hikey") value >> r.hi;
            else if (key == "pitch_keycenter") value >> r.root;
            else if (key == "lovel") value >> r.minVel;
            else if (key == "hivel") value >> r.maxVel;
            else if (key == "seq_position") value >> r.seq;
            else if (key == "offset") value >> r.offset;
            else if (key == "end") value >> r.end;
            else if (key == "volume")
            {
                float db = 0;
                value >> db;
                r.gain = std::pow(10.0f, juce::jlimit(-96.0f, 12.0f, db) / 20.0f);
            }
            else continue;
            if (!value || !value.eof()) return false;
        }
        return r.lo >= 0 && r.hi <= 127 && r.lo <= r.hi && r.root >= 0 && r.root <= 127
            && r.minVel >= 0 && r.maxVel <= 127 && r.minVel <= r.maxVel && r.seq >= 1
            && r.offset >= 0 && r.end >= -1;
    }

    inline bool parseMap(const json& block, int transpose, std::vector<Region>& out)
    {
        auto sfz = text(block, "embedded_sfz");
        auto ref = text(block, "sfzPathRelative");
        if (sfz.empty() || sfz.size() > 1048576 || ref.empty() || ref.size() > 4096
            || ref.find(':') != std::string::npos || ref.front() == '/' || ref.front() == '\\') return false;
        const std::string dir = "Multisamples/" + ref.substr(0, ref.find_last_of("/\\") + 1);
        std::istringstream input(sfz);
        Region group;
        std::array<bool, 128> occupied {};
        for (std::string line; std::getline(input, line);)
        {
            line.erase(0, line.find_first_not_of(" \t\r"));
            line.erase(line.find_last_not_of(" \t\r") + 1);
            if (line.empty() || line.compare(0, 2, "//") == 0) continue;
            if (line.size() > 8192) return false;
            if (line.compare(0, 7, "<group>") == 0)
            {
                group = {};
                if (!readRegion(line.substr(7), group)) return false;
                continue;
            }
            if (line.compare(0, 8, "<region>") != 0) return false;
            Region r = group;
            if (!readRegion(line.substr(8), r) || r.file.empty()
                || r.file.front() == '/' || r.file.front() == '\\') return false;
            if (r.minVel > 96 || r.maxVel < 96 || r.seq != 1) continue;
            r.file = dir + r.file;
            // The engine chooses a zone by played key, before sample_transpose.
            r.lo = std::max(0, r.lo - transpose);
            r.hi = std::min(127, r.hi - transpose);
            if (r.lo > r.hi) continue;
            bool overlap = false;
            for (int key = r.lo; key <= r.hi; ++key) overlap |= occupied[key];
            if (overlap) continue;
            for (int key = r.lo; key <= r.hi; ++key) occupied[key] = true;
            out.push_back(std::move(r));
        }
        return !out.empty();
    }

    // Count every region, even if decoding reuses a file. Matches the shared
    // 2x prefix, two native/filtered pyramids and four guard floats per edge.
    // The budget covers PCM arrays, not the process working set.
    constexpr uint64_t playbackBytes(int frames, int channels)
    {
        uint64_t count = 2ull * frames + 8;
        for (;;)
        {
            count += 2ull * (frames + 8);
            if (frames < 4) break;
            frames = (frames + 1) / 2;
        }
        return count * channels * sizeof(float);
    }

    struct BankTrial
    {
        static constexpr uint64_t limit = 256ull * 1024 * 1024;
        std::function<bool()> cancelled;
        uint64_t bytes = 0;
        bool expand = false;
        bool inspect = false;
        BankOffer offer;
        const BankOffer* approved = nullptr;
    };

    inline bool load(const Patch& patch, const juce::File& library, int slot,
                     int transpose, json& bank, std::string& why,
                     BankTrial* trial = nullptr, bool retry = false, bool* overBudget = nullptr)
    {
        const std::string id = std::to_string(slot);
        const bool multi = patch.oscType(slot) == "kOsc_MultiSample";
        const auto& osc = patch.module("Oscillator" + id);
        const auto it = osc.find((multi ? "MultiSampleOsc" : "SampleOsc") + id);
        why = "missing or unsupported sample map";
        if (it == osc.end() || !it->is_object()) return false;
        const auto& block = *it;
        std::vector<Region> rows;
        if (multi)
        {
            if (!parseMap(block, transpose, rows)) return false;
        }
        else
        {
            Region r;
            auto ref = text(block, "samplePathRelative");
            if (ref.empty() || ref.front() == '/' || ref.front() == '\\') return false;
            r.file = "Samples/" + ref;
            r.root = (int)juce::jlimit(0.0f, 127.0f, param(block, "baseNote", 60));
            r.gain = juce::jlimit(0.0f, 4.0f, param(block, "gain", 1));
            r.offset = (int)juce::jlimit(0.0f, 1764000.0f, param(block, "trimHead", 0));
            r.end = (int)juce::jlimit(-1.0f, 1764000.0f, param(block, "trimTail", -1));
            rows.push_back(r);
        }
        // First validate the whole selection. parseMap assigns at least one
        // unused MIDI key per row, so at most 128 readers can be held here.
        // Keep the same handles for decoding and release them after use.
        struct Input
        {
            juce::String name;
            std::unique_ptr<juce::AudioFormatReader> reader;
            size_t first;
        };
        std::vector<Input> inputs;
        std::map<juce::String, size_t> firstUse;
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        constexpr int maxFrames = 1764000;
        constexpr int budget = 8 * 1024 * 1024; // decoded channel samples, including duplicates
        int remaining = budget;
        uint64_t bytes = 0;
        uint64_t encoded = 0;
        if (retry && (!trial || !multi)) return false;
        for (const auto& r : rows)
        {
            if (trial && trial->cancelled && trial->cancelled()) return false;
            const auto path = r.file.substr(0, 200);
            why = "unavailable sample: " + path;
            const auto f = resolve(library, r.file);
            if (f == juce::File()) return false;
            auto entry = firstUse.emplace(f.getFullPathName(), inputs.size());
            const auto first = entry.first->second;
            inputs.push_back({ f.getFileNameWithoutExtension(), nullptr, first });
            if (entry.second) inputs.back().reader.reset(formats.createReaderFor(f));
            const auto* reader = inputs[first].reader.get();
            why = "unsupported sample header: " + path;
            if (!reader || reader->numChannels < 1 || reader->numChannels > 2
                || !std::isfinite(reader->sampleRate) || reader->sampleRate < 1000
                || reader->sampleRate > 384000 || reader->lengthInSamples < 1) return false;
            if (reader->lengthInSamples > maxFrames)
            {
                why = "sample exceeds " + std::to_string(maxFrames) + " frames: " + path;
                return false;
            }
            const int frames = (int)reader->lengthInSamples;
            const int end = r.end < 0 || r.end >= frames ? frames : r.end + 1;
            if (r.offset >= end)
            {
                why = "empty sample range: " + path;
                return false;
            }
            const int cost = frames * (int)reader->numChannels;
            bytes += playbackBytes(frames, (int)reader->numChannels);
            // Base64 PCM16 per channel. Multi-zone state also writes the first
            // zone at top level for older readers.
            if (retry)
                encoded += 4ull * ((2ull * frames + 2) / 3) * reader->numChannels
                         * (inputs.size() == 1 && rows.size() > 1 ? 2 : 1);
            if (retry && bytes > BankTrial::limit)
            {
                why = "sample bank exceeds 256 MiB playback budget at zone " + std::to_string(inputs.size());
                return false;
            }
            if (!retry && cost > remaining)
            {
                if (overBudget) *overBudget = multi;
                why = "sample bank exceeds " + std::to_string(budget)
                    + " channel samples at zone " + std::to_string(inputs.size());
                return false;
            }
            remaining -= cost;
        }

        if (retry)
        {
            auto& offer = trial->offer;
            offer.playback = bytes;
            offer.encoded = encoded;
            offer.zones = (int)rows.size();
            offer.oscillator = slot + 1;
            if (trial->inspect) return true; // Header pass only for the large bank.
            if (trial->approved && !trial->approved->sameCostAndLayer(offer))
            {
                why = "sample bank changed since review";
                return false;
            }
        }
        json zones = json::array();
        for (size_t i = 0; i < rows.size(); ++i)
        {
            if (trial && trial->cancelled && trial->cancelled()) return false;
            const auto& r = rows[i];
            auto& input = inputs[i];
            json z = json::object();
            if (input.first == i)
            {
                why = "sample decode failed: " + r.file.substr(0, 200);
                if (!fxp2vital::sampleReaderToJson(*input.reader, input.name, z)) return false;
                input.reader.reset();
            }
            else
            {
                // Reuse encoded PCM only within this import. The same file can
                // be split across keys with different trim and gain settings.
                z = zones.at(input.first);
                z.erase("edit");
            }
            z["low_key"] = r.lo;
            z["high_key"] = r.hi;
            z["root"] = r.root;
            z["gain"] = r.gain;
            const int frames = z["length"].get<int>();
            const int end = r.end < 0 || r.end >= frames ? frames : r.end + 1;
            if (r.offset > 0 || end < frames)
                z["edit"] = { { "in", (float)r.offset / frames }, { "out", (float)end / frames } };
            zones.push_back(std::move(z));
        }
        if (retry) trial->bytes = bytes;
        bank = zones.at(0);
        if (multi)
        {
            bank["name"] = juce::String(text(block, "sfzPathRelative")).replaceCharacter('\\', '/')
                .fromLastOccurrenceOf("/", false, false).upToLastOccurrenceOf(".", false, false).toStdString();
            bank["zones"] = std::move(zones);
        }
        return true;
    }
}
