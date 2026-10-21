#pragma once
#include <juce_audio_formats/juce_audio_formats.h>

#include <string>
#include <vector>

#include "wavetable_creator.h"
#include "file_source.h"          // FileSource::kFreqInterpolate, the plain-wav fade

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
    inline int applyAudioFile (WavetableCreator& creator,
                               juce::AudioFormatReader& reader,
                               WavetableCreator::AudioFileLoadStyle style,
                               const juce::String& name)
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

        creator.clear();
        // kFreqInterpolate is what vital hands a plain audio file. The other
        // fade styles only arrive with the metadata a .vitaltable carries, and
        // a dropped wav has none (getFadeStyleFromWavetableString,
        // wavetable_edit_section.cpp:53).
        creator.initFromAudioFile (buffer.data(), numSamples, (int) reader.sampleRate,
                                   style, FileSource::kFreqInterpolate);
        creator.setName (name.toStdString());
        creator.render();
        return numSamples;
    }
}
