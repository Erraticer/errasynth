#pragma once
#include <juce_core/juce_core.h>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include "json/json.h"
#include "zstd.h"

// Reader for Xfer Serum 2 presets (.SerumPreset).
//
// Container (little-endian throughout):
//     "XferJson\0"   9 bytes
//     uint64         length of the JSON metadata header
//     bytes          JSON metadata (presetName, presetAuthor, tags, ...)
//     uint32         size of the payload once decompressed
//     uint32         payload encoding (2 == zstd)
//     bytes          zstd frame wrapping a CBOR document
//
// The CBOR document is a flat map of module name -> module state, e.g.
// "Env0", "LFO3", "Oscillator1", "VoiceFilter0", "ModSlot17", "FXRack0".
// Every module carries a `plainParams` entry which is either the string
// "default" or a map holding only the parameters that differ from their
// default -- absence therefore means "default", and the converter has to
// supply Serum's own defaults itself.
//
// Unlike Serum 1 the values here are already in real units (Hz, dB, seconds),
// so this path needs no denormalisation table.
//
// CBOR is decoded with the nlohmann json already vendored with vital
// (third_party/json/json.h, v3.1.2).  Note that 3.1.2 predates `contains()`;
// use `count()` as elsewhere in this codebase.

namespace serum2
{
    using json = nlohmann::json;

    constexpr const char* kMagic = "XferJson";
    constexpr size_t      kMagicSize = 9;            // incl. the trailing NUL
    constexpr uint32_t    kEncodingZstd = 2;

    struct Patch
    {
        json meta;              // the JSON metadata header
        json state;             // CBOR document: module name -> module state
        bool ok = false;
        juce::String error;

        // ---- module accessors --------------------------------------------------

        // A module's state, or a shared empty object when the preset has none.
        const json& module(const std::string& name) const
        {
            static const json empty = json::object();
            auto it = state.find(name);
            return (it != state.end() && it->is_object()) ? *it : empty;
        }

        bool hasModule(const std::string& name) const
        {
            auto it = state.find(name);
            return it != state.end() && it->is_object();
        }

        // Only the parameters that differ from their defaults.  `plainParams`
        // is either the string "default" (nothing to report) or a map.
        json plainParams(const std::string& name) const
        {
            const json& m = module(name);
            auto it = m.find("plainParams");
            return (it != m.end() && it->is_object()) ? *it : json::object();
        }

        // Serum 2 records which engine an oscillator slot uses.
        /// Which engine an oscillator is actually using.
        ///
        /// The selection is the oscillator's own `kParamType`.  `plainParams` holds only
        /// the parameters that differ from their defaults, and an oscillator slot's
        /// default engine is the wavetable one, so the key is absent exactly when the
        /// slot runs a wavetable - across the 1559 enabled oscillator slots of the
        /// factory library it never once appears carrying that value.
        ///
        /// The first version of this asked a different question - "which engine
        /// sub-block (`WTOsc0`, `MultiSampleOsc0`, ...) has a non-empty `plainParams`" -
        /// and answered differently.  The sub-blocks keep the parameters of engines the
        /// slot has been switched away from, and wavetable is the one tested first, so a
        /// leftover `WTOsc0` parameter pinned the answer to wavetable whatever the slot
        /// really ran.  The two rules agreed on 1404 of 1559 slots; of the 155 they
        /// disagreed on (9.9%), 57 really do run another engine but were called wavetable
        /// and therefore drew no note at all, 19 were named as an engine they do not run,
        /// and 8 more were named wrongly.  On oscillator 1 alone the real split is
        /// 448 wavetable, 101 multisample, 29 sample, 20 spectral and 21 granular.
        ///
        /// An engine this build has never heard of is returned as it came, so the note
        /// still names it rather than silently calling it wavetable.
        std::string oscType(int index) const
        {
            const json pp = plainParams("Oscillator" + std::to_string(index));
            auto it = pp.find("kParamType");
            return (it != pp.end() && it->is_string()) ? it->get<std::string>()
                                                       : std::string("kOsc_Wavetable");
        }

        /// A string out of the JSON metadata header, or empty when the key is
        /// absent or not a string.  The header is the only place these live:
        /// the CBOR body below it carries module state and nothing else.
        juce::String metaText (const char* key) const
        {
            auto it = meta.find(key);
            return (it != meta.end() && it->is_string()) ? juce::String(it->get<std::string>())
                                                         : juce::String();
        }

        juce::String presetName() const { return metaText("presetName"); }

        //  The header's two free-text fields, and they mean exactly what the
        //  slots in a Serum 1 .fxp mean: who made the patch, and what it is for.
        //  Across the 626 factory presets on this machine presetAuthor is
        //  present in every one of them (Audiotent, 7 SKIES, Steve Duda, ...)
        //  and presetDescription carries the one-line intent Serum 2 shows
        //  under the browser ("dark, detuned stereo bass").  The import path
        //  hands them to the state document as author / comments, which is the
        //  same pair the .fxp path fills - before this they were dropped, so a
        //  Serum 2 preset arrived with both fields blank.
        juce::String presetAuthor() const      { return metaText("presetAuthor"); }
        juce::String presetDescription() const { return metaText("presetDescription"); }
    };

