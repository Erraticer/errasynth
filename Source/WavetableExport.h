#pragma once
// The write side of "a wavetable as a .wav": what a Serum preset can point at.
//
// Why this exists
// ---------------
// A Serum 1 .fxp holds a *reference* to a table on disk, never the audio - the
// read side is FxpImporter.h, which reads three fixed 512-byte text slots:
//   0x3C08 osc A, 0x3E08 osc B, 0x4008 noise.
// Measured on this machine's 3689 Serum presets, every one of the 2669 filled
// osc-A slots but two is a path *relative to Serum Presets/Tables*:
//   "Analog/Basic Shapes.wav"   (2296)
//   "\Analog\Basic Shapes.wav"  (373)
//   "Sin to Square.wav"         (2)
// and Tables/ itself holds no .wav at the root at all - only subdirectories
// (Analog, Digital, Spectral, User, Vowel ...).  So a bare table name, which is
// what the exporter used to write, can never resolve, and Serum fell back to
// its default table on every export.
//
// Our engine's table is a *generator description* (groups / components /
// keyframes) that lives inside .vital and .errasynth - there is no .wav behind
// it to name.  So export writes one: the rendered frames, in the shape Serum's
// own wavetable files have.
//
// The shape
// ---------
// 2048 samples per frame, frames written back to back, one channel, float32,
// 44.1 kHz.  Serum slices the file into 2048-sample frames and takes the frame
// count from the length, which is why nothing else has to be recorded - and why
// the count has to be exactly the number of cycles we mean to ship.
//
// 257 vs 256: the engine holds `vital::kNumOscillatorWaveFrames` = 257 frames,
// where the last one is the interpolation endpoint (position 1.0, i.e. the same
// place a loop lands).  Serum's tables are 256, and its own import path in this
// codebase caps at 256 (FxpVitalConverter::wavetableToJson), so the endpoint is
// dropped rather than shipped as a 257th cycle.  Dropping it keeps
// export -> import -> export identical, and it is the frame a loop never plays.

#include "wavetable.h"

#include <memory>

namespace errawt_export
{
    inline constexpr int    kSerumFrameSize = 2048;
    inline constexpr int    kSerumMaxFrames = 256;
    inline constexpr double kSerumTableRate = 44100.0;

    // Frames a written file will hold for this table: the engine's own count,
    // clipped to Serum's 256 (see the note above).
    inline int serumFrameCount (vital::Wavetable& table)
    {
        auto* data = table.getAllData();
        if (data == nullptr || data->num_frames <= 0)
            return 0;
        return juce::jmin (data->num_frames, kSerumMaxFrames);
    }

    // Writes `table` to `target` as a Serum-shaped wavetable .wav.
    // Returns false with a reason in `error`; the caller's preset write does not
    // depend on this, so nothing here throws or asserts.
    inline bool writeSerumTableWav (const juce::File& target,
                                    vital::Wavetable& table,
                                    juce::String& error)
    {
        const int frames = serumFrameCount (table);
        if (frames <= 0)
        {
            error = "the table has no frames";
            return false;
        }

        if (! target.getParentDirectory().exists()
            && ! target.getParentDirectory().createDirectory())
        {
            error = "cannot create " + target.getParentDirectory().getFileName();
            return false;
        }

        // Rewrite in place rather than appending: saving a preset under a name
        // that already has a table means the table changed with it.
        target.deleteFile();

        auto stream = std::unique_ptr<juce::FileOutputStream> (target.createOutputStream());
        if (stream == nullptr)
        {
            error = "cannot open " + target.getFileName() + " for writing";
            return false;
        }

        // Written by hand, not through juce::WavAudioFormat: Serum identifies a
        // wavetable by the "clm " chunk, and JUCE's writer emits only fmt/data.
        // 211 of the 216 tables sampled from the installed library carry
        //   "<!>2048 00000000 wavetable (www.xferrecords.com)"
        // (48 bytes; the modal flag word, and the only one that appears with
        // 256 frames - our case).  The JUNK chunk and the 28-byte size, and
        // therefore putting `data` at 0x80, are copied from those files too,
        // since serum may well be picky about where the frames start.
        static const char* kClm = "<!>2048 00000000 wavetable (www.xferrecords.com)";
        constexpr int kJunkSize  = 28;
        constexpr int kClmSize   = 48;
        const juce::uint32 dataBytes = (juce::uint32) frames * (juce::uint32) kSerumFrameSize * 4u;

        auto put = [&] (const char* tag) { stream->write (tag, 4); };
        auto put32 = [&] (juce::uint32 v) { stream->writeInt ((int) v); };

        put ("RIFF");
        put32 (4u + 8u + kJunkSize + 8u + 16u + 8u + kClmSize + 8u + dataBytes);
        put ("WAVE");

        put ("JUNK");
        put32 (kJunkSize);
        for (int i = 0; i < kJunkSize; ++i)
            stream->writeByte (0);

        put ("fmt ");
        put32 (16);
        stream->writeShort (3);              // IEEE float
        stream->writeShort (1);              // mono
        put32 ((juce::uint32) kSerumTableRate);
        put32 ((juce::uint32) kSerumTableRate * 4u);
        stream->writeShort (4);              // block align
        stream->writeShort (32);             // bits

        put ("clm ");
        put32 (kClmSize);
        stream->write (kClm, (size_t) kClmSize);

        put ("data");
        put32 (dataBytes);
        bool ok = ! stream->failedToOpen();
        for (int f = 0; f < frames && ok; ++f)
            ok = stream->write (table.getBuffer (f),
                                sizeof (float) * (size_t) kSerumFrameSize) != 0;

        stream->flush();
        const bool statusOk = ! stream->getStatus().failed();
        stream.reset();                      // FileOutputStream closes in its dtor
        if (! ok || ! statusOk)
        {
            error = "short write to " + target.getFileName();
            return false;
        }
        return true;
    }

    // A table name is used as a file name, so anything the filesystem reserves
    // becomes an underscore.  Kept here rather than at the call site because the
    // reference string and the file name have to agree character for character.
    inline juce::String fileNameFor (const juce::String& tableName, int slot)
    {
        juce::String s = tableName.trim();
        if (s.isEmpty())
            s = slot == 0 ? juce::String ("Table A") : juce::String ("Table B");

        static const juce::String reserved ("\\/:*?\"<>|");
        for (int i = 0; i < s.length(); ++i)
            if (reserved.containsChar (s[i]) || s[i] < 32)
                s = s.substring (0, i) + "_" + s.substring (i + 1);

        return s.substring (0, 96);
    }
}
