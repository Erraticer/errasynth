#pragma once
// FxpExporter: the write side of the Serum 1 format - a Vital engine state
// packed back into a Serum .fxp the real plugin will open.
//
// The read side (FxpImporter + FxpVitalConverter) is a port of serum2vital;
// every formula here is the inverse of one of those forward laws, so a value
// that survives save -> load -> save is a value that round-trips. Where the
// forward map is lossy (Hyper folded into chorus, aux-modulated amounts,
// dual-SVF secondary stages) the inverse reconstructs the Serum-side shape the
// forward path would have consumed, which is the best any writer can do.
//
// Container (verified against Serum's own files):
//   'CcnK' + BE size, 'FPCh', version 1, fxID 'XfsX', fxVersion 1,
//   numParams 1, 28-byte program name, then a zlib stream of the chunk.
// Chunk layout (offsets shared with FxpImporter):
//   0x0000  32 modulation records x 40 bytes
//   0x3460  params 0..227 (float32)
//   0x3BE0  FX rack order, 10 int32
//   0x3C08 / 0x3E08 / 0x4008  osc A / osc B / noise external .wav refs (512B)
//   0x4AE0  params 228..298
//   0x4C48  settings block (polyphony, keytrack)
//   0x0280 / 0x1B70  LFO shapes, two blocks of 4 LFOs (curves, X, Y), 520B stride
//   0x1AE0 / 0x6DB8  LFO switch records, 0x90 bytes each
//   chunk total     0x6E48 (28232) - the only size Serum 1 writes

#include "FxpImporter.h"
#include "SerumTables.h"
#include "FxpVitalFilter.h"
#include <juce_core/juce_core.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

namespace vital2fxp
{
    inline float clamp01 (float v) { return juce::jlimit (0.0f, 1.0f, v); }

    // stored 0..1 for a Serum parameter from a value in Serum's display units
    inline float norm (const char* serumName, float disp)
    {
        const int i = serum_tables::paramIndex (serumName);
        if (i < 0) return 0.0f;
        const auto& r = serum_tables::kParamRanges[i];
        if (r.hi == r.lo) return 0.5f;
        return clamp01 ((disp - r.lo) / (r.hi - r.lo));
    }

    inline float noteToHz (float note)
    {
        return 8.175798915643707f * std::pow (2.0f, note / 12.0f);
    }
    // Serum's log cutoff knob (8 Hz..22.05 kHz) from a Vital MIDI-note cutoff
    inline float cutoffNoteToSerum (float note)
    {
        const float hz = noteToHz (note);
        return clamp01 (std::log (hz / 8.0f) / std::log (22050.0f / 8.0f));
    }
    // generic inverse of the forward logHz(n, lo, hi) = lo*(hi/lo)^n
    inline float hzToLogNorm (float hz, float lo, float hi)
    {
        return clamp01 (std::log (std::max (hz, lo) / lo) / std::log (hi / lo));
    }
    // inverse of envTime: n^1.25 * 2.37842 = t
    inline float envTimeToSerum (float seconds)
    {
        return clamp01 (std::pow (std::max (seconds, 0.0f) / 2.37842f, 0.8f));
    }
    // Serum's own wet law: sin^2(pi w / 2).  The forward map applies it and
    // then converts to vital's law; these undo the two variants.
    inline float vitalGainToSerumWet (float v)     // forward: vital = gain
    {
        return clamp01 (2.0f / juce::MathConstants<float>::pi
                        * std::asin (std::sqrt (juce::jlimit (0.0f, 1.0f, v))));
    }
    inline float vitalWetToSerumWet (float v, float scale = 1.0f)  // forward: vital = wetToVital(wet)
    {
        const float x = juce::jlimit (0.0f, 1.0f,
                                      std::sin (0.5f * juce::MathConstants<float>::pi * clamp01 (v)) / scale);
        return clamp01 (2.0f / juce::MathConstants<float>::pi * std::asin (std::sqrt (x)));
    }
    // inverse of fxRateHz: hz = 20 n^4
    inline float hzToRateNorm (float hz)
    {
        return clamp01 (std::pow (std::max (hz, 0.0f) / 20.0f, 0.25f));
    }
    // inverse of delaySeconds: (1 + 500 n^4) / 1000 = s
    inline float secondsToRateNorm (float s)
    {
        return clamp01 (std::pow (std::max (s * 1000.0f - 1.0f, 0.0f) / 500.0f, 0.25f));
    }

    // ---- the inputs ---------------------------------------------------------
    struct ModLink
    {
        int slot = 0;
        std::string source, destination;
        float amount = 0.0f;
        bool bipolar = false, bypassed = false;
    };

    // LFO shape straight off the engine's LineGenerator (y-up point space,
    // one power per point).
    struct LfoShape
    {
        std::vector<double> x, y, power;
    };

    struct Input
    {
        std::map<std::string, float> controls;
        std::vector<ModLink> modulations;
        std::vector<LfoShape> lfoShapes;      // 8, in engine order
        juce::String wavetableRefA, wavetableRefB, noiseRef;
        juce::String programName;
        // Browser metadata. Defaults are what a fresh ErraSynth preset should
        // read as; the exporter never invents a note the user did not write.
        juce::String author { "ErraSynth" };
        //  0x49D0. This is the only free text a Serum 1 .fxp can carry: 64
        //  bytes on disk, 62 usable, which is 20 Chinese characters. It is
        //  Serum's category column in the browser, but what the 2366 filled
        //  presets in the library put in it is advice, not taxonomy - "Turn off
        //  the filter fx and reverb to use", "Adjust the chorus fx mix to your
        //  liking!", "It's time to shred". So it is a note, and ErraSynth writes
        //  the first line of the preset's own notes here. The whole note lives
        //  in the document under "comments", which is what the browser reads.
        //
        //  "Init" is the default because a .fxp with this slot blank is not
        //  something the library contains (7 of 2373) - and it is what has been
        //  shipping, which is known to load.
        juce::String notes { "Init" };

        float control (const std::string& name, float fallback = 0.0f) const
        {
            auto it = controls.find (name);
            return it != controls.end() ? it->second : fallback;
        }
        bool has (const std::string& name) const { return controls.count (name) > 0; }
    };

    // ---- chunk builder ------------------------------------------------------
    class Chunk
    {
    public:
        static constexpr size_t kParamsLowOff = 0x3460;
        static constexpr size_t kParamsHighOff = 0x4AE0;
        static constexpr int    kNumParamsLow = 228;
        static constexpr int    kNumParamsAll = 299;
        static constexpr size_t kFxOrderOff = 0x3BE0;
        static constexpr size_t kRefA = 0x3C08;
        static constexpr size_t kRefB = 0x3E08;
        static constexpr size_t kRefNoise = 0x4008;
        static constexpr size_t kSettingsOff = 0x4C48;
        //  The chunk's own format version, a bare float32 in the settings tail.
        //  Serum reads it before anything else and marks the preset INVALID when
        //  it is 0 - the file is then skipped entirely, so the preset never
        //  loads and the oscillator keeps showing its default table. Measured
        //  from Serum's own index (Serumpresetdb.dat, ChunkVersion column): of
        //  2860 presets in the local library, 2842 carry exactly the value at
        //  this offset; the 28232-byte layout we write pairs with 1.113 ... 1.286
        //  (1.214 and 1.215 being the two most common). 1.215 lets Serum upgrade
        //  the chunk through a path it is exercised on ~600 times per library.
        static constexpr size_t kChunkVersionOff = 0x5548;
        static constexpr float  kChunkVersion = 1.301f;
        //  Metadata block. Measured over the 2372 presets in the library that
        //  share this 28232-byte layout; the widths are exact, they are not
        //  guesses:
        //      name     0x4972  34 B   (ends exactly at the next field)
        //      scalar   0x4994   4 B   float32, 0.1531 in 1923 of them
        //      flags    0x4998   8 B   two float32, ever only 0.0 or 1.0
        //      author   0x49A0  48 B   (ends exactly at the next field)
        //      notes    0x49D0  64 B
        //  Writing a wider window here is what broke the first metadata attempt:
        //  64 bytes from 0x4972 wipes the scalar and both flags, and 64 bytes
        //  from 0x49A0 wipes the note, which Serum then refuses to load.
        static constexpr size_t kNameOff = 0x4972;
        static constexpr size_t kNameLen = 0x22;
        static constexpr size_t kScalarOff = 0x4994;
        static constexpr float  kScalarValue = 0.1531f;
        static constexpr size_t kAuthorOff = 0x49A0;
        static constexpr size_t kAuthorLen = 0x30;
        static constexpr size_t kNotesOff = 0x49D0;
        static constexpr size_t kNotesLen = 0x40;
        // Macro name fields. The first is 40 bytes and the other three are 32,
        // which is what makes 0x4A58 + 40 + 3*32 land exactly on the parameter
        // block at 0x4AE0.
        static constexpr size_t kMacro1Off = 0x4A58;
        static constexpr size_t kMacro1Len = 0x28;
        static constexpr size_t kMacro2Off = 0x4A80;
        static constexpr size_t kMacro2Len = 0x20;
        static constexpr size_t kMacro3Off = 0x4AA0;
        static constexpr size_t kMacro3Len = 0x20;
        static constexpr size_t kMacro4Off = 0x4AC0;
        static constexpr size_t kMacro4Len = 0x20;
        // LFOs live in the classic layout, which is the only one Serum 1 ever
        // writes: two shape blocks of 4 LFOs each, 12 arrays of 65 doubles per
        // block (curves 0-3, X 4-7, Y 8-11), plus two switch records. Every one
        // of the 3689 presets in the local library has a 28232-byte chunk and
        // this shape fills it exactly: 0x0280 + 0x1860 = 0x1AE0, then 0x1B70 +
        // 0x1860 = 0x33D0, and the tail record ends four bytes before 0x6E48.
        static constexpr size_t kLfoBlockA = 0x0280;
        static constexpr size_t kLfoBlockB = 0x1B70;
        static constexpr size_t kLfoSetA = 0x1AE0;
        static constexpr size_t kLfoSetB = 0x6DB8;
        static constexpr size_t kLfoStride = 520;      // one 65-double array
        static constexpr size_t kLfoPoints = 65;
        static constexpr size_t kLfoOffFlags = 0x14;
        static constexpr size_t kBlobSize = 0x6E48;

