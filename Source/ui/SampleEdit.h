#pragma once
#include <juce_audio_formats/juce_audio_formats.h>
#include <algorithm>
#include <cmath>
#include <vector>

// ============================================================================
//  The sample editor's model.
//
//  This is deliberately not part of the engine. The edit describes the file that
//  leaves the synth, and the picture is the only other thing that has to agree
//  with it - so the whole feature is one struct, one envelope function and one
//  bake. Nothing here writes to the engine, which is what lets the picture be
//  live: a gesture that only moves a handle has nothing to undo, so there is no
//  journal, no state machine and no copy of the audio held for a "before".
//
//  Two rules that the rest of the file follows from:
//
//    - The envelope is ONE function (envelopeAt), used by the drawing and by the
//      bake. A curve that looked different from the one that got written would be
//      a lie told at the only moment it matters, and this file exists because two
//      copies of "the same" mapping is how that happens.
//    - The original file is never touched, and never read back from the engine's
//      Sample either. The engine's buffer is a band-limited table entry with a
//      sample of leading padding; re-reading it and re-loading it would add a
//      generation of resampling per edit. The source of truth is the file the
//      sample came from, decoded again.
// ============================================================================
namespace osui::sampleedit
{
    inline constexpr float kMinDb = -24.0f;
    inline constexpr float kMaxDb = 12.0f;

    // ---- the edit -----------------------------------------------------------
    //  Positions are normalised to the whole file, fades included, so that every
    //  number means the same thing no matter which gesture wrote it and the
    //  picture can map any of them to a pixel with one multiply.
    struct Edit
    {
        float in       = 0.0f;   // trim, 0..1 of the file
        float out      = 1.0f;
        float fadeIn   = 0.0f;   // length, measured inward from `in`
        float fadeOut  = 0.0f;   // length, measured inward from `out`
        int   curveIn  = 0;      // 0 linear, 1 exponential, 2 S
        int   curveOut = 0;
        float levelDb  = 0.0f;   // kMinDb .. kMaxDb

        bool isDefault() const
        {
            return in <= 0.0f && out >= 1.0f && fadeIn <= 0.0f && fadeOut <= 0.0f
                   && curveIn == 0 && curveOut == 0 && std::abs (levelDb) < 1.0e-4f;
        }

        void reset() { *this = Edit(); }

        float levelGain() const { return std::pow (10.0f, levelDb / 20.0f); }

        // What the trim keeps, as a fraction of the file. The caption and the
        // bake both read it, so the number on screen is the number written.
        float kept() const { return juce::jlimit (0.0f, 1.0f, out - in); }
    };

    // ---- the zone table -----------------------------------------------------
    //  What an editor that lists zones needs and nothing more: one row of
    //  numbers per zone, plus which one the engine has selected.
    //
    //  It is a *snapshot*, taken from the engine, drawn and thrown away. A live
    //  pointer into the engine's table would not survive the next edit - the
    //  engine never changes a published bank in place, it replaces the whole
    //  thing (vital::Sample::Bank; docs/SAMPLER_ZONE_PLAN.md 3.9), so every
    //  handle here describes a table that has already ceased to exist.
    //
    //  Deliberately no play window. `play_start`/`play_end` are what the *audio
    //  thread* reads, derived by the engine from this same Edit; a second copy
    //  on this side of a mapping that already exists is the disagreement this
    //  file was written to prevent. A zone's window is drawn by running its own
    //  `in`/`out` through the same kept() the bake uses.
    struct ZoneRow
    {
        juce::String name;
        int lowKey  = 0;
        int highKey = 127;
        int root    = 60;
        float gain  = 0.0f;      // dB - 20*log10 of the engine's linear gain
        bool hasSample = false;  // false until setZoneSample gave this row audio
        int pcmLength = 0;
        int pcmRate   = 0;
        Edit edit;               // this zone's own trim/level, never a neighbour's
    };

    struct ZoneTable
    {
        std::vector<ZoneRow> rows;
        int selected = 0;

        int count() const { return (int) rows.size(); }
        bool empty() const { return rows.empty(); }
        const ZoneRow& row (int i) const { return rows[(size_t) i]; }
    };

    // The table's own one-liner, for the same reason describe(Edit) exists: a
    // trace saying how many zones there were and which one was selected is what
    // makes "the table I built is not the table I got back" visible from the
    // trace alone, without a screenshot to compare against.
    inline juce::String describe (const ZoneTable& t)
    {
        juce::String s = juce::String (t.count()) + " zones sel=" + juce::String (t.selected);
        for (int i = 0; i < t.count(); ++i)
        {
            const auto& r = t.row (i);
            s << " | " << (r.name.isEmpty() ? juce::String ("?") : r.name)
              << " " << r.lowKey << "-" << r.highKey
              << " root=" << r.root
              << " " << juce::String (r.gain, 1) << "dB"
              << (r.hasSample ? "" : " (silent)");
        }
        return s;
    }

