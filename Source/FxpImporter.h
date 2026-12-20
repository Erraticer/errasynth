#pragma once
#include <juce_core/juce_core.h>
#include <map>
#include <vector>
#include <cmath>
#include <cstdint>
#include <cstring>
#include "SerumTables.h"

// Reader for the Serum preset container.
//
// The shell is a standard VST FXP chunk ('CcnK' / 'FPCh'); the payload inside it
// is a zlib stream, found by its 0x78 header. Every offset below was measured
// from the bytes of preset files themselves - the payload is not encrypted and
// the chunk layout is the one the VST preset format already defines, so this is
// ordinary format reading rather than decryption. No Xfer code is used here and
// no access control is bypassed. Interoperability only; docs/FORMAT-INTEROP.md
// says what that means and what it does not.
//
// Measured layout:
//   params         float32 array at base 0x3460, param[i] = 0x3460 + 4*i
//   macro labels   at 0x4A60 (4 x 32 bytes)
//   references     wavetable / sample paths are plaintext strings
//
// Phase 2 additions (each offset likewise validated by diffing exported files):
//   0x0000  modulation slots 1..16, 16 records of 40 bytes (slots 17..32 are
//           located by their 80 <slot> FF marker at record offset 0x21)
//   0x3BE0  FX rack order: 10 int32
//   LFO shapes/settings: classic layout (0x0280 / 0x1B70, settings 0x1AE0 /
//           0x6DB8) or new layout (0x84D8 + 0x2D28 * index)

namespace serum
{
    // param indices: the order the preset files themselves use, cross-checked by
    // diffing exports of ours against each other
    enum : int
    {
        PMasterVol = 0,
        AVol = 1, APan = 2, AOct = 3, ASemi = 4, AFine = 5, AUni = 6, AUniDet = 7,
        AWarp = 9, AWtPos = 11, APhase = 13,
        BVol = 14, BPan = 15, BOct = 16, BSemi = 17, BFine = 18, BUni = 19, BUniDet = 20,
        BWarp = 22, BWtPos = 24, BPhase = 26,
        NoiseLevel = 27, NoisePitch = 28, SubLevel = 33,
        Env1A = 35, Env1H = 36, Env1D = 37, Env1S = 38, Env1R = 39,
        OscAFil = 40, OscBFil = 41,
        FilType = 44, FilCut = 45, FilRes = 46, FilOn = 214,
        Lfo1Rate = 61, Lfo2Rate = 62, Lfo3Rate = 63, Lfo4Rate = 64,
        VerbWet = 80, VerbSize = 81,
        EqFrqL = 87, EqFrqH = 88, EqVolL = 91, EqVolH = 92,
        DistWet = 95, DistDrv = 96, DistMode = 98,
        FlgWet = 102, FlgRate = 104, FlgDep = 105, FlgFeed = 106,
        ChoWet = 115, ChoRate = 117, ChoDep = 120, ChoFeed = 121,
        DlyWet = 123, DlyTime = 128, DlyFeed = 131,
        CmpThr = 134, CmpRat = 135, CmpGain = 138, CmpWet = 267,
        FxFilWet = 140, FxFilType = 141, FxFilFreq = 142, FxFilReso = 143,
        HypWet = 146,
        OscAPtrack = 163, OscBPtrack = 164, SubShape = 169, SubOct = 170,
        DistOn = 153, FlgOn = 154, ChoOn = 156, DlyOn = 157, CmpOn = 158, RevOn = 159,
        EqOn = 160, FxFilOn = 161, HypOn = 162,
        OscAOn = 210, OscBOn = 211, NoiseOn = 212, SubOn = 213,
        Macro1 = 216, Macro2 = 217, Macro3 = 218, Macro4 = 219,
        Mod1Amt = 179, Mod1Out = 180, Mod2Amt = 181, Mod2Out = 182
    };

    // ---- modulation matrix -------------------------------------------------
    struct ModSlot
    {
        int slot = 0;          // 1..32
        int source = 0;        // serum source enum
        int auxSource = 0;
        int dest = 0;          // index into the 299-entry parameter list
        float amount = 0.0f;   // bipolar -1..1
        float outRange = 0.0f; // 1.0 == 100%
        bool bipolar = false;  // matrix "type" column