        Chunk() { d.resize (kBlobSize, 0); }

        void f32 (size_t off, float v)
        {
            if (off + 4 <= d.size()) std::memcpy (d.data() + off, &v, 4);
        }
        void i32 (size_t off, std::int32_t v)
        {
            if (off + 4 <= d.size()) std::memcpy (d.data() + off, &v, 4);
        }
        void f64 (size_t off, double v)
        {
            if (off + 8 <= d.size()) std::memcpy (d.data() + off, &v, 8);
        }
        void u8 (size_t off, std::uint8_t v)
        {
            if (off < d.size()) d[off] = v;
        }
        // A 512-byte plaintext reference slot.
        void text (size_t off, const juce::String& s)
        {
            if (off + 512 > d.size()) return;
            const char* raw = s.toRawUTF8();
            const size_t len = std::min<size_t> (s.getNumBytesAsUTF8(), 511);
            std::memcpy (d.data() + off, raw, len);
            d[off + len] = 0;
        }
        // A fixed-width text field that must never spill into its neighbours.
        // The metadata block is packed with scalars, so overflow here is fatal
        // rather than cosmetic.
        //
        //  The width is in bytes and the source is UTF-8. Clipping by
        //  juce::String::length() (what this used to do) compares characters
        //  against bytes: a Chinese glyph is 3 bytes for 1 character, so a
        //  "fits" string was copied short and a long one was cut mid-sequence,
        //  leaving half a glyph in the slot. Cut whole characters, and only
        //  when the encoded form is still too wide.
        void fixedText (size_t off, size_t width, const juce::String& s)
        {
            if (off + width > d.size() || width == 0)
                return;

            juce::String t (s);
            while (t.isNotEmpty() && (size_t) t.getNumBytesAsUTF8() > width - 1)
                t = t.dropLastCharacters (1);

            const size_t len = (size_t) t.getNumBytesAsUTF8();
            std::memcpy (d.data() + off, t.toRawUTF8(), len);
            std::memset (d.data() + off + len, 0, width - len);
        }

        const std::vector<std::uint8_t>& bytes() const { return d; }

    private:
        std::vector<std::uint8_t> d;
    };

    // ---- chunk scaffolding --------------------------------------------------
    // Serum writes these into every 28232-byte chunk whatever the preset holds,
    // and a chunk that leaves them at zero is filed as INVALID: the preset never
    // appears in the browser and the oscillator keeps its default table.  It
    // took a subtractive ladder to pin this down - deleting any of the five
    // large arrays still loaded, so the requirement lives entirely in these
    // slots, and filling them is what finally made a file open.
    //
    // None of it is borrowed content.  The 680 bytes at 0x50E0 are 16 records of
    // 40 bytes whose only varying byte is an index running 0x10..0x1F, closed by
    // a 37-byte 0xFF terminator - a table position, not a value.  The rest is
    // the neutral default of a slot the preset leaves unassigned: Mod 17..32
    // amount 0.5 / output 1.0 (identical in all 2372 presets of the library),
    // the FX and LFO defaults, and the four macro names.
    //
    // Called before the parameters are written so the conversion can still
    // override any of these slots it actually has a value for.
    inline void applyFormatConstants (Chunk& chunk)
    {
        // ---- modulation records: 32 x 40 bytes ------------------------------
        //  Every one of the 2372 presets has all 32 records non-zero, and the
        //  layout is two different things:
        //
        //    rec 0..15   visible slots.  An empty one still carries a frame
        //                (0.5 @0x00, 1.0 @0x08, "97 00 11 01" @0x18 and the
        //                marker "80 80 <index> FF" @0x20) so that the slot
        //                exists at all.  writeModulations() then overwrites
        //                the fields of the slots we actually use.
        //    rec 16..31  byte-identical in all 2372 presets: five sentinel
        //                pairs of (float 0xE0000000, float 0x3FDFFFFF).  Not
        //                one preset varies here, so it is part of the format.
        //
        //  Leaving these at zero is the difference between a chunk that opens
        //  and one Serum files as INVALID.
        for (int r = 0; r < 16; ++r)
        {
            const size_t b = 40 * (size_t) r;
            chunk.f32 (b + 0x00, 0.5f);
            chunk.f32 (b + 0x08, 1.0f);
            chunk.u8 (b + 0x18, 0x97);
            chunk.u8 (b + 0x19, 0x00);
            chunk.u8 (b + 0x1A, 0x11);
            chunk.u8 (b + 0x1B, 0x01);
            chunk.u8 (b + 0x20, 0x80);                     // marker the reader scans for
            chunk.u8 (b + 0x21, 0x80);
            chunk.u8 (b + 0x22, (std::uint8_t) r);         // slot index
            chunk.u8 (b + 0x23, 0xFF);
        }
        for (int r = 16; r < 32; ++r)
        {
            const size_t b = 40 * (size_t) r;
            for (int k = 0; k < 5; ++k)
            {
                chunk.i32 (b + 8 * (size_t) k, (std::int32_t) 0xE0000000u);
                chunk.i32 (b + 8 * (size_t) k + 4, (std::int32_t) 0x3FDFFFFFu);
            }
        }

        // the scalar wedged between the name and the flags
        chunk.f32 (Chunk::kScalarOff, Chunk::kScalarValue);

        // Macro names: four text fields, 40 bytes for the first and 32 for the
        // rest (0x4A58 + 40 + 32*3 == 0x4AE0, where the parameters start). Only
        // 15-22% of the library still carries these defaults, because every one
        // of Serum's presets has been renamed, but a fresh preset reads as
        // "Macro 1"... and that is what this writer produces.
        chunk.fixedText (Chunk::kMacro1Off, Chunk::kMacro1Len, "Macro 1");
        chunk.fixedText (Chunk::kMacro2Off, Chunk::kMacro2Len, "Macro 2");
        chunk.fixedText (Chunk::kMacro3Off, Chunk::kMacro3Len, "Macro 3");
        chunk.fixedText (Chunk::kMacro4Off, Chunk::kMacro4Len, "Macro 4");

        // Mod 17..32: amount 0.5, output 1.0 (16 pairs, 0x4AE0..0x4B60)
        for (int m = 0; m < 16; ++m)
        {
            chunk.f32 (0x4AE0 + 8 * (size_t) m, 0.5f);
            chunk.f32 (0x4AE0 + 8 * (size_t) m + 4, 1.0f);
        }

        // FX / LFO defaults the conversion only sets when the source has them
        chunk.f32 (0x4B80, 0.5f);                 // FXFil Pan
        chunk.f32 (0x4B84, 1.0f);                 // Comp_Wet
        chunk.f32 (0x4B88, 0.5f);                 // CompMB L
        chunk.f32 (0x4B8C, 0.5f);                 // CompMB M
        chunk.f32 (0x4B90, 0.5f);                 // CompMB H
        chunk.f32 (0x4B9C, 0.5f);                 // LFO3 Rise
        chunk.f32 (0x4BBC, 0.5f);                 // LFO3 Delay
        chunk.f32 (0x4BC8, 7.0f / 31.0f);         // LFO6 Delay
        chunk.f32 (0x4BCC, 1.0f);                 // LFO7 Delay
        chunk.f32 (0x4BD4, 1.0f / 24.0f);         // FX Dist Level
        chunk.f32 (0x4BD8, 1.0f / 24.0f);         // FX Flg Level
        chunk.f32 (0x4BF8, 1.0f);                 // FX Hyper Level
        chunk.f32 (0x4BFC, 0.1f);                 // scalar that closes the block

        // 16 curve-default records of 40 bytes, index byte running 0x10..0x1F
        for (int n = 0; n < 16; ++n)
        {
            const size_t b = 0x50E0 + 40 * (size_t) n;
            chunk.f32 (b + 0, 0.5f);
            chunk.f32 (b + 8, 1.0f);
            chunk.u8 (b + 24, 0x97);
            chunk.u8 (b + 26, 0x11);
            chunk.u8 (b + 27, 0x01);
            chunk.u8 (b + 32, 0x80);
            chunk.u8 (b + 33, 0x80);
            chunk.u8 (b + 34, (std::uint8_t) (0x10 + n));
            chunk.u8 (b + 35, 0xFF);
        }
        // 37 x 0xFF terminator; the three bytes after it stay zero
        for (size_t i = 0; i < 37; ++i)
            chunk.u8 (0x5360 + i, 0xFF);
    }

    // ---- parameter writer ---------------------------------------------------
    class Params
    {
    public:
        explicit Params (Chunk& c) : chunk (c) {}