    // ---- the three fade shapes ---------------------------------------------
    //  All three are "multiply this sample by a number", so the engine never has
    //  to know which one was chosen - and a shape that sounded different from the
    //  way it looked would be impossible rather than merely unlikely.
    inline float curveShape (int curve, float t)
    {
        t = juce::jlimit (0.0f, 1.0f, t);
        switch (curve)
        {
            case 1:  return t * t;                      // exponential: slow, then fast
            case 2:  return t * t * (3.0f - 2.0f * t);  // S: eased at both ends
            default: return t;                          // a straight line
        }
    }

    inline juce::String curveName (int curve)
    {
        switch (curve)
        {
            case 1:  return "Exponential";
            case 2:  return "S-curve";
            default: return "Linear";
        }
    }

    // The envelope at a position in the *whole* file, 0..1, before the level.
    // Outside the trim it is zero, which is the whole meaning of a trim: what is
    // outside is not exported, and drawing it as zero is the same statement.
    inline float envelopeAt (const Edit& e, float u)
    {
        if (u < e.in || u > e.out)
            return 0.0f;

        const float span = juce::jmax (1.0e-6f, e.out - e.in);
        const float t = juce::jlimit (0.0f, 1.0f, (u - e.in) / span);

        // Fades are stored against the file and read against the trim. The
        // conversion is here rather than at each caller so that a fade cannot
        // change length behind the user's back when the trim moves under it.
        const float fi = juce::jlimit (0.0f, 1.0f, e.fadeIn / span);
        const float fo = juce::jlimit (0.0f, 1.0f, e.fadeOut / span);

        float g = 1.0f;
        if (fi > 0.0f && t < fi)
            g = juce::jmin (g, curveShape (e.curveIn, t / fi));
        if (fo > 0.0f && t > 1.0f - fo)
            g = juce::jmin (g, curveShape (e.curveOut, (1.0f - t) / fo));
        return g;
    }

    // ---- the audio ----------------------------------------------------------
    //  Decoded once, kept while the picture is on screen, and dropped whenever the
    //  loaded sample changes. A handful of seconds of stereo is a few megabytes,
    //  which is cheaper than the alternative - holding it in the engine and
    //  reloading through the band-limiting path on every gesture.
    struct Pcm
    {
        juce::AudioBuffer<float> buffer;
        double sampleRate = 0.0;

        bool ok() const { return sampleRate > 0.0 && buffer.getNumSamples() > 0; }
        int length() const { return buffer.getNumSamples(); }
    };

    // The same ceiling the engine's own loader uses, for the same reason: a very
    // long file would be resampled and copied while the interface is frozen.
    inline Pcm load (const juce::File& file, int maxSamples = 17640000)
    {
        Pcm out;
        if (! file.existsAsFile())
            return out;

        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
        if (reader == nullptr || reader->lengthInSamples <= 0 || reader->sampleRate <= 0.0)
            return out;

        const int length = (int) juce::jmin ((juce::int64) reader->lengthInSamples,
                                             (juce::int64) maxSamples);
        if (length <= 0)
            return out;

        out.buffer.setSize (juce::jlimit (1, 2, (int) reader->numChannels), length);
        reader->read (&out.buffer, 0, length, 0, true, true);
        out.sampleRate = reader->sampleRate;
        return out;
    }

    // A trim that lands mid-waveform clicks, and a click at every repeat is the
    // one artefact an editor is expected not to add. The window is small on
    // purpose: a wide search would move the edge visibly away from where it was
    // dropped, and a moving target is worse than a click.
    inline int snapToZeroCrossing (const Pcm& pcm, int index, int window)
    {
        if (! pcm.ok())
            return index;

        const int n = pcm.length();
        if (n < 3)
            return index;

        const float* s = pcm.buffer.getReadPointer (0);
        index = juce::jlimit (1, n - 1, index);

        const int from = juce::jmax (1, index - window);
        const int to   = juce::jmin (n - 1, index + window);
        int best = index;
        int bestDistance = 1 << 30;
        for (int i = from; i <= to; ++i)
        {
            const bool crossed = (s[i - 1] <= 0.0f && s[i] > 0.0f)
                              || (s[i - 1] >= 0.0f && s[i] < 0.0f);
            if (! crossed)
                continue;
            const int distance = std::abs (i - index);
            if (distance < bestDistance)
            {
                bestDistance = distance;
                best = i;
            }
        }
        return best;
    }