        bool active() const { return std::abs(amount) > 1e-6f && source != 0; }
    };

    // ---- LFO -------------------------------------------------------------
    struct LfoRaw
    {
        std::vector<double> curves, xs, ys;   // already trimmed to the used points
        bool known = false;                   // per-LFO switches were readable
        bool hzMode = false, dotted = false, triplet = false, anchor = true;
        int mode = 1;                         // 0 trig, 1 off, 2 env  (vital sync_type)
        bool valid() const { return xs.size() >= 2 && xs.size() == ys.size(); }
    };

    struct Preset
    {
        std::map<int, float> p;          // raw param values (all 287 automatable)
        juce::String name;               // fallback: file name
        // A preset stores a *reference* to an external .wav, never the audio. Each
        // source owns a fixed 512-byte plaintext slot, so the path belongs to the
        // slot and not to the order it happens to appear in the file:
        //   0x3C08 osc A -> Tables/...,  0x3E08 osc B -> Tables/...,
        //   0x4008 noise -> Noises/...
        juce::String wtPathA;            // osc A wavetable ref
        juce::String wtPathB;            // osc B wavetable ref
        juce::String noiseRef;           // noise sample ref (not a wavetable)
        juce::StringArray wtRefs;        // the non-empty ones above, for list callers
        bool ok = false;

        //  The metadata strings, read from the same slots readMeta() exposes.
        //  Kept here as well so a caller that already inflated the chunk does not
        //  inflate it twice: 7170 of the files the browser walks are .fxp.
        juce::String author;             // 0x49A0
        juce::String notes;              // 0x49D0, 62 usable bytes

        // phase 2
        std::vector<ModSlot> modSlots;   // active and partial slots, ascending
        std::vector<LfoRaw> lfos;        // always 8
        std::vector<int> fxOrder;        // 10 entries, or empty when unreadable
        bool hasModSlot[32] = {};        // index 0..31
        bool filterKeytrack = false;     // global settings flag (SET_FILTER_KEYTRACK)
    };

    inline float get(const std::map<int, float>& p, int idx, float def = 0.0f)
    {
        auto it = p.find(idx);
        return it == p.end() ? def : it->second;
    }

    // factory default of parameter `index`, in stored 0..1 form
    inline float normalisedDefault(int index)
    {
        if (index < 0 || index >= serum_tables::kNumParams) return 0.0f;
        const auto& r = serum_tables::kParamRanges[index];
        return r.hi == r.lo ? 0.5f : (r.def - r.lo) / (r.hi - r.lo);
    }

    // ---- byte helpers over the decompressed chunk --------------------------
    inline float    rdF32(const uint8_t* d, size_t n, size_t off)
    {
        float v = 0.0f;
        if (off + 4 <= n) std::memcpy(&v, d + off, 4);
        return v;
    }
    inline uint16_t rdU16(const uint8_t* d, size_t n, size_t off)
    {
        uint16_t v = 0;
        if (off + 2 <= n) std::memcpy(&v, d + off, 2);
        return v;
    }
    inline int32_t  rdI32(const uint8_t* d, size_t n, size_t off)
    {
        int32_t v = 0;
        if (off + 4 <= n) std::memcpy(&v, d + off, 4);
        return v;
    }
    inline double   rdF64(const uint8_t* d, size_t n, size_t off)
    {
        double v = 0.0;
        if (off + 8 <= n) std::memcpy(&v, d + off, 8);
        return v;
    }

    constexpr size_t kModRecordSize   = 40;
    constexpr size_t kModOffAmount    = 0x04;
    constexpr size_t kModOffOut       = 0x08;
    constexpr size_t kModOffType      = 0x0C;
    constexpr size_t kModOffSource    = 0x14;
    constexpr size_t kModOffAux       = 0x16;
    constexpr size_t kModOffDest      = 0x1A;
    constexpr size_t kModMarkerOffset = 0x21;