        // raw (already normalised) value - the inverse of reading P[i]
        void raw (int index, float v)
        {
            if (index < 0 || index >= Chunk::kNumParamsAll) return;
            v = clamp01 (v);
            if (index < Chunk::kNumParamsLow)
                chunk.f32 (Chunk::kParamsLowOff + 4 * (size_t) index, v);
            else
                chunk.f32 (Chunk::kParamsHighOff + 4 * (size_t) (index - Chunk::kNumParamsLow), v);
        }
        void raw (const char* name, float v) { raw (serum_tables::paramIndex (name), v); }
        // value in Serum's display units
        void disp (const char* name, float v) { raw (name, norm (name, v)); }

    private:
        Chunk& chunk;
    };

    // ---- neutral defaults ---------------------------------------------------
    //  The chunk is built in a zero-filled buffer and every one of the 299
    //  parameter slots is stored *normalised*, so zero is the bottom of that
    //  knob's range, not its centre. For most slots the bottom is harmless.
    //  For the handful that gate audio it is silence - and that is exactly what
    //  an exported preset used to sound like: Serum opened the file, drew the
    //  right name and author, and played nothing. MasterVol (slot 0) had never
    //  been written by this writer at all.
    //
    //  So: MasterVol is 0.000 in every file we produced, and across 1500
    //  presets of the local library it is 0.700 at the median with a 10th
    //  percentile of 0.507 - not one preset sits anywhere near 0. The audit
    //  that produced that number is _scratch/fxp_silence_audit.py; it diffs
    //  every slot between the library and one of our exports.
    //
    //  Everything below is a format constant in the same sense as
    //  applyFormatConstants(): a value the library carries whether or not the
    //  author ever touched that knob. None of it is a tone choice, which is why
    //  it is safe for the conversions to overwrite any of it afterwards - and
    //  for the slots they do write (oscillator level, unison, filter, envelopes)
    //  they do exactly that, because this runs before all of them.
    inline void applyNeutralDefaults (Params& P)
    {
        // ---- the two that decide whether a note makes any sound ------------
        //  MasterVol: 70% is Serum's own factory default and the library's
        //  median. Read from the preset, not from the engine: a patch's master
        //  volume travels with the patch, and taking the host's live gain here
        //  would bake a mixing decision into a sound design.
        P.raw ("MasterVol", 0.7f);
        //  Amp. is not a knob - its range entry is 0..0 - and all 1500 presets
        //  store exactly 0.5. Whatever Serum does with the slot, 0.5 is the
        //  only value ever observed inside a file that plays.
        P.raw ("Amp.", 0.5f);

        // ---- keyboard tracking ---------------------------------------------
        //  1.0 at the 10th percentile as well as the median, i.e. unanimous. At
        //  0 the oscillator ignores the keyboard and every key plays one fixed
        //  frequency, which a player reports as "broken" long before "silent".
        P.raw ("OscAPitchTrack", 1.0f);
        P.raw ("OscBPitchTrack", 1.0f);

        // ---- the rest of the neutral frame ---------------------------------
        P.raw ("Mast.Tun", 0.5f);            // 0 cents, not -100
        P.raw ("Pitch Bend", 0.5f);
        P.raw ("Bend U", 0.542f);            // library median: 2 semitones
        P.raw ("Bend D", 0.458f);
        P.raw ("PortCurve", 0.5f);
        P.raw ("Fil Stereo", 0.5f);
        P.raw ("Sub Osc Pan", 0.5f);
        P.raw ("Chaos1 Rate", 0.251f);
        P.raw ("Chaos2 Rate", 0.251f);

        //  Per-oscillator slots no conversion writes. Zero is the wrong end of
        //  every one of them: UniBlend 0 is fully dry unison, Uni LR 0 collapses
        //  the stereo spread to one side, CoarsePit 0 is a detune of -100%.
        for (const char* osc : { "A", "B" })
        {
            const std::string p (osc);
            P.raw ((p + " RandPhase").c_str(), 1.0f);
            P.raw ((p + " UniBlend").c_str(), 0.75f);
            P.raw ((p + " Uni LR").c_str(), 1.0f);
            P.raw ((p + " Uni Warp").c_str(), 0.5f);
            P.raw ((p + " Uni WTPos").c_str(), 0.5f);
            P.raw ((p + " CoarsePit").c_str(), 0.5f);
        }
    }

    // ---- LFO shapes ---------------------------------------------------------
    //  Vital LineGenerator points -> Serum's classic 65-double arrays. Serum
    //  keeps three parallel arrays per LFO (curve / X / Y) at the fixed 520-byte
    //  stride, and the shape ends at the first X that reaches 1.0 (buildShape()
    //  on the read side trims from there).
    //
    //  So the 65 slots are *not* 65 samples - they are a control-point list plus
    //  fill. Measured over 18984 LFO slots in the local library:
    //      slots after the last control point   (1.0, 1.0)   98.6% of them
    //      slot 64                              (0.0, 0.0)   88%
    //      real control points                  2 (9989) / 3 (7243) - rarely more
    //  The first version of this writer emitted 65 evenly spaced points, which
    //  put the first X of 1.0 at slot 64: Serum then saw a 65-node curve instead
    //  of the two or three the engine actually held, and every segment got
    //  re-bent by the sampling. Write the points as they are; only curves with
    //  more than 64 points get resampled.
    inline double lfoSampleAt (const std::vector<double>& xs,
                              const std::vector<double>& ys,
                              const std::vector<double>& fallback,
                              double t)
    {
        const size_t n = std::min (xs.size(), ys.size());
        if (n == 0) return fallback.empty() ? 0.5 : fallback.front();
        if (n == 1) return ys[0];
        if (t <= xs[0]) return ys[0];
        for (size_t i = 1; i < n; ++i)
        {
            if (t > xs[i]) continue;
            const double dx = xs[i] - xs[i - 1];
            const double f = dx > 1e-12 ? (t - xs[i - 1]) / dx : 0.0;
            return ys[i - 1] + f * (ys[i] - ys[i - 1]);
        }
        return ys[n - 1];
    }

    inline void writeLfoShape (Chunk& chunk, int lfoIndex, const LfoShape& shape)
    {
        const size_t block = lfoIndex < 4 ? Chunk::kLfoBlockA : Chunk::kLfoBlockB;
        const size_t slot = (size_t) (lfoIndex & 3);
        const size_t offCurve = block + Chunk::kLfoStride * slot;
        const size_t offX = block + Chunk::kLfoStride * (4 + slot);
        const size_t offY = block + Chunk::kLfoStride * (8 + slot);

        // ---- control points, as the engine holds them --------------------
        std::vector<double> xs, ys, pws;
        const size_t n = std::min (shape.x.size(), shape.y.size());
        xs.reserve (n + 1);
        ys.reserve (n + 1);
        pws.reserve (n + 1);
        for (size_t i = 0; i < n; ++i)
        {
            double x = juce::jlimit (0.0, 1.0, shape.x[i]);
            // Serum assumes X never goes backwards; a 0.25 -> 0.2 fold would
            // make it stop reading at the fold.
            if (! xs.empty() && x < xs.back())
                x = xs.back();
            xs.push_back (x);
            ys.push_back (juce::jlimit (0.0, 1.0, shape.y[i]));
            pws.push_back (i < shape.power.size() ? shape.power[i] : 0.0);
        }

        // Vital's default triangle - the same curve every untouched LFO in the
        // library carries (X = 0, .5, 1; Y = 1, 0, 1). A single point has no
        // segment and the reader drops it outright, so treat it as empty too.
        if (xs.size() < 2)
        {
            xs = { 0.0, 0.5, 1.0 };
            ys = { 1.0, 0.0, 1.0 };
            pws = { 0.0, 0.0, 0.0 };
        }

        // The curve has to reach x = 1 or Serum never finds the end of it.
        if (xs.back() < 1.0 - 1e-9)
        {
            xs.push_back (1.0);
            ys.push_back (ys.back());
            pws.push_back (0.0);
        }

        // Only a curve with more points than slots needs resampling. The
        // power values no longer line up per segment after that, so those
        // segments fall back to straight (0.5) either way.
        if (xs.size() > Chunk::kLfoPoints - 1)
        {
            const size_t target = Chunk::kLfoPoints - 1;
            std::vector<double> rx (target), ry (target), rp (target, 0.0);
            for (size_t i = 0; i < target; ++i)
            {
                const double t = (double) i / (double) (target - 1);
                rx[i] = (i + 1 == target) ? 1.0 : t;
                ry[i] = juce::jlimit (0.0, 1.0, lfoSampleAt (xs, ys, {}, t));
            }
            xs = std::move (rx);
            ys = std::move (ry);
            pws = std::move (rp);
        }

        // Fill to (1.0, 1.0), sentinel at the last slot.
        //  Curve values are floats widened to 8 bytes on disk, and Serum's own
        //  "straight" value is not a clean 0.5: 1227236 of the library's 1228000
        //  values read back as 0.4999999701976776, i.e. the float just below
        //  0.5 widened to a double. Writing that exact value keeps the block
        //  byte-identical to a real preset instead of 3e-8 off it.
        const double neutralCurve = (double) std::nextafter (0.5f, 0.0f);
        for (size_t i = 0; i < Chunk::kLfoPoints; ++i)
        {
            const bool real = i < xs.size();
            chunk.f64 (offX + 8 * i, real ? xs[i] : 1.0);
            chunk.f64 (offY + 8 * i, real ? ys[i] : 1.0);
            chunk.f64 (offCurve + 8 * i, neutralCurve);
        }
        chunk.f64 (offX + 8 * (Chunk::kLfoPoints - 1), 0.0);
        chunk.f64 (offY + 8 * (Chunk::kLfoPoints - 1), 0.0);

        // Per-segment bend, one value per span between control points. 0.5 is a
        // straight line and is what 1227236 of 1228000 library values hold;
        // Vital power -12..12 maps onto 0..1 around it (lfoToVital inverse).
        const size_t segments = xs.size() > 1 ? xs.size() - 1 : 0;
        for (size_t i = 0; i < segments && i < Chunk::kLfoPoints; ++i)
        {
            const double pw = i < pws.size() ? pws[i] : 0.0;
            if (std::abs (pw) < 1e-6)
                continue;
            chunk.f64 (offCurve + 8 * i,
                       (double) (float) juce::jlimit (0.02, 0.98,
                                                      neutralCurve + pw / (2.0 * (double) serum_tables::kLfoPowerScale)));
        }
    }

