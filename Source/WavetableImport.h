#pragma once
#include <juce_audio_formats/juce_audio_formats.h>

#include <string>
#include <vector>

#include "wavetable_creator.h"
#include "wavetable_group.h"
#include "file_source.h"          // FileSource::kFreqInterpolate, the plain-wav fade
#include "synth_constants.h"      // kNumOscillatorWaveFrames = 257

// ============================================================================
//  One place where an audio file becomes a wavetable.
//
//  There are now two gestures that do this and they differ only in *where the
//  samples come from* and *which conversion is asked for*:
//
//      dragging onto an oscillator picture  (Source/ui/Visualisers.h)
//          the samples come from a dropped file, and the conversion is chosen
//          by where in the picture the file was let go
//
//      MATCH's BUILD                        (Source/ui/MatchPage.h)
//          the samples come from the file the analyser measured, and the
//          conversion is chosen by the periodicity verdict
//
//  Copying the ~15 lines that read the reader and call initFromAudioFile() is
//  how the "kFreqInterpolate because a plain wav has no fade metadata" reasoning
//  ends up true in one copy and stale in the other - it already happened once
//  between the drop gesture and O-3's text synthesis. So the call lives here and
//  both gestures pass their own style in.
// ============================================================================
namespace oswt
{
    //  ---- the period-synchronous cut ----------------------------------------
    //
    //  `kWavetableSplice` does NOT mean "one period per frame", which is what
    //  its name and vital's own comment suggest. Measured on this fork
    //  (2026-10-22):
    //
    //    FileSource::window_size_ is assigned in exactly three places:
    //    the FileSourceKeyframe constructor and two jsonToState() readers
    //    (file_source.cpp:23, 221, 294), all to vital::WaveFrame::kWaveformSize
    //    = 2048. detectWaveEditTable() would set it, but returns immediately
    //    unless the buffer is exactly 256 * 64 = 16384 samples
    //    (file_source.cpp:377) - a WaveEdit export, not a recording.
    //    detectPitch() is only reached from the vocoded / pitched conversions
    //    (wavetable_creator.cpp:214, 246).
    //
    //  So splicing a 220 Hz pluck gives 257 frames of 2048 samples - 10.2
    //  periods per frame - with the start positions walked linearly over the
    //  file. The oscillator reads one frame as one cycle, so the patch comes out
    //  about 10x too high and the band comparison is worthless. That is exactly
    //  what the first BUILD measured: worst band 48.9 dB, standalone.
    //
    //  Here the window is the period the analyser measured and the starts step
    //  by that same window, so frame i is the i'th period of the recording and
    //  the phase stays continuous. A recording whose pitch moves is still cut at
    //  one window width - the tracker's per-frame periods cannot be expressed
    //  through a FileSource, which holds one window for the whole table. That is
    //  the drift the `periodicity` reading warns about, not a bug in this cut.
    inline void applyPeriodCut (WavetableCreator& creator,
                                const float* buffer, int numSamples,
                                int sampleRate, double periodSamples)
    {
        const int frames = vital::kNumOscillatorWaveFrames;   // 257

        auto* group  = new WavetableGroup();
        auto* source = new FileSource();

        source->loadBuffer (buffer, numSamples, sampleRate);
        source->setWindowSize (periodSamples);           // the line vital never writes
        //  Same fade and phase treatment as the splice path, so the only
        //  difference between the two cuts is the window width. kFreqInterpolate
        //  is what vital hands a plain audio file (see applyAudioFile below).
        source->setFadeStyle (FileSource::kFreqInterpolate);
        source->setPhaseStyle (FileSource::PhaseStyle::kNone);

        source->insertNewKeyframe (0);
        source->insertNewKeyframe (frames - 1);

        //  Start of the last frame: (frames - 1) periods in, clamped so the last
        //  window still has its full width inside the buffer. The intermediate
        //  frames are interpolated linearly between the two keyframes, and
        //  because the far end is exactly (frames - 1) * period, frame i starts
        //  at i * period.
        const double lastStart = juce::jmax (0.0, juce::jmin ((double) (frames - 1) * periodSamples,
                                                             (double) numSamples - periodSamples));
        source->getKeyframe (0)->setStartPosition (0.0);
        source->getKeyframe (1)->setStartPosition (lastStart);

        group->addComponent (source);
        creator.addGroup (group);
    }

    // Reads `reader` as a single mono channel and hands it to the engine's own
    // table generator. Returns the number of samples consumed, or 0 if the
    // reader had nothing to give.
    //
    // One channel, because one is all initFromAudioFile() takes: vital reads
    // every channel and then hands over getReadPointer(0)
    // (WavetableEditSection::loadAudioAsWavetable, wavetable_edit_section.cpp:670).
    // The cap is a guard on a very long file - the generator slices the buffer
    // into 2048-sample frames, and doing that to a half-hour recording would
    // block the message thread.
    //
    // `periodSamples` is the measured period, in samples at the file's own rate.
    // Pass it and a splice becomes the period-synchronous cut described above.
    // Leave it 0 and the call behaves exactly as before - which is what the
    // drag-zone gesture wants, because there the drop point *is* the choice of
    // conversion and the file has not been measured.
    inline int applyAudioFile (WavetableCreator& creator,
                               juce::AudioFormatReader& reader,
                               WavetableCreator::AudioFileLoadStyle style,
                               const juce::String& name,
                               double periodSamples = 0.0)
    {
        const int numSamples = (int) juce::jmin<juce::int64> (
            reader.lengthInSamples, (juce::int64) (1 << 24));

        if (numSamples <= 0)
            return 0;

        std::vector<float> buffer ((size_t) numSamples, 0.0f);
        float* channel[1] = { buffer.data() };
        // Four arguments: this JUCE's AudioFormatReader::read() has no
        // fillLeftoverChannelsWithCopies, which is why FxpVitalConverter's own
        // read is spelled the same way (FxpVitalConverter.h:199).
        reader.read (&channel[0], 1, 0, numSamples);

        const int sampleRate = (int) reader.sampleRate;

        creator.clear();

        //  A period that cannot fill one window is not a period - it is a
        //  reading taken on a click. Fall through to the old cut rather than
        //  build a table of two-sample frames.
        const bool canCutByPeriod = style == WavetableCreator::kWavetableSplice
                                 && periodSamples >= 4.0
                                 && periodSamples <= numSamples / 2.0;

        if (canCutByPeriod)
        {
            applyPeriodCut (creator, buffer.data(), numSamples, sampleRate, periodSamples);
        }
        else
        {
            // kFreqInterpolate is what vital hands a plain audio file. The other
            // fade styles only arrive with the metadata a .vitaltable carries, and
            // a dropped wav has none (getFadeStyleFromWavetableString,
            // wavetable_edit_section.cpp:53).
            creator.initFromAudioFile (buffer.data(), numSamples, sampleRate,
                                       style, FileSource::kFreqInterpolate);
        }

        creator.setName (name.toStdString());
        creator.render();
        return numSamples;
    }
}