    // Every record announces itself with 80 <slot> FF at +0x21.  Slots 1..16 sit
    // at fixed 40-byte strides; 17..32 can be anywhere, so they are found by the
    // marker and validated against their own fields.
    inline std::vector<ModSlot> readModSlots(const uint8_t* d, size_t n, bool* has)
    {
        std::vector<ModSlot> found(32);
        bool seen[32] = {};
        for (size_t i = 0; i + 2 < n; ++i)
        {
            if (d[i] != 0x80 || d[i + 2] != 0xFF) continue;
            const int index = d[i + 1];
            if (index > 31) continue;
            const ptrdiff_t base = (ptrdiff_t)i - (ptrdiff_t)kModMarkerOffset;
            if (base < 0 || (size_t)base + kModRecordSize > n) continue;
            if (index < 16 && (size_t)base != (size_t)index * kModRecordSize) continue;
            if (seen[index]) continue;

            const float amount = rdF32(d, n, (size_t)base + kModOffAmount);
            const float outR   = rdF32(d, n, (size_t)base + kModOffOut);
            if (!(amount >= -8.0f && amount <= 8.0f)) continue;   // also rejects NaN
            const uint16_t src = rdU16(d, n, (size_t)base + kModOffSource);
            const uint16_t aux = rdU16(d, n, (size_t)base + kModOffAux);
            const uint16_t dst = rdU16(d, n, (size_t)base + kModOffDest);
            if (src > 64 || aux > 64 || dst >= 1024) continue;

            ModSlot s;
            s.slot = index + 1;
            s.source = (int)src;
            s.auxSource = (int)aux;
            s.dest = (int)dst;
            s.amount = amount;
            s.outRange = outR;
            s.bipolar = (d[(size_t)base + kModOffType] == 1);
            found[index] = s;
            seen[index] = true;
        }
        std::vector<ModSlot> out;
        for (int i = 0; i < 32; ++i)
        {
            if (has) has[i] = seen[i];
            if (seen[i]) out.push_back(found[i]);
        }
        return out;
    }

    // ---- LFO --------------------------------------------------------------
    constexpr size_t kClassicBase1 = 0x0280, kClassicBase2 = 0x1B70;
    constexpr size_t kClassicStride = 520, kClassicLen = 65;
    constexpr size_t kClassicSet1 = 0x1AE0, kClassicSet2 = 0x6DB8;
    constexpr size_t kClassicFlags = 0x14, kClassicSetEnd = 0x2C;
    constexpr size_t kNewBase = 0x84D8, kNewStride = 0x2D28, kNewLen = 480;
    constexpr size_t kNewOffX = 0xF08, kNewOffY = 0x1E08, kNewOffFlags = 0x2D08;

    inline void applyLfoFlags(LfoRaw& out, const uint8_t* f)
    {
        const int anchor = f[0], hz = f[1], dot = f[2], trip = f[3], notOff = f[4], env = f[5];
        if (!(anchor <= 1 && hz <= 1 && dot <= 1 && trip <= 1 && notOff <= 1 && env <= 1))
        {
            out.known = false;
            return;
        }
        out.known = true;
        out.anchor = anchor == 1;
        out.hzMode = hz == 1;
        out.dotted = dot == 1;
        out.triplet = trip == 1;
        out.mode = (notOff && env) ? 2 : (notOff ? 0 : 1);
    }

    // Trim to the points Serum actually uses: the shape ends at the first x that
    // reaches the right edge, and anything past it is padding.
    inline void buildShape(LfoRaw& out, const std::vector<double>& curves,
                           const std::vector<double>& xs, const std::vector<double>& ys)
    {
        if (xs.size() < 2 || xs.size() != ys.size()) return;
        size_t count = xs.size();
        for (size_t i = 0; i < xs.size(); ++i)
            if (xs[i] >= 1.0 - 1e-9) { count = i + 1; break; }
        if (count < 2) return;
        for (size_t i = 0; i < count; ++i)
            if (!(xs[i] >= -0.001 && xs[i] <= 1.001 && ys[i] >= -0.001 && ys[i] <= 1.001))
                return;
        out.xs.assign(xs.begin(), xs.begin() + (ptrdiff_t)count);
        out.ys.assign(ys.begin(), ys.begin() + (ptrdiff_t)count);
        // only count-1 curve values exist; the last point falls back to a straight
        // segment (0.5), so do not pad this out to count
        const size_t nc = count > 1 ? count - 1 : 1;
        out.curves.assign(curves.begin(), curves.begin() + (ptrdiff_t)juce::jmin(nc, curves.size()));
    }