    // The edit, applied. Trim first, then the envelope the picture drew, then the
    // level - and because the envelope function is shared, the audio that comes
    // out is the shape that was on screen even when the fade sits on the trim
    // edge, which is the case a hand-rolled second implementation gets wrong.
    inline juce::AudioBuffer<float> bake (const Pcm& pcm, const Edit& e)
    {
        juce::AudioBuffer<float> out;
        if (! pcm.ok())
            return out;

        const int n = pcm.length();
        const int from = juce::jlimit (0, n - 1, (int) std::lround (e.in * (float) n));
        const int to   = juce::jlimit (from + 1, n, (int) std::lround (e.out * (float) n));
        const int length = to - from;
        if (length <= 0)
            return out;

        out.setSize (pcm.buffer.getNumChannels(), length);
        const float gain = e.levelGain();
        const float invN = 1.0f / (float) n;

        float peak = 0.0f;
        for (int ch = 0; ch < out.getNumChannels(); ++ch)
        {
            const float* src = pcm.buffer.getReadPointer (ch);
            float* dst = out.getWritePointer (ch);
            for (int i = 0; i < length; ++i)
            {
                const float u = (float) (from + i) * invN;
                const float v = src[from + i] * envelopeAt (e, u) * gain;
                dst[i] = v;
                peak = juce::jmax (peak, std::abs (v));
            }
        }

        // A level pushed past full scale is brought down as a whole rather than
        // clipped per sample. Clipping is a change of timbre the user did not ask
        // for, and the one thing this editor must not do is write something
        // different from what the picture showed; scaling keeps the shape.
        if (peak > 1.0f)
            out.applyGain (1.0f / peak);

        return out;
    }

    // 24-bit rather than float: it is the format every host, sampler and editor
    // accepts, and the level control's own headroom is handled by bake()'s
    // scaling rather than by the container.
    inline bool writeWav (const juce::File& file, const juce::AudioBuffer<float>& buffer,
                          double sampleRate, int bitsPerSample = 24)
    {
        if (buffer.getNumSamples() <= 0)
            return false;

        file.deleteFile();
        std::unique_ptr<juce::FileOutputStream> stream (file.createOutputStream());
        if (stream == nullptr)
            return false;

        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatWriter> writer (
            wav.createWriterFor (stream.get(), sampleRate,
                                 (unsigned int) buffer.getNumChannels(), bitsPerSample, {}, 0));
        if (writer == nullptr)
            return false;

        stream.release();   // the writer owns it now
        return writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
    }

    // Where the export lands, and what it is called. The name is the sample's own
    // with `_edit` appended, in the folder the synth already uses for material it
    // wrote on the user's behalf - so the file that leaves is findable afterwards,
    // which a temp file with a random name would not be.
    inline juce::File bakeToFile (const Pcm& pcm, const Edit& e, const juce::File& dir,
                                  const juce::String& stem, juce::String& whyNot)
    {
        whyNot.clear();

        if (! pcm.ok())
        {
            whyNot = "the sample's file could not be read";
            return {};
        }
        if (! dir.isDirectory() && ! dir.createDirectory())
        {
            whyNot = "cannot write into " + dir.getFullPathName();
            return {};
        }

        auto buffer = bake (pcm, e);
        if (buffer.getNumSamples() <= 0)
        {
            whyNot = "the trim leaves nothing to write";
            return {};
        }

        juce::String base = juce::File::createLegalFileName (stem.trim());
        if (base.isEmpty())
            base = "sample";
        base += "_edit";

        juce::File file = dir.getChildFile (base).withFileExtension (".wav");
        // A locked file is the one failure that is not the user's fault: a host
        // that has already imported the previous export may still be holding it,
        // so the next free name is taken rather than the drag being refused.
        if (file.existsAsFile() && ! file.deleteFile())
        {
            for (int n = 2; n < 100; ++n)
            {
                auto alternate = dir.getChildFile (base + " " + juce::String (n))
                                    .withFileExtension (".wav");
                if (! alternate.existsAsFile())
                {
                    file = alternate;
                    break;
                }
            }
        }

        if (! writeWav (file, buffer, pcm.sampleRate))
        {
            whyNot = "could not write " + file.getFileName();
            return {};
        }
        return file;
    }

    // One line, for the trace. A drag that carried the wrong edit and a drag that
    // carried none look identical from the file's name, so the numbers the
    // gesture produced are written down next to the file it produced.
    inline juce::String describe (const Edit& e)
    {
        return "in=" + juce::String (e.in, 5)
             + " out=" + juce::String (e.out, 5)
             + " fi=" + juce::String (e.fadeIn, 5)
             + " fo=" + juce::String (e.fadeOut, 5)
             + " ci=" + juce::String (e.curveIn)
             + " co=" + juce::String (e.curveOut)
             + " db=" + juce::String (e.levelDb, 2);
    }
}