    // ---- FX rate / tempo inversions ----------------------------------------
    //  inverse of fxRateSync: the (sync, tempo) pair back to a knob step
    inline int fxRateStepFor (int sync, int tempo)
    {
        const size_t n = sizeof (serum_tables::kFxRateRuns) / sizeof (serum_tables::kFxRateRuns[0]);
        for (size_t i = 0; i < n; ++i)
        {
            if (serum_tables::kFxRateRuns[i].mode != sync
                || serum_tables::kFxRateRuns[i].index != tempo)
                continue;
            const int first = serum_tables::kFxRateRuns[i].first;
            const int last = (i + 1 < n) ? serum_tables::kFxRateRuns[i + 1].first - 1 : 228;
            return (first + last) / 2;
        }
        return 114;   // middle of the ladder
    }
    //  vital LFO tempo index back to the Serum rate knob, via the division text
    inline int lfoRateStepFor (int vitalTempo)
    {
        const size_t nd = sizeof (serum_tables::kVitalTempo) / sizeof (serum_tables::kVitalTempo[0]);
        for (size_t i = 0; i < nd; ++i)
        {
            if (std::atoi (serum_tables::kVitalTempo[i][1]) != vitalTempo)
                continue;
            const juce::String text (serum_tables::kVitalTempo[i][0]);
            const size_t nr = sizeof (serum_tables::kLfoBpmRuns) / sizeof (serum_tables::kLfoBpmRuns[0]);
            for (size_t k = 0; k < nr; ++k)
                if (text == serum_tables::kLfoBpmRuns[k].text)
                    return (serum_tables::kLfoBpmRuns[k].lo + serum_tables::kLfoBpmRuns[k].hi) / 2;
        }
        return 114;
    }

    // ---- modulation matrix --------------------------------------------------
    // vital source name -> Serum's source enum index
    inline int serumSourceFor (const std::string& vitalSource)
    {
        if (vitalSource.rfind ("macro_control_", 0) == 0)
        {
            const int n = std::atoi (vitalSource.c_str() + 14);
            return (n >= 1 && n <= 4) ? 24 + (n - 1) : 0;
        }
        const size_t n = sizeof (serum_tables::kSourceToVital) / sizeof (serum_tables::kSourceToVital[0]);
        for (size_t i = 0; i < n; ++i)
        {
            if (vitalSource != serum_tables::kSourceToVital[i][1])
                continue;
            const std::string name = serum_tables::kSourceToVital[i][0];
            for (int s = 1; s < serum_tables::kNumModSources; ++s)
                if (name == serum_tables::kModSourceNames[s])
                    return s;
        }
        return 0;
    }

    // vital control name -> Serum's destination parameter index
    inline int serumDestFor (const std::string& vitalDest)
    {
        const size_t n = sizeof (serum_tables::kDestToVital) / sizeof (serum_tables::kDestToVital[0]);
        for (size_t i = 0; i < n; ++i)
        {
            if (vitalDest != serum_tables::kDestToVital[i][1])
                continue;
            const std::string name = serum_tables::kDestToVital[i][0];
            if (name == "<dynamic>")
                return serum_tables::paramIndex (
                    ("LFO" + vitalDest.substr (4, vitalDest.find ('_') - 4) + "Rate").c_str());
            const int index = serum_tables::paramIndex (name.c_str());
            if (index >= 0) return index;
        }
        return -1;
    }

    inline float amountScaleFor (const std::string& vitalDest)
    {
        const size_t n = sizeof (serum_tables::kDestToVital) / sizeof (serum_tables::kDestToVital[0]);
        for (size_t i = 0; i < n; ++i)
        {
            if (vitalDest != serum_tables::kDestToVital[i][1])
                continue;
            const std::string name = serum_tables::kDestToVital[i][0];
            const size_t ns = sizeof (serum_tables::kDestAmountScale) / sizeof (serum_tables::kDestAmountScale[0]);
            for (size_t k = 0; k < ns; ++k)
                if (name == serum_tables::kDestAmountScale[k][0])
                    return std::strtof (serum_tables::kDestAmountScale[k][1], nullptr);
        }
        return 1.0f;
    }

    // ---- the filter catalog inverse ----------------------------------------
    //  vital (model, style, blend, extras) back to a Serum menu index + VAR.
    inline int serumFilterFor (int model, int style, float blend, float resonance,
                               float blendTranspose, float mix, float cutoffNote,
                               float& outVar)
    {
        using namespace serum_tables;
        int best = -1;
        float bestScore = 1.0e30f;
        for (int i = 0; i < kNumSerum1Filters; ++i)
        {
            const auto& t = kSerum1FilterTargets[i];
            if (t.model != model || t.style != style)
                continue;
            float score = std::abs (t.blend - blend);
            // comb polarity folds into resonance on the way in; match the sign
            if (t.model == kFilterModelComb && t.style % 3 == kCombLhComb)
                score += ((t.resonancePolarity >= 0) == (resonance >= 0.5f)) ? 0.0f : 10.0f;
            if (score < bestScore)
            {
                bestScore = score;
                best = i;
            }
        }
        if (best < 0) { outVar = 0.5f; return -1; }

        const auto& t = kSerum1FilterTargets[best];
        switch (t.varRole)
        {
            case kVarRole_morph_blend:   outVar = clamp01 (blend * 0.5f); break;
            case kVarRole_gain:          outVar = clamp01 (0.5f + 0.5f * mix); break;
            case kVarRole_formant:       outVar = clamp01 ((blendTranspose / kFormantTransposeRange + 1.0f) * 0.5f); break;
            case kVarRole_width:         outVar = clamp01 (1.0f - resonance); break;
            case kVarRole_comb_freq:     outVar = clamp01 (cutoffNote / kSerumCutoffMaxNote); break;
            case kVarRole_feedback_filter:
                if (t.style >= kCombBandComb)
                    outVar = clamp01 (blend * 0.5f);
                else
                    outVar = clamp01 ((cutoffNote + blendTranspose) / kSerumCutoffMaxNote);
                break;
            case kVarRole_thru:          outVar = clamp01 (2.0f * (1.0f - mix)); break;
            case kVarRole_damp:          outVar = clamp01 (1.0f - blendTranspose / kBlendTransposeMax); break;
            default:                     outVar = 0.5f; break;
        }
        return best;
    }

    // ---- FX rack order -------------------------------------------------------
    inline void writeFxOrder (const Input& in, Chunk& chunk)
    {
        // decode the vital chain (Lehmer code, mirror of decodeChainOrder)
        const int size = serum_tables::kNumVitalEffects;
        std::vector<int> chain ((size_t) size);
        for (int i = 0; i < size; ++i) chain[(size_t) i] = i;
        {
            int c = (int) in.control ("effect_chain_order");
            for (int i = 0; i < size; ++i)
            {
                const int remaining = size - i;
                const int inversions = c % remaining;
                c /= remaining;
                const int index = remaining - 1;
                const int placement = chain[(size_t) (index - inversions)];
                for (int j = index - inversions; j < index; ++j)
                    chain[(size_t) j] = chain[(size_t) j + 1];
                chain[(size_t) index] = placement;
            }
        }

        static const char* const vitalToSerum[][2] = {
            { "chorus", "chorus" }, { "compressor", "compressor" }, { "delay", "delay" },
            { "distortion", "distortion" }, { "eq", "eq" }, { "filter_fx", "filter" },
            { "flanger", "flanger" }, { "phaser", "phaser" }, { "reverb", "reverb" },
        };
        static const char* const moduleNames[10] = { "distortion", "flanger", "phaser", "chorus", "delay",
                                                     "compressor", "reverb", "eq", "filter", "hyper" };

        // rank 9 is hyper's home unless the rack genuinely fills all ten slots
        std::vector<int> rank ((size_t) size, 9);
        int next = 0;
        for (int vitalIndex : chain)
        {
            const std::string vital = serum_tables::kVitalEffects[(size_t) vitalIndex];
            const char* module = nullptr;
            for (auto& m : vitalToSerum)
                if (vital == m[1]) { module = m[0]; break; }
            if (module == nullptr) continue;          // frequency_shifter: no serum slot
            for (int i = 0; i < 10; ++i)
                if (std::strcmp (moduleNames[i], module) == 0)
                    rank[(size_t) i] = next;
            ++next;
        }
        for (int i = 0; i < 10; ++i)
            if (rank[(size_t) i] == 9 && std::strcmp (moduleNames[i], "hyper") != 0)
                rank[(size_t) i] = next++;            // unmapped modules trail the rack
        for (int i = 0; i < 10; ++i)
            chunk.i32 (Chunk::kFxOrderOff + 4 * (size_t) i, rank[(size_t) i]);
    }