    inline std::vector<double> readDoubles(const uint8_t* d, size_t n, size_t off, size_t count)
    {
        std::vector<double> v;
        if (off + count * 8 > n) return v;
        v.resize(count);
        for (size_t i = 0; i < count; ++i) v[i] = rdF64(d, n, off + i * 8);
        return v;
    }

    inline std::vector<LfoRaw> readLfos(const uint8_t* d, size_t n)
    {
        std::vector<LfoRaw> out(8);

        const bool bigEnough = n >= kNewBase + 8 * kNewStride;
        bool classicZeroed = true;
        if (n > kClassicBase1 + 1024)
            for (size_t i = kClassicBase1; i < kClassicBase1 + 1024; ++i)
                if (d[i] != 0) { classicZeroed = false; break; }
        const bool newLayout = bigEnough && classicZeroed;

        if (newLayout)
        {
            for (int i = 0; i < 8; ++i)
            {
                const size_t base = kNewBase + kNewStride * (size_t)i;
                if (n > base + kNewOffFlags + 6)
                {
                    uint8_t f[6];
                    std::memcpy(f, d + base + kNewOffFlags, 6);
                    applyLfoFlags(out[i], f);
                }
                auto curves = readDoubles(d, n, base + 8, kNewLen);
                auto xs = readDoubles(d, n, base + kNewOffX, kNewLen);
                auto ys = readDoubles(d, n, base + kNewOffY, kNewLen);
                buildShape(out[i], curves, xs, ys);
            }
            return out;
        }

        // classic: two shape blocks, two switch records of the same layout
        for (int rec = 0; rec < 2; ++rec)
        {
            const size_t record = rec == 0 ? kClassicSet1 : kClassicSet2;
            for (int i = 0; i < 4; ++i)
            {
                LfoRaw& s = out[rec * 4 + i];
                if (record + kClassicSetEnd > n) { s.known = false; continue; }
                uint8_t f[6];
                for (int k = 0; k < 6; ++k) f[k] = d[record + kClassicFlags + 4 * (size_t)k + (size_t)i];
                applyLfoFlags(s, f);
            }
        }
        for (int block = 0; block < 2; ++block)
        {
            const size_t b = block == 0 ? kClassicBase1 : kClassicBase2;
            for (int i = 0; i < 4; ++i)
            {
                auto arr = [&](int slot) { return readDoubles(d, n, b + kClassicStride * (size_t)slot, kClassicLen); };
                buildShape(out[block * 4 + i], arr(i), arr(4 + i), arr(8 + i));
            }
        }
        return out;
    }

    // ---- parameter blocks ---------------------------------------------------
    // params 0..227 are a contiguous float32 array at 0x3460; params 228..298
    // live in a SECOND block at 0x4AE0 (our earlier code read them contiguously
    // from 0x3460, which silently produced garbage for every index >= 228).
    constexpr size_t kParamsLowOff = 0x3460;
    constexpr size_t kParamsHighOff = 0x4AE0;
    constexpr int    kNumParamsLow = 228;
    constexpr int    kNumParamsAll = 299;

    // ---- global settings block ---------------------------------------------
    // The switches block is located by its invariants (0.5 at +0x00 and +0x20,
    // 1.0 at +0x30, a polyphony value that is an exact (n-1)/31 at +0x2C): the
    // writer's build decides the exact start, so Serum itself searches too.
    constexpr size_t kSettingsBases[] = { 0x4C48, 0x4C44, 0x4B9C };
    constexpr size_t kSettingsSize = 0x64;
    constexpr size_t kSetPolyphony = 0x2C;
    constexpr size_t kSetFilterKeytrack = 0x34;