    // ---- parameter helpers -----------------------------------------------------

    // A numeric plainParams entry, or `def` when the parameter is at its default.
    inline float param(const json& pp, const char* key, float def)
    {
        auto it = pp.find(key);
        return (it != pp.end() && it->is_number()) ? it->get<float>() : def;
    }

    // Same, for entries that may be a bool or a number.
    inline bool flag(const json& pp, const char* key, bool def)
    {
        auto it = pp.find(key);
        if (it == pp.end()) return def;
        if (it->is_boolean()) return it->get<bool>();
        if (it->is_number())  return it->get<float>() > 0.5f;
        return def;
    }

    // Same, for entries that are strings (unison stack, warp menu, ...).
    inline std::string text(const json& pp, const char* key)
    {
        auto it = pp.find(key);
        return (it != pp.end() && it->is_string()) ? it->get<std::string>() : std::string();
    }

    // An engine name as it should read inside a sentence.  Patch::oscType() answers in
    // Serum 2's own spelling (`kOsc_MultiSample`) because callers compare it against
    // those strings, and the prefix is only noise once the name is in a note.  Anything
    // unrecognised is passed through unchanged.
    inline std::string oscTypeLabel(const std::string& kind)
    {
        static const std::string prefix = "kOsc_";
        return kind.compare(0, prefix.size(), prefix) == 0 ? kind.substr(prefix.size()) : kind;
    }

    // ---- parsing ---------------------------------------------------------------

    inline bool parseBytes(const void* data, size_t size, Patch& out)
    {
        out.ok = false;
        const uint8_t* p = static_cast<const uint8_t*>(data);
        if (p == nullptr || size < kMagicSize + 16)
        {
            out.error = "file too small";
            return false;
        }
        if (std::memcmp(p, kMagic, kMagicSize) != 0)     // kMagicSize includes the NUL
        {
            out.error = "not a Serum 2 preset (no XferJson header)";
            return false;
        }

        size_t o = kMagicSize;
        uint64_t jsonLen = 0;
        std::memcpy(&jsonLen, p + o, 8); o += 8;
        if (o + jsonLen + 8 > size)
        {
            out.error = "metadata length out of range";
            return false;
        }

        try
        {
            out.meta = json::parse(std::string(reinterpret_cast<const char*>(p + o), (size_t)jsonLen));
        }
        catch (...)
        {
            out.error = "metadata is not valid JSON";
            return false;
        }
        o += (size_t)jsonLen;

        uint32_t declaredSize = 0, encoding = 0;
        std::memcpy(&declaredSize, p + o, 4); o += 4;
        std::memcpy(&encoding,     p + o, 4); o += 4;
        if (encoding != kEncodingZstd)
        {
            out.error = "payload encoding " + juce::String((int)encoding) + " is not zstd";
            return false;
        }

        const size_t frameLen = size - o;
        if (frameLen == 0)
        {
            out.error = "empty payload";
            return false;
        }

        // Prefer the frame's own content size; fall back to the container header.
        unsigned long long rawSize = ZSTD_getFrameContentSize(p + o, frameLen);
        if (rawSize == ZSTD_CONTENTSIZE_ERROR)
        {
            out.error = "not a valid zstd frame";
            return false;
        }
        if (rawSize == ZSTD_CONTENTSIZE_UNKNOWN || rawSize == 0)
            rawSize = declaredSize;
        if (rawSize == 0 || rawSize > (1ull << 30))
        {
            out.error = "implausible payload size";
            return false;
        }

        std::vector<uint8_t> plain((size_t)rawSize);
        const size_t got = ZSTD_decompress(plain.data(), plain.size(), p + o, frameLen);
        if (ZSTD_isError(got))
        {
            out.error = juce::String("zstd: ") + ZSTD_getErrorName(got);
            return false;
        }
        plain.resize(got);

        try
        {
            out.state = json::from_cbor(plain);
        }
        catch (...)
        {
            out.error = "payload is not valid CBOR";
            return false;
        }
        if (!out.state.is_object())
        {
            out.error = "CBOR payload is not a module map";
            return false;
        }

        out.ok = true;
        return true;
    }

    inline bool parse(const juce::File& file, Patch& out)
    {
        juce::MemoryBlock raw;
        if (!file.loadFileAsData(raw))
        {
            out.error = "cannot read file";
            return false;
        }
        return parseBytes(raw.getData(), raw.getSize(), out);
    }

    // Cheap routing check: does this file claim to be a Serum 2 preset?
    inline bool looksLikeSerum2(const juce::File& file)
    {
        juce::FileInputStream in(file);
        if (!in.openedOk()) return false;
        char head[kMagicSize] = {};
        return in.read(head, (int)kMagicSize) == (int)kMagicSize
               && std::memcmp(head, kMagic, kMagicSize) == 0;
    }
}