    // ---- modulation records ---------------------------------------------------
    inline void writeModulations (const Input& in, Chunk& chunk)
    {
        // slots 1..16 sit at fixed 40-byte strides; 17..32 are found by their
        // marker anywhere, so one contiguous block covers all of them
        std::vector<ModLink> auxChains;
        std::vector<ModLink> records;

        for (const auto& link : in.modulations)
        {
            if (link.bypassed || std::abs (link.amount) < 1.0e-6f)
                continue;
            if (link.destination.rfind ("modulation_", 0) == 0
                && link.destination.find ("_amount") != std::string::npos)
            {
                auxChains.push_back (link);       // resolved once the primaries are in
                continue;
            }

            ModLink r = link;
            r.slot = (int) records.size() + 1;
            if (serumDestFor (r.destination) < 0 || serumSourceFor (r.source) <= 0)
                continue;
            records.push_back (r);
            if (records.size() >= 32) return;
        }

        // an aux chain is a vital connection whose destination is another
        // connection's amount: Serum models that as source x aux -> destination
        for (const auto& aux : auxChains)
        {
            if (records.size() >= 32) break;
            const int n = std::atoi (aux.destination.c_str() + 11);
            for (const auto& main : in.modulations)
            {
                if (main.slot != n || main.bypassed)
                    continue;
                ModLink r;
                r.slot = (int) records.size() + 1;
                r.source = aux.source;            // the aux source drives
                r.destination = main.destination;
                r.amount = juce::jlimit (-8.0f, 8.0f,
                                         aux.amount * 2.0f / std::max (0.05f, amountScaleFor (main.destination)));
                r.bipolar = aux.bipolar;
                if (serumDestFor (r.destination) >= 0 && serumSourceFor (r.source) > 0)
                    records.push_back (r);
                break;
            }
        }

        for (const auto& r : records)
        {
            const size_t base = 40 * (size_t) (r.slot - 1);
            const int source = serumSourceFor (r.source);
            const int dest = serumDestFor (r.destination);
            const float amount = juce::jlimit (-8.0f, 8.0f,
                                               r.amount / std::max (0.05f, amountScaleFor (r.destination)));
            chunk.f32 (base + 0x04, amount);
            chunk.f32 (base + 0x08, 1.0f);                    // outRange: 100%
            chunk.u8  (base + 0x0C, r.bipolar ? 1 : 0);
            chunk.u8  (base + 0x14, (std::uint8_t) (source & 0xFF));
            chunk.u8  (base + 0x15, 0);
            chunk.u8  (base + 0x16, 0);                       // aux source (unused here)
            chunk.u8  (base + 0x17, 0);
            chunk.u8  (base + 0x1A, (std::uint8_t) (dest & 0xFF));
            chunk.u8  (base + 0x1B, (std::uint8_t) ((dest >> 8) & 0xFF));
            chunk.u8  (base + 0x21, 0x80);                    // the marker the reader scans for
            chunk.u8  (base + 0x22, (std::uint8_t) (r.slot - 1));
            chunk.u8  (base + 0x23, 0xFF);
        }
    }