    inline size_t settingsBase(const uint8_t* blob, size_t size)
    {
        size_t bestBase = 0;
        int bestScore = -1;
        for (size_t base : kSettingsBases)
        {
            if (base + kSettingsSize > size) continue;
            const float poly = rdF32(blob, size, base + kSetPolyphony);
            const float p31 = poly * 31.0f;
            const int score =
                  (std::abs(rdF32(blob, size, base) - 0.5f) < 1e-5f ? 1 : 0)
                + (std::abs(rdF32(blob, size, base + 0x20) - 0.5f) < 1e-5f ? 1 : 0)
                + (std::abs(rdF32(blob, size, base + 0x30) - 1.0f) < 1e-5f ? 1 : 0)
                + ((poly > 0.0f && poly <= 1.0f && std::abs(p31 - std::round(p31)) < 1e-3f) ? 1 : 0);
            if (score > bestScore) { bestScore = score; bestBase = base; }
        }
        return bestScore >= 3 ? bestBase : (size_t)-1;
    }

    //  The three strings a Serum 1 .fxp carries, for callers that want them
    //  without parsing a patch. Widths measured over the 2373 presets in the
    //  library that share this chunk layout (see FxpExporter.h): name 34 bytes,
    //  author 48, and one free-text slot of 64 at 0x49D0. 2366 of the 2373 fill
    //  that slot with advice rather than a category - "Turn off the filter fx
    //  and reverb to use" is one of them - and the longest entry is 62 bytes.
    //
    //  This is deliberately separate from parse(): the browser asks for these
    //  once per file when it walks the library, and inflating all 28 KB to read
    //  62 bytes would make scrolling the 7000-entry Serum 1 libraries a
    //  disk-bound operation.
    struct Meta
    {
        juce::String name;
        juce::String author;
        juce::String notes;      // 0x49D0. Serum labels the column "category";
                                 // what authors put in it is a note.
    };

    //  Inflates a buffer that holds the start of the file, and reports whether
    //  it was long enough to reach the end of the metadata block. That report is
    //  the only reason this is separate from readMeta(): a prefix that came up
    //  short is the one case worth reading the rest of the file for.
    inline bool readMetaBlock (const juce::MemoryBlock& raw, Meta& out, bool& complete)
    {
        complete = false;

        const size_t n = raw.getSize();
        const char* d = (const char*) raw.getData();
        //  The header, not the metadata offset: 0x4A10 is where the block ends
        //  in the *decompressed* chunk, and a .fxp that compresses well is a
        //  good deal smaller than that on disk. Comparing the two here rejected
        //  1819 of the 2366 library presets that do carry a note.
        if (n < 0x80 || d[0] != 'C' || d[1] != 'c' || d[2] != 'n' || d[3] != 'K')
            return false;

        ptrdiff_t start = -1;
        for (size_t i = 60; i + 1 < n && i < 4096; ++i)
            if ((unsigned char) d[i] == 0x78)
            {
                const unsigned char f = (unsigned char) d[i + 1];
                if (f == 0x01 || f == 0x9C || f == 0xDA || f == 0x5E) { start = (ptrdiff_t) i; break; }
            }
        if (start < 0)
            return false;

        juce::MemoryInputStream src (d + start, n - (size_t) start, false);
        juce::GZIPDecompressorInputStream gz (&src, false,
            juce::GZIPDecompressorInputStream::zlibFormat);

        constexpr size_t kMetaEnd = 0x4A10;
        juce::MemoryBlock block (kMetaEnd);
        const int got = gz.read (block.getData(), (int) kMetaEnd);
        if (got <= 0)
            return false;

        const char* b = (const char*) block.getData();
        auto fixed = [&] (size_t off, size_t width) -> juce::String
        {
            if ((size_t) got <= off)
                return {};
            const size_t end = std::min (off + width, (size_t) got);
            size_t len = 0;
            while (off + len < end && b[off + len] != 0)
                ++len;
            if (len == 0)
                return {};
            // Control bytes mean this slot is not text: 0x49D0 is followed by
            // whatever the file happens to hold, and a short chunk leaves the
            // tail of the block as zeros we must not read past.
            for (size_t i = 0; i < len; ++i)
                if ((unsigned char) b[off + i] < 0x20)
                    return {};
            return juce::String::fromUTF8 (b + off, (int) len).trim();
        };

        out.name   = fixed (0x4972, 0x22);
        out.author = fixed (0x49A0, 0x30);
        out.notes  = fixed (0x49D0, 0x40);
        //  Short of the block's end means the buffer ran out, not that the file
        //  is broken - the caller can still read the rest and try again.
        complete = (size_t) got >= kMetaEnd;
        return true;
    }

