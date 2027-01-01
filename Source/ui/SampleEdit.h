#pragma once
#include <juce_audio_formats/juce_audio_formats.h>
#include <algorithm>
#include <cmath>
#include <vector>
#include "../ExportFile.h"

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
//    - The drawing and bake evaluate one envelope (EditEnvelope::at). A
//      curve that looked different from the one that got written would be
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

    // ---- the fade curve's one parameter -------------------------------------
    //  It used to be 0/1/2: three shapes and a menu. It is a number now, because
    //  a curve is something to drag rather than something to pick - but the
    //  three values it could already hold are still exact, which is what makes
    //  the widening free for every preset written before it:
    //
    //      -1   t^2              the "exponential" that 1 used to select
    //       0   t                a straight line
    //       2   t^2(3 - 2t)      the "S", kept as the one reserved value
    //
    //  The S has to be reserved rather than placed on the scale, and that is a
    //  fact about the shapes rather than a shortcut: it crosses the straight
    //  line at t = 0.5, sits below it at t = 0.25 and above it at t = 0.75. Two
    //  curves that swap places cannot share one "how curved is it" axis, so an
    //  S dragged along that axis would make the handle fight the pointer. It
    //  stays reachable from the menu, and a drag away from it enters the
    //  continuous part - which is the part that did not exist before, and is why
    //  the range now runs past 1 to the right as well as to the left.
    inline constexpr float kCurveMin     = -1.0f;   // t^2, the slowest rise
    inline constexpr float kCurveDragMax = 1.0f;    // t^0.5, the fastest
    inline constexpr float kCurveS       = 2.0f;    // the reserved S, engine-side bound too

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
        float curveIn  = 0.0f;   // kCurveMin .. kCurveS; 0 is a straight line
        float curveOut = 0.0f;
        float levelDb  = 0.0f;   // kMinDb .. kMaxDb

        bool isDefault() const
        {
            return in <= 0.0f && out >= 1.0f && fadeIn <= 0.0f && fadeOut <= 0.0f
                   && std::abs (curveIn) < 1.0e-4f && std::abs (curveOut) < 1.0e-4f
                   && std::abs (levelDb) < 1.0e-4f;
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
    //  thing (vital::Sample::Bank; _notes/docs/SAMPLER_ZONE_PLAN.md 3.9), so every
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

    // ---- the fade shapes ----------------------------------------------------
    //  Every one of them is "multiply this sample by a number", so the engine
    //  never has to know which was chosen - and a shape that sounded different
    //  from the way it looked would be impossible rather than merely unlikely.
    //
    //  The parameter is a number rather than an index, and the family it indexes
    //  is t^(2^-k): the exponent is 1 at k = 0 (a straight line), 2 at k = -1
    //  (t^2, the shape the old "1" selected), and a half at k = +1 (t^0.5, a rise
    //  none of the three old shapes could make). Landing exactly on the old
    //  values is what lets a preset saved as 0/1/2 come back unchanged, and it is
    //  also why the S is handled beside the family rather than inside it: it
    //  crosses the straight line, so it has no place on this scale.
    inline float curvePower (float curve)
    {
        // A preset can supply a value beyond the drag range.
        return std::pow (2.0f, -juce::jlimit (kCurveMin, kCurveDragMax, curve));
    }

    inline float curveWithPower (float curve, float t, float power)
    {
        t = juce::jlimit (0.0f, 1.0f, t);

        if (curve >= kCurveS)                       // the S, exactly as it always was
            return t * t * (3.0f - 2.0f * t);

        // Valid powers are in [0.5, 2]. A single drawing query needs no cache.
        return std::pow (t, power == 0.0f ? curvePower (curve) : power);
    }

    inline float curveShape (float curve, float t)
    {
        return curveWithPower (curve, t, 0.0f);
    }

    // The menu's names, plus a number for everywhere the old menu could not go.
    // "Slow" and "Fast" both describe the rise: the exponent above 1 leaves the
    // fade quiet for longer, the one below it comes up at once. Both are written
    // with the sign, because the sign is the whole of what telling them apart
    // means once the three fixed names have been passed.
    inline juce::String curveName (float curve)
    {
        if (curve >= kCurveS)                 return "S-curve";
        if (std::abs (curve) < 0.02f)         return "Linear";
        if (std::abs (curve + 1.0f) < 0.02f)  return "Exponential";
        return juce::String (curve < 0.0f ? "Slow " : "Fast ") + juce::String (curve, 2);
    }

    struct EditEnvelope
    {
        const Edit e;
        // Fades are stored against the file and read against the trim.
        const float span = juce::jmax (1.0e-6f, e.out - e.in);
        const float fi = juce::jlimit (0.0f, 1.0f, e.fadeIn / span);
        const float fo = juce::jlimit (0.0f, 1.0f, e.fadeOut / span);

        float at (float u, float inPower = 0.0f, float outPower = 0.0f) const
        {
            if (u < e.in || u > e.out)
                return 0.0f;

            const float t = juce::jlimit (0.0f, 1.0f, (u - e.in) / span);
            float g = 1.0f;
            if (fi > 0.0f && t < fi)
                g = juce::jmin (g, curveWithPower (e.curveIn, t / fi, inPower));
            if (fo > 0.0f && t > 1.0f - fo)
                g = juce::jmin (g, curveWithPower (e.curveOut, (1.0f - t) / fo, outPower));
            return g;
        }
    };

    // Whole-file position, before the level. The drawing uses the same evaluator.
    inline float envelopeAt (const Edit& e, float u)
    {
        return EditEnvelope { e }.at (u);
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

    //  From a buffer the caller already holds, rather than from a file on disk.
    //
    //  The rule at the top of this file - "never read back from the engine's
    //  Sample either" - is about a *round trip*: decode, re-load, decode again,
    //  and every edit then costs a generation of resampling. This is one
    //  direction only, for the export, and what it copies is not a resampled
    //  table entry: the engine's original-rate level is a memcpy of the float
    //  samples the file reader produced (createBandLimitedBuffers memcpy's into
    //  `play_buffer + kBufferSamples` and only the level *above* it is
    //  upsampled). A drag therefore carries exactly the numbers the file
    //  carried, which is why it can be baked and saved without loss.
    //
    //  It exists because a file path is not a per-zone fact. Sample keeps one
    //  last_browsed_file_ for the whole instrument (sample_source.h:398), so
    //  with a table of zones the export carried whichever clip was browsed to
    //  *last* no matter which row was on screen - and a row that arrived from a
    //  preset carried no path at all, so the drag refused or wrote audio from an
    //  earlier session.
    inline Pcm fromSamples (const float* left, const float* right,
                            int length, double sampleRate)
    {
        Pcm out;
        if (left == nullptr || length <= 0 || sampleRate <= 0.0)
            return out;

        out.sampleRate = sampleRate;
        out.buffer.setSize (right != nullptr ? 2 : 1, length);
        out.buffer.copyFrom (0, 0, left, length);
        if (right != nullptr)
            out.buffer.copyFrom (1, 0, right, length);

        return out;
    }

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

        const auto* left = pcm.buffer.getReadPointer (0);
        const auto* right = pcm.buffer.getNumChannels() > 1 ? pcm.buffer.getReadPointer (1) : nullptr;
        index = juce::jlimit (1, n - 1, index);

        const int from = juce::jmax (1, index - window);
        const int to   = juce::jmin (n - 1, index + window);
        int best = index;
        int bestDistance = 1 << 30;
        const auto crosses = [] (const float* s, int i) {
            return (s[i - 1] <= 0.0f && s[i] > 0.0f) || (s[i - 1] >= 0.0f && s[i] < 0.0f);
        };
        // In stereo a crossing on one side can be a peak on the other.
        // Inspect both edges of the cut and keep a quieter freehand edge.
        const auto step = [=] (int i) {
            return right ? juce::jmax (std::abs (left[i - 1]), std::abs (left[i]),
                                       std::abs (right[i - 1]), std::abs (right[i])) : 0.0f;
        };
        float bestStep = step (index);
        for (int i = from; i <= to; ++i)
        {
            if (! crosses (left, i) && ! (right && crosses (right, i)))
                continue;
            const int distance = std::abs (i - index);
            const float size = step (i);
            if (size < bestStep || (size == bestStep && distance < bestDistance))
            {
                bestStep = size;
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
    inline juce::AudioBuffer<float> bake (const juce::AudioBuffer<float>& source, const Edit& e, int& first)
    {
        juce::AudioBuffer<float> out;
        first = 0;
        const int n = source.getNumSamples();
        if (n <= 0 || source.getNumChannels() == 0)
            return out;

        const int from = juce::jlimit (0, n - 1, (int) std::lround (e.in * (float) n));
        const int to   = juce::jlimit (from + 1, n, (int) std::lround (e.out * (float) n));
        const int length = to - from;
        first = from;
        out.setSize (source.getNumChannels(), length);
        const float gain = e.levelGain();
        const float invN = 1.0f / (float) n;

        const EditEnvelope env { e };
        const float inPower  = env.fi > 0.0f && e.curveIn  < kCurveS ? curvePower (e.curveIn)  : 0.0f;
        const float outPower = env.fo > 0.0f && e.curveOut < kCurveS ? curvePower (e.curveOut) : 0.0f;
        // Rounding a trim to frames can leave the first sample outside it.
        const bool flat = env.fi == 0.0f && env.fo == 0.0f
                       && (float) from * invN >= e.in && (float) (to - 1) * invN <= e.out;

        // Independent maxima avoid a serial dependency on every sample.
        float peaks[4] {};
        constexpr int block = 256;
        float shape[block];
        for (int start = 0; start < length;)
        {
            const int count = flat ? length : juce::jmin (block, length - start);
            if (! flat)
                for (int i = 0; i < count; ++i)
                    shape[i] = env.at ((float) (from + start + i) * invN, inPower, outPower);

            for (int ch = 0; ch < out.getNumChannels(); ++ch)
            {
                const float* src = source.getReadPointer (ch, from + start);
                float* dst = out.getWritePointer (ch, start);
                if (flat)
                    juce::FloatVectorOperations::multiply (dst, src, gain, count);
                else
                    for (int i = 0; i < count; ++i)
                        dst[i] = src[i] * shape[i] * gain; // Keep the two original roundings.

                int i = 0;
                for (; i <= count - 4; i += 4)
                    for (int lane = 0; lane < 4; ++lane)
                        peaks[lane] = juce::jmax (peaks[lane], std::abs (dst[i + lane]));
                for (; i < count; ++i)
                    peaks[0] = juce::jmax (peaks[0], std::abs (dst[i]));
            }
            start += count;
        }

        // A level pushed past full scale is brought down as a whole rather than
        // clipped per sample. Clipping is a change of timbre the user did not ask
        // for, and the one thing this editor must not do is write something
        // different from what the picture showed; scaling keeps the shape.
        const float peak = juce::jmax (peaks[0], peaks[1], peaks[2], peaks[3]);
        if (peak > 1.0f)
            out.applyGain (1.0f / peak);

        return out;
    }

    inline juce::AudioBuffer<float> bake (const Pcm& pcm, const Edit& e)
    {
        if (! pcm.ok()) return {};
        int first = 0;
        return bake (pcm.buffer, e, first);
    }

    using WavTarget = errasynth::exportfile::Policy;

    // The WAV writer owns the stream and rewrites the header in its destructor.
    // Check the final flush there, including a buffered short write or disk error.
    struct WavStream final : juce::FileOutputStream
    {
        WavStream (const juce::File& f, bool& result) : FileOutputStream (f), flushed (result) {}
        ~WavStream() override
        {
            flush();
            flushed = getStatus().wasOk();
        }
        bool& flushed;
    };

    // JUCE may cache a UTF-16 conversion inside a File even for a const
    // attribute query. Keep the path object local to each concurrent writer.
    inline bool writeWav (juce::File file, const juce::AudioBuffer<float>& buffer,
                          double sampleRate, int bitsPerSample = 24,
                          WavTarget mode = WavTarget::replaceConfirmed)
    {
        if (buffer.getNumSamples() <= 0 || buffer.getNumChannels() <= 0
            || ! std::isfinite (sampleRate) || sampleRate < 1 || file == juce::File{}
            || file.isDirectory() || (mode == WavTarget::createNew && file.exists()))
            return false;

        if (! file.exists())
            mode = WavTarget::createNew;

        const juce::TemporaryFile pending (file, file.getSiblingFile (juce::Uuid().toString() + ".tmp"));
        const auto& temp = pending.getFile();
        bool flushed = false;
        auto stream = std::make_unique<WavStream> (temp, flushed);
        if (! stream->openedOk() || stream->getPosition() != 0)
            return false;

        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatWriter> writer (
            wav.createWriterFor (stream.get(), sampleRate,
                                 (unsigned int) buffer.getNumChannels(), bitsPerSample, {}, 0));
        if (writer == nullptr)
            return false;

        const auto header = stream.release()->getPosition(); // owned by writer
        const auto bytes = (juce::int64) buffer.getNumSamples() * buffer.getNumChannels() * (bitsPerSample / 8);
        if (! writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples()))
            return false;
        writer.reset();
        if (! flushed || temp.getSize() != header + bytes + (bytes & 1))
            return false;

        // The data can reach disk but the final header seek or update can fail.
        // Close the reader too before committing on Windows.
        auto input = temp.createInputStream();
        if (input == nullptr)
            return false;
        std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (input.release(), true));
        if (reader == nullptr || reader->lengthInSamples != buffer.getNumSamples()
            || reader->numChannels != (unsigned int) buffer.getNumChannels()
            || reader->bitsPerSample != (unsigned int) bitsPerSample
            || reader->sampleRate != std::floor (sampleRate))
            return false;
        reader.reset();
        return errasynth::exportfile::commit (temp, file, mode);
    }

    //  The name a bake ends up under, minus the `_edit` bakeToFile appends.
    //  Stripped here rather than at the call site because uniqueness has to be
    //  judged on the name that reaches the disk: a row called `foo_edit` and a row
    //  called `foo` both end up as `foo_edit.wav`, and a check that ran before the
    //  strip would call them different.
    inline juce::String stripEditSuffix (juce::String stem)
    {
        stem = stem.trim();
        while (stem.endsWithIgnoreCase ("_edit"))
            stem = stem.dropLastCharacters (5).trim();
        return stem;
    }

    //  The stem the drag-out for row `row` is filed under, made unique inside the
    //  table it came from.
    //
    //  Two rows holding the same clip is a normal way to build a kit - one file,
    //  two trims, two keys - and dropping the same file onto two rows names both
    //  rows after it. Include the row in the name even on the first drag so a
    //  host can distinguish two different trims of the same clip.
    //
    //  Compared after legalising, because that is what the filesystem compares:
    //  `a/b` and `ab` are two names in the table and one file on disk. The row
    //  number answers a clash because it is the only token that cannot repeat
    //  within a table - a counter over "the rows that clash, in drag order" would
    //  rename an already-exported file when a row above it is added later.
    //
    //  Every row of a clashing group gets the number, not just the later ones.
    //  Leaving the plain name on row 1 would read better until you have to answer
    //  "which of the two is `loop_edit.wav`" - an unnumbered name in a table that
    //  has numbers in it looks like a third thing.
    inline juce::String uniqueExportStem (const juce::StringArray& rowNames, int row)
    {
        if (row < 0 || row >= rowNames.size())
            return {};

        auto legal = [] (const juce::String& raw)
        {
            return juce::File::createLegalFileName (raw.trim()).trim();
        };

        const juce::String wanted = stripEditSuffix (legal (rowNames[row]));
        if (wanted.isEmpty())
            return {};           // the caller falls back to its own name

        juce::StringArray taken;
        taken.ensureStorageAllocated (rowNames.size());

        for (int i = 0; i < rowNames.size(); ++i)
        {
            if (i == row)
                continue;

            const auto other = stripEditSuffix (legal (rowNames[i]));
            if (other.isNotEmpty())
                taken.add (other);
        }

        if (! taken.contains (wanted, true))
            return wanted;

        const juce::String number (row + 1);

        for (int n = 0; n < 100; ++n)
        {
            const auto candidate = n == 0 ? wanted + " " + number
                                          : wanted + " " + number + "-" + juce::String (n + 1);
            if (! taken.contains (candidate, true))
                return candidate;
        }

        return wanted;           // unreachable for a table of at most kMaxZones rows
    }

    // Bake to the exact destination supplied by the caller.
    inline bool writeBakedFile (const Pcm& pcm, const Edit& e, const juce::File& target,
                                juce::String& whyNot, WavTarget mode = WavTarget::replaceConfirmed)
    {
        whyNot.clear();

        if (! pcm.ok())
        {
            whyNot = "the sample's file could not be read";
            return false;
        }

        const auto dir = target.getParentDirectory();
        if (! dir.isDirectory() && ! dir.createDirectory())
        {
            whyNot = "cannot write into " + dir.getFullPathName();
            return false;
        }

        auto buffer = bake (pcm, e);
        if (buffer.getNumSamples() <= 0)
        {
            whyNot = "the trim leaves nothing to write";
            return false;
        }

        if (! writeWav (target, buffer, pcm.sampleRate, 24, mode))
        {
            whyNot = "could not write " + target.getFileName();
            return false;
        }

        return true;
    }

    // The chooser may outlive a recording or a change of selected sample zone.
    // Keep one immutable render of the exact edit offered when Save As opened.
    struct SaveAs
    {
        SaveAs (const Pcm& pcm, const Edit& e)
            : audio (bake (pcm, e)), rate (pcm.sampleRate), edit (e) {}

        juce::File write (const juce::File& chosen, juce::String& whyNot,
                          WavTarget permission = WavTarget::createNew) const
        {
            whyNot.clear();
            if (chosen == juce::File{}) return {};
            const bool exact = chosen.hasFileExtension ("wav");
            if (! exact && chosen.getFileExtension().isNotEmpty())
            {
                whyNot = "Only WAV is supported. Choose a filename ending in .wav.";
                return {};
            }

            const auto target = exact ? chosen : chosen.withFileExtension ("wav");
            const bool exists = target.exists();
            if (! exact && exists)
            {
                whyNot = target.getFileName() + " already exists. Select the WAV file to replace it.";
                return {};
            }

            const auto mode = exact ? permission : WavTarget::createNew;
            if (writeWav (target, audio, rate, 24, mode)) return target;
            whyNot = "Could not save " + target.getFileName() + ". Check the name and available space.";
            return {};
        }

        const juce::AudioBuffer<float> audio;
        const double rate;
        const Edit edit;
    };

    //  Where a Save as starts, before the user has said anything: the stem they
    //  will most likely keep, in the folder the synth already writes to.
    //
    //  No `_edit` even though the file *is* an edited bake, because this name is
    //  the user's to type. `_edit` exists to stop a drag round trip from growing
    //  `a_edit_edit.wav`; a save-as never goes back through the drag. A stem that
    //  already ends in `_edit` (a sample loaded from a previous export) is
    //  stripped rather than doubled - same rule as the drag.
    inline juce::File saveAsDefaultFile (const juce::File& dir, const juce::String& stem)
    {
        auto base = juce::File::createLegalFileName (stripEditSuffix (stem).trim());
        if (base.isEmpty())
            base = "sample";

        return dir.getChildFile (base).withFileExtension (".wav");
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

        juce::String base = juce::File::createLegalFileName (stem.trim());
        if (base.isEmpty())
            base = "sample";
        base += "_edit";

        // Earlier drags can still be referenced by projects in other hosts.
        const auto file = dir.getNonexistentChildFile (base, ".wav", false);

        // The write itself, including the "nothing left after the trim" case,
        // is the same one Save as uses.
        if (! writeBakedFile (pcm, e, file, whyNot, WavTarget::createNew))
            return {};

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
             + " ci=" + juce::String (e.curveIn, 3)
             + " co=" + juce::String (e.curveOut, 3)
             + " db=" + juce::String (e.levelDb, 2);
    }
}