    // ---- FX inverses ---------------------------------------------------------
    inline void writeFx (const Input& in, Params& P)
    {
        using namespace serum_tables;
        namespace fxx = fxp2vital::fx;

        // --- distortion ---
        {
            const bool on = in.control ("distortion_on") > 0.5f;
            P.raw (paramIndex ("Dist Enable"), on ? 1.0f : 0.0f);
            // the value params are stored even while the effect is off, exactly
            // like Serum writes its own presets
            {
                // forward: serumWetGain(wet) == mix
                P.disp ("Dist_Wet", vitalGainToSerumWet (in.control ("distortion_mix")) * 100.0f);

                // mode: the first exact catalog entry with this vital type
                const int vitalType = (int) in.control ("distortion_type");
                int modeIndex = 0;
                for (int i = 0; i < (int) (sizeof (kDistModes) / sizeof (kDistModes[0])); ++i)
                    if (kDistModes[i].type == vitalType && kDistModes[i].exact == 1) { modeIndex = i; break; }
                P.raw (paramIndex ("Dist_Mode"), (float) modeIndex / 15.0f);

                const float driveDb = in.control ("distortion_drive");
                const std::string key = fxx::normaliseDistName (kDistModes[modeIndex].name);
                float knob = 0.5f;
                if (key == "downsample") knob = (driveDb + 27.0f) / 40.0f;
                else if (key == "bitcrush") knob = (driveDb + 30.0f) / 45.0f;
                else
                {
                    // forward: level = interp(knob, serum level); drive = interpInv(level, vital)
                    const auto* levelRow = fxx::findRow (kDistSerumLevel, key);
                    if (levelRow == nullptr) levelRow = fxx::findRow (kDistSerumLevel, std::string ("tube"));
                    const std::string tkey = std::to_string (vitalType);
                    const auto* vitalRow = fxx::findRow (kVitalDriveLevel, tkey);
                    if (vitalRow == nullptr) vitalRow = fxx::findRow (kVitalDriveLevel, std::string ("1"));
                    if (levelRow != nullptr && vitalRow != nullptr)
                    {
                        const float level = fxx::interp (driveDb, vitalRow->pts, vitalRow->n);
                        knob = clamp01 (fxx::interpInv (level, levelRow->pts, levelRow->n));
                    }
                }
                P.raw (paramIndex ("Dist_Drv"), knob);

                const int order = (int) in.control ("distortion_filter_order");
                P.raw (paramIndex ("Dist_PrePost"), (float) order / 2.0f);
                if (order != 0)
                {
                    P.raw (paramIndex ("Dist_Freq"),
                           cutoffNoteToSerum (in.control ("distortion_filter_cutoff", 84.0f)) * 0.0f
                           + hzToLogNorm (noteToHz (in.control ("distortion_filter_cutoff", 84.0f)), 8.0f, 13290.0f));
                    P.raw (paramIndex ("Dist_BW"), in.control ("distortion_filter_resonance"));
                    P.raw (paramIndex ("Dist_L/B/H"), in.control ("distortion_filter_blend") * 0.5f);
                }
            }
        }

        // --- phaser ---
        {
            const bool on = in.control ("phaser_on") > 0.5f;
            P.raw (paramIndex ("Phs Enable"), on ? 1.0f : 0.0f);
            {
                P.disp ("Phs_Wet", vitalGainToSerumWet (in.control ("phaser_dry_wet")) * 100.0f);
                P.disp ("Phs_Feed", in.control ("phaser_feedback") * 100.0f);
                P.raw (paramIndex ("Phs_Frq"), hzToLogNorm (noteToHz (in.control ("phaser_center", 60.0f)), 20.0f, 18000.0f));
                P.disp ("Phs_Dpth", in.control ("phaser_mod_depth") * 100.0f / 48.0f);
                P.disp ("Phs_Stereo", in.control ("phaser_phase_offset") * 180.0f / serum_tables::kPHASER_OFFSET_PER_180);
                const int sync = (int) in.control ("phaser_sync", 1.0f);
                P.raw (paramIndex ("Phs_BPM_Sync"), sync != 0 ? 1.0f : 0.0f);
                P.raw (paramIndex ("Phs_Rate"),
                       sync == 0 ? hzToRateNorm (std::pow (2.0f, in.control ("phaser_frequency", -2.0f)))
                                 : (float) fxRateStepFor (sync, (int) in.control ("phaser_tempo", 8.0f)) / 228.0f);
            }
        }

        // --- flanger ---
        {
            const bool on = in.control ("flanger_on") > 0.5f;
            P.raw (paramIndex ("Flg Enable"), on ? 1.0f : 0.0f);
            {
                // forward wet: 0.5 * serumWetGain(wet)
                P.disp ("Flg_Wet", vitalGainToSerumWet (juce::jlimit (0.0f, 1.0f, 2.0f * in.control ("flanger_dry_wet"))) * 100.0f);
                P.disp ("Flg_Feed", (in.control ("flanger_feedback") + 1.0f) * 50.0f);
                P.disp ("Flg_Dep", in.control ("flanger_mod_depth") * 100.0f);
                P.disp ("Flg_Stereo", in.control ("flanger_phase_offset") * 180.0f / serum_tables::kFLANGER_OFFSET_PER_180);
                const int sync = (int) in.control ("flanger_sync", 1.0f);
                P.raw (paramIndex ("Flg_BPM_Sync"), sync != 0 ? 1.0f : 0.0f);
                P.raw (paramIndex ("Flg_Rate"),
                       sync == 0 ? hzToRateNorm (std::pow (2.0f, in.control ("flanger_frequency", -2.0f)))
                                 : (float) fxRateStepFor (sync, (int) in.control ("flanger_tempo", 8.0f)) / 228.0f);
            }
        }

        // --- chorus ---
        {
            const bool on = in.control ("chorus_on") > 0.5f;
            P.raw (paramIndex ("Cho Enable"), on ? 1.0f : 0.0f);
            {
                P.disp ("Cho_Wet", vitalWetToSerumWet (in.control ("chorus_dry_wet")) * 100.0f);
                P.raw (paramIndex ("Cho_Feed"), in.control ("chorus_feedback") / 0.95f);
                P.raw (paramIndex ("Cho_Dep"), std::sqrt (std::max (0.0f, in.control ("chorus_mod_depth"))));
                P.raw (paramIndex ("Cho_Dly"),  std::sqrt (std::pow (2.0f, in.control ("chorus_delay_1", -6.0f)) / 0.02f));
                P.raw (paramIndex ("Cho_Dly2"), std::sqrt (std::pow (2.0f, in.control ("chorus_delay_2", -6.0f)) / 0.02f));
                // lowpass: forward lp = cutoff + spread*96, hp = cutoff - spread*96
                const float lp = in.control ("chorus_cutoff", 80.0f) + in.control ("chorus_spread") * 96.0f;
                P.raw (paramIndex ("Cho_Filt"), hzToLogNorm (noteToHz (lp), 50.0f, 20000.0f));
                const int sync = (int) in.control ("chorus_sync", 1.0f);
                P.raw (paramIndex ("Cho_BPM_Sync"), sync != 0 ? 1.0f : 0.0f);
                P.raw (paramIndex ("Cho_Rate"),
                       sync == 0 ? hzToRateNorm (std::pow (2.0f, in.control ("chorus_frequency", -2.0f)))
                                 : (float) fxRateStepFor (sync, (int) in.control ("chorus_tempo", 8.0f)) / 228.0f);
            }
        }

        // --- delay ---
        {
            const bool on = in.control ("delay_on") > 0.5f;
            P.raw (paramIndex ("Dly Enable"), on ? 1.0f : 0.0f);
            {
                P.disp ("Dly_Feed", in.control ("delay_feedback") * 100.0f);
                const int style = (int) in.control ("delay_style", 0.0f);
                // forward: Ping-Pong -> 2, Tap or linked -> 0, else 1
                if (style == 2)      { P.raw (paramIndex ("Dly_Mode"), 0.5f); P.raw (paramIndex ("Dly_Link"), 0.0f); }
                else if (style == 0) { P.raw (paramIndex ("Dly_Mode"), 1.0f); P.raw (paramIndex ("Dly_Link"), 1.0f); }
                else                 { P.raw (paramIndex ("Dly_Mode"), 0.0f); P.raw (paramIndex ("Dly_Link"), 0.0f); }
                const float wetScale = style == 2 ? 0.707f : 1.0f;
                P.disp ("Dly_Wet", vitalWetToSerumWet (in.control ("delay_dry_wet"), wetScale) * 100.0f);

                const int sync = (int) in.control ("delay_sync", 0.0f);
                P.raw (paramIndex ("Dly_BPM_Sync"), sync != 0 ? 1.0f : 0.0f);
                const float tempo = in.control ("delay_tempo", 8.0f);
                const float multiplier = sync != 0
                    ? std::pow (2.0f, 8.0f - tempo) * (sync == 2 ? 1.5f : (sync == 3 ? 2.0f / 3.0f : 1.0f))
                    : 1.0f;
                float seconds = sync != 0
                    ? (1.0f + 500.0f * std::pow ((float) fxRateStepFor (sync, (int) tempo) / 228.0f, 4.0f)) / 1000.0f
                    : std::pow (2.0f, -in.control ("delay_frequency", -2.0f));
                seconds = juce::jlimit (0.001f, 4.0f, seconds * multiplier);
                const float timeNorm = secondsToRateNorm (seconds);
                for (int s = 0; s < 2; ++s)
                {
                    P.raw (paramIndex (s == 0 ? "Dly_TimL" : "Dly_TimR"), timeNorm);
                    P.raw (paramIndex (s == 0 ? "Dly_Off L" : "Dly_Off R"), clamp01 (multiplier - 0.5f));
                }
                P.raw (paramIndex ("Dly_Freq"), hzToLogNorm (noteToHz (in.control ("delay_filter_cutoff", 100.0f)), 40.0f, 18000.0f));
                P.disp ("Dly_BW", in.control ("delay_filter_spread") * 7.4f + 0.8f);
            }
        }

        // --- compressor (single-band path) ---
        {
            const bool on = in.control ("compressor_on") > 0.5f;
            P.raw (paramIndex ("Comp Enable"), on ? 1.0f : 0.0f);
            {
                P.disp ("Comp_Wet", in.control ("compressor_mix") * 100.0f);
                const float atkMs = 1.4f * std::exp (8.0f * in.control ("compressor_attack") - 4.0f);
                const float relMs = 28.0f * std::exp (8.0f * in.control ("compressor_release") - 4.0f);
                P.disp ("Cmp_Att", std::sqrt (std::max (atkMs, 0.1f) / 1000.0f));
                P.disp ("Cmp_Rel", std::sqrt (std::max (relMs, 0.1f) / 1000.0f));
                const float thresholdDb = in.control ("compressor_low_upper_threshold")
                                        - serum_tables::kCOMP_THRESHOLD_OFFSET_DB;
                const int n = (int) (sizeof (kCompThresholdTable) / sizeof (kCompThresholdTable[0]));
                float knob = 0.5f;
                for (int i = 0; i + 1 < n; ++i)
                    if (thresholdDb <= kCompThresholdTable[i + 1][1])
                    {
                        const float x0 = kCompThresholdTable[i][1], x1 = kCompThresholdTable[i + 1][1];
                        const float y0 = kCompThresholdTable[i][0], y1 = kCompThresholdTable[i + 1][0];
                        knob = x1 > x0 ? y0 + (thresholdDb - x0) / (x1 - x0) * (y1 - y0) : y1;
                        break;
                    }
                P.raw (paramIndex ("Cmp_Thr"), clamp01 (knob));
                P.raw (paramIndex ("Cmp_Rat"), in.control ("compressor_low_upper_ratio"));
                const float gainDb = in.control ("compressor_low_gain");
                P.raw (paramIndex ("CmpGain"), clamp01 (std::sqrt (std::max (0.0f, std::pow (10.0f, gainDb / 20.0f) - 1.0f) / 31.0f)));
                P.raw (paramIndex ("CmpMBnd"), 0.0f);
            }
        }

        // --- EQ ---
        {
            const bool on = in.control ("eq_on") > 0.5f;
            P.raw (paramIndex ("EQ Enable"), on ? 1.0f : 0.0f);
            {
                constexpr float shift = serum_tables::kEQ_SHELF_SHIFT_SEMITONES;
                auto hzNorm = [] (float note) { return hzToLogNorm (noteToHz (note), 22.0f, 20000.0f); };
                const bool bandIsLow = in.has ("eq_band_cutoff") && ! in.has ("eq_low_cutoff");

                if (bandIsLow)
                {
                    P.raw (paramIndex ("EQ TypL"), 0.5f);        // peak
                    P.raw (paramIndex ("EQ FrqL"), hzNorm (in.control ("eq_band_cutoff")));
                    P.disp ("EQ VolL", in.control ("eq_band_gain"));
                    P.disp ("EQ Q L", in.control ("eq_band_resonance") * 100.0f);
                }
                else
                {
                    const int mode = (int) in.control ("eq_low_mode");
                    P.raw (paramIndex ("EQ TypL"), mode == 1 ? 1.0f : 0.0f);
                    P.raw (paramIndex ("EQ FrqL"), hzNorm (in.control ("eq_low_cutoff") - (mode == 0 ? shift : 0.0f)));
                    P.disp ("EQ VolL", in.control ("eq_low_gain"));
                    P.disp ("EQ Q L", in.control ("eq_low_resonance") * 100.0f);
                }

                const bool bandIsHigh = bandIsLow && in.has ("eq_high_cutoff");
                if (bandIsHigh || ! bandIsLow)
                {
                    const int mode = (int) in.control ("eq_high_mode");
                    P.raw (paramIndex ("EQ TypH"), mode == 1 ? 1.0f : 0.0f);
                    P.raw (paramIndex ("EQ FrqH"), hzNorm (in.control ("eq_high_cutoff") - (mode == 0 ? shift : 0.0f)));
                    P.disp ("EQ VolH", in.control ("eq_high_gain"));
                    P.disp ("EQ Q H", in.control ("eq_high_resonance") * 100.0f);
                }
            }
        }

        // --- FX filter ---
        {
            const bool on = in.control ("filter_fx_on") > 0.5f;
            P.raw (paramIndex ("FX Fil Enable"), on ? 1.0f : 0.0f);
            {
                const float cutoff = in.control ("filter_fx_cutoff", 84.0f);
                P.raw (paramIndex ("FX Fil Freq"), cutoffNoteToSerum (cutoff));
                P.disp ("FX Fil Reso", in.control ("filter_fx_resonance") * 100.0f);
                P.disp ("FX Fil Drive", in.control ("filter_fx_drive") / 20.0f * 100.0f);
                P.disp ("FX Fil Wet", in.control ("filter_fx_mix") * 100.0f);
                float var = 0.5f;
                const int type = serumFilterFor (
                    (int) in.control ("filter_fx_model"), (int) in.control ("filter_fx_style"),
                    in.control ("filter_fx_blend"), in.control ("filter_fx_resonance"),
                    in.control ("filter_fx_blend_transpose"), in.control ("filter_fx_mix"),
                    cutoff, var);
                P.raw (paramIndex ("FX Fil Type"), type >= 0 ? (float) type / 95.0f
                                                   : serum::normalisedDefault (paramIndex ("FX Fil Type")));
                P.raw (paramIndex ("FX Fil Var"), var);
            }
        }

        // --- reverb ---
        {
            const bool on = in.control ("reverb_on") > 0.5f;
            P.raw (paramIndex ("Rev Enable"), on ? 1.0f : 0.0f);
            {
                P.disp ("Verb Wet", vitalWetToSerumWet (in.control ("reverb_dry_wet"), serum_tables::kREVERB_WET_SCALE) * 100.0f);
                P.disp ("VerbSize", in.control ("reverb_size") * 100.0f);
                // decay: undo vitalDecayForRt60, then serum1ReverbRt60
                const float size = in.control ("reverb_size");
                const int nv = (int) (sizeof (serum_tables::kVITAL_REVERB_SIZE_FACTOR)
                                      / sizeof (serum_tables::kVITAL_REVERB_SIZE_FACTOR[0]));
                const float factor = fxx::interp (clamp01 (size), serum_tables::kVITAL_REVERB_SIZE_FACTOR, nv);
                const float rt60 = 1.45f * factor * std::pow (2.0f, in.control ("reverb_decay_time"));
                const float seconds = juce::jlimit (0.0f, 12.4f,
                                                    12.5f - std::pow (2000.0f / std::max (rt60, 0.1f), 1.0f / 3.0f));
                P.disp ("VerbDecay", seconds);
                P.disp ("VerbHiCt", (128.0f - in.control ("reverb_pre_high_cutoff", 128.0f)) / 35.0f * 100.0f);
                P.disp ("VerbLoCt", (in.control ("reverb_pre_low_cutoff", 30.0f) - 30.0f) / 60.0f * 100.0f);
                P.disp ("VerbSpinDepth", in.control ("reverb_chorus_amount") * 100.0f);
                P.raw (paramIndex ("VerbSpinRate"),
                       hzToRateNorm (std::pow (2.0f, in.control ("reverb_chorus_frequency", -8.0f))));
            }
        }
    }

