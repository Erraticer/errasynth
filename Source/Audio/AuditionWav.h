#pragma once
#include <juce_audio_formats/juce_audio_formats.h>

namespace erra_analysis
{
    inline bool writeAudition (const juce::File& file, const juce::AudioBuffer<float>& audio, int rate)
    {
        if (file.exists()) return false;
        auto stream = file.createOutputStream();
        if (! stream || stream->failedToOpen()) return false;
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatWriter> writer (
            wav.createWriterFor (stream.get(), rate, (unsigned) audio.getNumChannels(), 32, {}, 0));
        if (! writer) return false;
        auto* out = stream.release();
        return writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples())
            && writer->flush() && out->getStatus().wasOk();
    }
}