    //  Inflates only as far as the metadata block ends (0x4A10). Returns false
    //  for anything that is not a CcnK/zlib container, which is also how a
    //  half-written file gets skipped instead of producing empty metadata that
    //  looks like a real answer.
    //
    //  Reads a prefix, not the file.  The block ends at byte 18960 of the
    //  decompressed chunk, and the compressed stream that carries it fits inside
    //  16 KB for every one of the 3627 .fxp files measured here - while those
    //  files average 279 KB, because a preset can embed a wavetable.  Reading
    //  them whole was 1011 MB of disk traffic where 28 MB answers the same
    //  question.  A file whose stream does run longer is read whole, so the
    //  shortcut can cost time, never an answer.
    inline bool readMeta (const juce::File& file, Meta& out)
    {
        constexpr juce::int64 kPrefixBytes = 16 * 1024;

        const auto fileSize = file.getSize();
        if (fileSize <= 0)
            return false;

        juce::MemoryBlock raw ((size_t) juce::jmin (kPrefixBytes, fileSize));
        {
            juce::FileInputStream in (file);
            if (! in.openedOk())
                return false;
            if (in.read (raw.getData(), (int) raw.getSize()) != (int) raw.getSize())
                return false;
        }

        bool complete = false;
        const bool parsed = readMetaBlock (raw, out, complete);

        if (parsed && complete)
            return true;

        if ((juce::int64) raw.getSize() >= fileSize)
            return parsed;                  // the whole file was already in hand

        //  A prefix comes up short two ways: the zlib stream starts past it, or
        //  it starts inside it and the data ahead of the metadata runs longer
        //  than the prefix.  Both are answered by the rest of the file.
        juce::MemoryBlock whole;
        if (! file.loadFileAsData (whole))
            return false;

        bool wholeComplete = false;
        return readMetaBlock (whole, out, wholeComplete);
    }