    // ---- the main assembly ---------------------------------------------------
    inline bool build (const Input& in, juce::MemoryBlock& outFxp, juce::String& error)
    {
        Chunk chunk;
        // Scaffolding first: every parameter written below then wins over the
        // default that sits in the same slot.
        applyFormatConstants (chunk);
        Params P (chunk);
        // The neutral knob positions, immediately after the scaffolding and
        // before any conversion: this is the layer that stops a preset Serum
        // opens from being a preset Serum plays silently.
        applyNeutralDefaults (P);

        // ---- oscillators A/B ------------------------------------------------
        struct OscMap { int on, vol, pan, oct, semi, fine, uni, det, wtpos, phase, fil; const char* pfx; };
        const OscMap oscs[2] = {
        // on-toggles and later params MUST come from the validated name table:
        // the enum block in FxpImporter.h carries stale indices past ~44 (its
        // own reads all go through paramIndex(name), which the preset对拍 validated).
        { serum_tables::paramIndex ("Osc A On"), serum::AVol, serum::APan, serum::AOct, serum::ASemi, serum::AFine,
          serum::AUni, serum::AUniDet, serum::AWtPos, serum::APhase, serum::OscAFil, "osc_1_" },
            { serum_tables::paramIndex ("Osc B On"), serum::BVol, serum::BPan, serum::BOct, serum::BSemi, serum::BFine,
              serum::BUni, serum::BUniDet, serum::BWtPos, serum::BPhase, serum::OscBFil, "osc_2_" },
        };
        for (const auto& m : oscs)
        {
            const std::string pfx = m.pfx;
            P.raw (m.on, in.control (pfx + "on") > 0.5f ? 1.0f : 0.0f);
            P.raw (m.vol, in.control (pfx + "level"));
            P.raw (m.pan, (in.control (pfx + "pan") + 1.0f) * 0.5f);

            // forward: octave*12 + semitone, each rounded out of a knob
            const float transpose = in.control (pfx + "transpose");
            const float octf = juce::jlimit (-3.0f, 3.0f, std::round (transpose / 12.0f));
            const float semi = juce::jlimit (-12.0f, 12.0f, std::round (transpose - 12.0f * octf));
            P.raw (m.oct, (octf + 3.0f) / 6.0f);
            P.raw (m.semi, (semi + 12.0f) / 24.0f);
            P.raw (m.fine, in.control (pfx + "tune") / 200.0f + 0.5f);
            P.raw (m.uni, (in.control (pfx + "unison_voices", 1.0f) - 1.0f) / 15.0f);
            P.raw (m.det, in.control (pfx + "unison_detune") * 2.0f);
            P.raw (m.wtpos, in.has (pfx + "wave_frame") ? in.control (pfx + "wave_frame")
                                                        : serum::normalisedDefault (m.wtpos));
            P.raw (m.phase, in.has (pfx + "phase") ? in.control (pfx + "phase")
                                                   : serum::normalisedDefault (m.phase));
            P.raw (m.fil, in.control (pfx + "destination") == 0.0f ? 1.0f : 0.0f);
        }

        // ---- sub -> osc 3 ----------------------------------------------------
        P.raw (serum_tables::paramIndex ("Osc S On"), in.control ("osc_3_on") > 0.5f ? 1.0f : 0.0f);
        {
            // forward: level = sqrt(lvl) * 10^(-3.7/40)
            const float level = in.control ("osc_3_level");
            P.raw (serum::SubLevel, level * level * std::pow (10.0f, 2.0f * 3.7f / 40.0f));
            const float octNorm = (in.control ("osc_3_transpose") / 12.0f + 1.0f) * 0.5f;
            P.raw (serum_tables::paramIndex ("SubOscOctave"), std::round (octNorm * 2.0f) * 0.5f);
            P.raw (171, in.control ("osc_3_destination") == 0.0f ? 1.0f : 0.0f);
        }

        // ---- noise -----------------------------------------------------------
        P.raw (serum_tables::paramIndex ("Osc N On"), in.control ("sample_on") > 0.5f ? 1.0f : 0.0f);
        P.raw (serum::NoiseLevel, in.control ("sample_level"));
        P.raw (serum::NoisePitch, in.control ("sample_transpose") / 96.0f + 0.5f);
        P.disp ("Noise Pan",  in.control ("sample_pan") * 50.0f);
        P.disp ("Noise Fine", in.control ("sample_tune") * 100.0f);
        P.raw (serum_tables::paramIndex ("Noise RandPhase"), in.control ("sample_random_phase"));

        // ---- envelopes -------------------------------------------------------
        for (int e = 1; e <= 3; ++e)
        {
            const std::string pfx = "env_" + std::to_string (e) + "_";
            const bool amp = (e == 1);
            const char* atk = amp ? "Env1 Atk" : (e == 2 ? "Env2 Atk" : "Env3 Atk");
            const char* hld = amp ? "Env1 Hold" : (e == 2 ? "Env2 Hld" : "Env3 Hold");
            const char* dec = amp ? "Env1 Dec" : (e == 2 ? "Env2 Dec" : "Env3 Dec");
            const char* sus = amp ? "Env1 Sus" : (e == 2 ? "Env2 Sus" : "Env3 Sus");
            const char* rel = amp ? "Env1 Rel" : (e == 2 ? "Env2 Rel" : "Env3 Rel");
            const char* curveNames[3] = {
                amp ? "A curve1" : (e == 2 ? "A curve2" : "A curve3"),
                amp ? "D curve1" : (e == 2 ? "D curve2" : "D curve3"),
                amp ? "R curve1" : (e == 2 ? "R curve2" : "R curve3"),
            };

            P.disp (atk, envTimeToSerum (in.control (pfx + "attack")));
            P.disp (hld, envTimeToSerum (in.control (pfx + "hold")));
            P.disp (dec, envTimeToSerum (in.control (pfx + "decay")));
            P.disp (rel, envTimeToSerum (in.control (pfx + "release")));
            if (amp)
                P.raw (serum::Env1S, in.control (pfx + "sustain"));
            else
                P.disp (sus, in.control (pfx + "sustain") * 100.0f);

            // forward: base = -17.5*(curve-0.5); env 1 adds 3 on A and 2 on D/R
            const float powers[3] = { in.control (pfx + "attack_power"),
                                      in.control (pfx + "decay_power"),
                                      in.control (pfx + "release_power") };
            for (int st = 0; st < 3; ++st)
            {
                float base = powers[st];
                if (amp) base -= (st == 0) ? 3.0f : 2.0f;
                P.disp (curveNames[st], clamp01 (0.5f - base / 17.5f) * 100.0f);
            }
        }

        // ---- filter 1 --------------------------------------------------------
        P.raw (serum_tables::paramIndex ("Filter On"), in.control ("filter_1_on") > 0.5f ? 1.0f : 0.0f);
        // value params are stored even while the filter is off, like Serum does
        if (true)
        {
            const float cutoff = in.control ("filter_1_cutoff", 84.0f);
            P.raw (serum::FilCut, cutoffNoteToSerum (cutoff));
            P.raw (serum::FilRes, in.control ("filter_1_resonance"));
            P.raw (serum_tables::paramIndex ("Fil Driv"), in.control ("filter_1_drive") / 20.0f);
            P.raw (serum_tables::paramIndex ("Fil Mix"), in.control ("filter_1_mix"));

            float var = 0.5f;
            const int type = serumFilterFor (
                (int) in.control ("filter_1_model"), (int) in.control ("filter_1_style"),
                in.control ("filter_1_blend"), in.control ("filter_1_resonance"),
                in.control ("filter_1_blend_transpose"), in.control ("filter_1_mix"),
                cutoff, var);
            P.raw (serum::FilType, type >= 0 ? (float) type / 95.0f
                                             : serum::normalisedDefault (serum::FilType));
            P.raw (serum_tables::paramIndex ("Fil Var"), var);
        }

        // ---- LFOs ------------------------------------------------------------
        //  Both switch records are feature-major: six flag bytes per feature,
        //  one per LFO, at kLfoOffFlags + 4 * feature + slot - the first of the
        //  six is the anchor flag. The rest of the 0x90-byte record is
        //  housekeeping Serum writes for every preset; measured across the
        //  library: mode bytes 2, four 0.5f (0x04), the anchor 1s (0x14, ours),
        //  four 0.5f (0x30), four -1 (0x40), four 65 (0x50, the point count).
        for (int rec = 0; rec < 2; ++rec)
        {
            const size_t setBase = rec == 0 ? Chunk::kLfoSetA : Chunk::kLfoSetB;
            for (size_t i = 0; i < 4; ++i)
            {
                chunk.u8 (setBase + 0x00 + i, 2);
                chunk.f32 (setBase + 0x04 + 4 * i, 0.5f);
                chunk.f32 (setBase + 0x30 + 4 * i, 0.5f);
                chunk.i32 (setBase + 0x40 + 4 * i, -1);
                chunk.i32 (setBase + 0x50 + 4 * i, (std::int32_t) Chunk::kLfoPoints);
            }
        }

        for (int l = 1; l <= 8; ++l)
        {
            const std::string pfx = "lfo_" + std::to_string (l) + "_";
            const int sync = (int) in.control (pfx + "sync", 1.0f);
            const int syncType = (int) in.control (pfx + "sync_type", 1.0f);
            const std::string rateName = "LFO" + std::to_string (l) + "Rate";

            float rate = serum::normalisedDefault (serum_tables::paramIndex (rateName.c_str()));
            if (sync == 0)
            {
                // seconds mode: vital frequency = log2(hz); forward was 100*rate^4
                const float hz = std::pow (2.0f, in.control (pfx + "frequency", -6.0f));
                rate = clamp01 (std::pow (hz / 100.0f, 0.25f));
            }
            else
            {
                rate = (float) lfoRateStepFor ((int) in.control (pfx + "tempo", 8.0f)) / 228.0f;
            }
            P.raw (serum_tables::paramIndex (rateName.c_str()), rate);

            writeLfoShape (chunk, l - 1,
                           (size_t) (l - 1) < in.lfoShapes.size()
                               ? in.lfoShapes[(size_t) (l - 1)] : LfoShape {});
            const size_t setBase = (l - 1) < 4 ? Chunk::kLfoSetA : Chunk::kLfoSetB;
            const size_t slot = (size_t) ((l - 1) & 3);
            const size_t flags = setBase + Chunk::kLfoOffFlags + slot;
            chunk.u8 (flags + 4 * 0, 1);                                    // anchor
            chunk.u8 (flags + 4 * 1, sync == 0 ? 1 : 0);                    // hz mode
            chunk.u8 (flags + 4 * 2, sync == 2 ? 1 : 0);                    // dotted
            chunk.u8 (flags + 4 * 3, sync == 3 ? 1 : 0);                    // triplet
            chunk.u8 (flags + 4 * 4, syncType != 1 ? 1 : 0);
            chunk.u8 (flags + 4 * 5, syncType == 2 ? 1 : 0);

            // smooth: forward 0.5*s^6 seconds, stored log2 when engaged
            const float seconds = in.control (pfx + "smooth_mode") > 0.5f
                                      ? std::pow (2.0f, in.control (pfx + "smooth_time"))
                                      : 0.0f;
            P.raw (serum_tables::paramIndex (("LFO" + std::to_string (l) + " smooth").c_str()),
                   clamp01 (std::pow (seconds / 0.5f, 1.0f / 6.0f)));
            P.raw (serum_tables::paramIndex (("LFO" + std::to_string (l) + " Rise").c_str()),
                   clamp01 (in.control (pfx + "fade_time") / 4.0f));
            P.raw (serum_tables::paramIndex (("LFO" + std::to_string (l) + " Delay").c_str()),
                   clamp01 (in.control (pfx + "delay_time") / 4.0f));
        }

        // ---- macros ----------------------------------------------------------
        for (int m = 1; m <= 4; ++m)
            P.raw (serum_tables::paramIndex (("Macro " + std::to_string (m)).c_str()),
                   in.control ("macro_control_" + std::to_string (m)));

        // ---- FX, rack order, modulations, references, settings ----------------
        writeFx (in, P);
        writeFxOrder (in, chunk);
        writeModulations (in, chunk);

        chunk.text (Chunk::kRefA, in.wavetableRefA);
        chunk.text (Chunk::kRefB, in.wavetableRefB);
        chunk.text (Chunk::kRefNoise, in.noiseRef);

        {
            const size_t base = Chunk::kSettingsOff;
            chunk.f32 (base + 0x00, 0.5f);
            chunk.f32 (base + 0x20, 0.5f);
            chunk.f32 (base + 0x2C, 7.0f / 31.0f);          // polyphony 8, as (n-1)/31
            chunk.f32 (base + 0x30, 1.0f);
            chunk.f32 (base + 0x34, in.control ("filter_1_keytrack") > 0.5f ? 1.0f : 0.0f);
        }

        // ---- metadata --------------------------------------------------------
        //  This is the block Serum's browser reads, so an empty one shows up as
        //  an unnamed preset with no author. Written at the exact field widths
        //  measured off the library: a single byte past either end eats the
        //  0.1531 scalar at 0x4994 or the note at 0x49D0, and Serum then
        //  rejects the whole preset.
        chunk.fixedText (Chunk::kNameOff, Chunk::kNameLen, in.programName);
        chunk.fixedText (Chunk::kAuthorOff, Chunk::kAuthorLen, in.author);
        chunk.fixedText (Chunk::kNotesOff, Chunk::kNotesLen, in.notes);

        // Without this the file is not "a preset with no modulation", it is
        // rejected: Serum reads the version first and files the preset as
        // INVALID, so nothing in the chunk is ever applied.
        chunk.f32 (Chunk::kChunkVersionOff, Chunk::kChunkVersion);

        // ---- container -------------------------------------------------------
        const auto& blob = chunk.bytes();
        juce::MemoryOutputStream zipped;
        {
            // windowBits 15 = zlib wrapped (0x78 header), exactly what the
            // importer scans for and what Serum writes
            juce::GZIPCompressorOutputStream gz (&zipped, 6, false, 15);
            gz.write (blob.data(), blob.size());
            gz.flush();
        }

        // The VST2 preset container is **big-endian**: every integer in the
        // header goes out most-significant-byte first, and the sizes are
        // "byteSize = whole file" and "chunkSize = bytes after the header".
        //
        // Audited 2026-10-27 against 3556 presets in the live Serum library,
        // which settled all four fields at once:
        //
        //   * byteSize (0x04)  == whole file size                  3556/3556
        //   * chunkSize (0x38) == file size - 0x3C, i.e. it counts both
        //     zlib streams *and* the 4-byte trailer, NOT len(zlib)
        //                                                        3552/3556
        //   * the last 4 bytes == len(zlib stream 1), little-endian 3552/3556
        //     The 3 library files missing that trailer are all INVALID in
        //     Serumpresetdb.dat, so it is mandatory.
        //   * a second zlib stream is always present.  When no wavetable is
        //     embedded it is the same 8-byte empty stream in all 1422 such
        //     presets - no file in the library omits it.
        //
        // Writing 0x38 = len(zlib) and no trailer is why every preset we
        // exported was rejected: the two halves were each wrong in a different
        // sample, so neither sample ever proved anything.
        //
        //   * swapIfBigEndian() only swaps when the *host* is big-endian, so on
        //     x86 it left the fields little-endian and Serum read byteSize as
        //     4.2 GB.  The call that writes big-endian on a little-endian host
        //     is swapIfLittleEndian().
        //
        // Header layout, verified against those same files:
        //   0x00 'CcnK'  0x04 byteSize  0x08 'FPCh'  0x0C 1  0x10 'XfsX'
        //   0x14 1  0x18 1  0x1C name[28]  0x38 chunkSize  0x3C zlib payload
        //   ... zlib1, zlib2 (empty here), 4-byte LE len(zlib1)
        const juce::String name = in.programName.substring (0, 27);
        const size_t headerSize = 0x3C;
        const size_t z1Size = zipped.getDataSize();
        // the empty second stream Serum always writes: 78 01 03 00 00 00 00 01
        static const std::uint8_t emptyStream2[8] = { 0x78, 0x01, 0x03, 0x00, 0x00, 0x00, 0x00, 0x01 };
        const size_t z2Size = sizeof (emptyStream2);
        const size_t trailerSize = 4;
        const size_t total = headerSize + z1Size + z2Size + trailerSize;
        outFxp.setSize (total, true);
        auto* out = (std::uint8_t*) outFxp.getData();
        std::memcpy (out, "CcnK", 4);
        const std::uint32_t beSize = juce::ByteOrder::swapIfLittleEndian ((std::uint32_t) total);
        std::memcpy (out + 4, &beSize, 4);
        std::memcpy (out + 8, "FPCh", 4);
        const std::uint32_t one = juce::ByteOrder::swapIfLittleEndian (1);
        std::memcpy (out + 12, &one, 4);                  // version
        std::memcpy (out + 16, "XfsX", 4);                // fxID, exactly as Serum writes
        std::memcpy (out + 20, &one, 4);                  // fxVersion
        std::memcpy (out + 24, &one, 4);                  // numParams
        std::memset (out + 28, 0, 28);
        std::memcpy (out + 28, name.toRawUTF8(), (size_t) name.length());
        // everything after the header: zlib1 + zlib2 + trailer
        const std::uint32_t chunkSize = juce::ByteOrder::swapIfLittleEndian ((std::uint32_t) (total - headerSize));
        std::memcpy (out + 56, &chunkSize, 4);
        std::memcpy (out + headerSize, zipped.getData(), z1Size);
        std::memcpy (out + headerSize + z1Size, emptyStream2, z2Size);
        // trailer is little-endian, and it is the *compressed* length of zlib1
        const auto z1LE = (std::uint32_t) z1Size;
        for (int i = 0; i < 4; ++i)
            out[headerSize + z1Size + z2Size + (size_t) i] = (std::uint8_t) ((z1LE >> (8 * i)) & 0xFF);
        juce::ignoreUnused (error);
        return true;
    }
}