    inline bool parse(const juce::File& file, Preset& out)
    {
        juce::MemoryBlock raw;
        if (!file.loadFileAsData(raw)) return false;
        const char* d = (const char*)raw.getData();
        const size_t n = raw.getSize();
        if (n < 128 || raw[0] != 'C' || raw[1] != 'c' || raw[2] != 'n' || raw[3] != 'K')
            return false;

        // find zlib stream header (0x78 followed by common CINFO/FLG bytes)
        ptrdiff_t start = -1;
        for (size_t i = 60; i + 1 < n && i < 4096; ++i)
        {
            if ((unsigned char)d[i] == 0x78)
            {
                unsigned char f = (unsigned char)d[i + 1];
                if (f == 0x01 || f == 0x9C || f == 0xDA || f == 0x5E) { start = (ptrdiff_t)i; break; }
            }
        }
        if (start < 0) return false;

        juce::MemoryInputStream src((const char*)raw.getData() + start, (size_t)(n - start), false);
        juce::GZIPDecompressorInputStream gz(&src, false,
            juce::GZIPDecompressorInputStream::zlibFormat);
        juce::MemoryBlock inflated;
        if (!gz.readIntoMemoryBlock(inflated, -1) || inflated.getSize() < 0x4B00)
            return false;

        const uint8_t* blob = (const uint8_t*)inflated.getData();
        const size_t blobSize = inflated.getSize();

        // params 0..227 (first block) and 228..298 (second block at 0x4AE0)
        for (int i = 0; i < kNumParamsAll; ++i)
        {
            float v;
            if (i < kNumParamsLow)
                v = rdF32(blob, blobSize, kParamsLowOff + 4 * (size_t)i);
            else
                v = rdF32(blob, blobSize, kParamsHighOff + 4 * (size_t)(i - kNumParamsLow));
            if (i >= kNumParamsLow && kParamsHighOff + 4 * (size_t)(i - kNumParamsLow) + 4 > blobSize)
                v = normalisedDefault(i);                       // older builds stop before the block
            if (!(v == v)) v = 0.0f;                            // NaN
            else if (v < 0.0f) v = 0.0f;
            else if (v > 1.0f) v = 1.0f;
            out.p[i] = v;
        }
        // Uninitialised second-block memory that Serum itself ignores: the
        // reliability floor moves with the blob size (measured against the plugin).
        {
            int unreliableFrom = kNumParamsAll;
            if (blobSize < 21000)      unreliableFrom = kNumParamsLow;
            else if (blobSize < 28000) unreliableFrom = 260;     // LFO 5-8 rates and after
            else if (blobSize < 33000) unreliableFrom = 273;     // LFO rise/delay, FX level slots
            for (int i = unreliableFrom; i < kNumParamsAll; ++i)
                out.p[i] = normalisedDefault(i);
        }

        // ---- phase 2: modulation matrix, LFOs, FX order ----
        out.modSlots = readModSlots(blob, blobSize, out.hasModSlot);
        out.lfos = readLfos(blob, blobSize);
        out.fxOrder.clear();
        if (0x3BE0 + 40 <= blobSize)
            for (int i = 0; i < 10; ++i)
                out.fxOrder.push_back(rdI32(blob, blobSize, 0x3BE0 + 4 * (size_t)i));

        const size_t setBase = settingsBase(blob, blobSize);
        out.filterKeytrack = setBase != (size_t)-1
                          && rdF32(blob, blobSize, setBase + kSetFilterKeytrack) > 0.5f;

        // wavetable/sample refs live in three fixed 512-byte plaintext slots; the
        // path is whatever the authoring machine had, so it is not normalised here
        const char* s = (const char*)inflated.getData();
        const size_t len = inflated.getSize();
        auto slotRef = [&](size_t off) -> juce::String
        {
            if (off + 8 >= len) return {};
            size_t end = off;
            while (end < len && end < off + 512 && s[end] != 0) ++end;
            if (end <= off) return {};
            if (! juce::CharPointer_UTF8::isValidString (s + off, (int) (end - off))) return {};
            for (size_t k = off; k < end; ++k)
                if ((unsigned char)s[k] < 0x20 || (unsigned char)s[k] == 0x7f)
                    return {};                              // not a path, slot unused
            juce::String ref = juce::String::fromUTF8(s + off, (int)(end - off)).trim();
            return ref.endsWithIgnoreCase(".wav") ? ref : juce::String();
        };
        out.wtPathA = slotRef(0x3C08);
        out.wtPathB = slotRef(0x3E08);
        out.noiseRef = slotRef(0x4008);
        if (out.wtPathA.isNotEmpty()) out.wtRefs.add(out.wtPathA);
        if (out.wtPathB.isNotEmpty() && out.wtPathB != out.wtPathA) out.wtRefs.add(out.wtPathB);
        if (out.noiseRef.isNotEmpty() && out.noiseRef != out.wtPathA
            && out.noiseRef != out.wtPathB) out.wtRefs.add(out.noiseRef);

        //  The metadata strings, same offsets and widths as readMeta(). Read
        //  here too because the chunk is already inflated - the alternative is
        //  a second pass over the same file, and the browser walks 7170 of them.
        //  These slots also carry UTF-8, including Chinese in 0x49D0.
        auto metaText = [&](size_t off, size_t width) -> juce::String
        {
            if (off + width > len) return {};
            size_t end = off;
            while (end < off + width && s[end] != 0) ++end;
            if (end == off) return {};
            for (size_t k = off; k < end; ++k)
                if ((unsigned char) s[k] < 0x20) return {};   // control byte: not text
            return juce::String::fromUTF8(s + off, (int)(end - off)).trim();
        };
        out.author = metaText(0x49A0, 0x30);
        out.notes  = metaText(0x49D0, 0x40);
        out.name = file.getFileNameWithoutExtension();
        out.ok = true;
        return true;
    }
}

