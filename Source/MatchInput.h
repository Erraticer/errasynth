#pragma once
#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>
#include <vector>

// ============================================================================
//  Getting a recording to the shape Syntheon expects: mono, 16 kHz, no more
//  than the thirty seconds the page is willing to show.
//
//  Why 16 kHz, and why it is not negotiable
//  ----------------------------------------
//  Syntheon's whole front end is fixed at 16 kHz: `preprocess` resamples to
//  16000, CREPE's 1024-sample window is 64 ms at that rate, the 400-frame grid
//  is 4 s of 10 ms hops, and the loudness STFT is 2048/160 at the same rate.
//  Handing it anything else does not degrade gracefully - every frame index,
//  every onset time and every period length would be interpreted at the wrong
//  rate, and the only symptom would be a preset that is quietly in the wrong
//  octave.
//
//  Why a windowed sinc and not a linear interpolation
//  --------------------------------------------------
//  Decimating 44.1 kHz to 16 kHz without a low-pass folds everything above
//  8 kHz back down into the band CREPE reads, and the folded energy is exactly
//  where the harmonics of a bright pluck live. The pitch tracker's own input is
//  then a different signal from the one a listener hears, which is a bug that
//  looks like "the tracker is bad on this material". A 63-tap Blackman-windowed
//  sinc costs ~4 M multiply-adds for a four-second window - about 3 ms - so
//  there is no reason to take the cheap road.
//
//  Fractional output positions are resolved by evaluating the kernel at the
//  offset instead of writing one integer tap table: same cost, and it means the
//  resampler is exact for the non-integer 44100/16000 = 2.75625 ratio that is
//  the common case in practice.
// ============================================================================
namespace osmatch
{
    constexpr int kTargetRate = 16000;

    /** Seconds of the recording the page decodes for the picture. */
    constexpr int kPictureSeconds = 30;

    /**
        The resampler's kernel length.

        193 taps, not 63.  The two numbers here were measured, not chosen: the
        analysis chain reproduces reference.json to ~1e-6 when it is handed audio
        that is already 16 kHz, so on a real 44.1 kHz file the resampler is the
        only thing left between the engine and the reference - and at 63 taps its
        response was 1.2 dB down at 5-8 kHz, which moved abstract_spark's attack
        by 15% (0.0227 against 0.0197).  A-weighted loudness is what the ADSR head
        reads, and it notices.  At 193 taps the same curve is within 0.04 dB of
        soxr_hq's and the attack lands at +0.6%.
    */
    constexpr int kResampleTaps = 193;

    /**
        Everything the page needs from one pass over the file.

        `mono` is at the file's own rate and is what the waveform is drawn from;
        `mono16k` is what the engine eats. They are produced together because
        decoding twice would decode a different number of samples if the file
        changed underneath, and because the two panels would then describe two
        different recordings.
    */
    struct SourceAudio
    {
        bool ok = false;
        juce::String error;

        std::vector<float> mono;        // the picture, at `rate`
        std::vector<float> mono16k;     // the engine, always kTargetRate

        double rate = 44100.0;
        int    channels = 0;
        double durationSeconds = 0.0;   // the whole file, not just the part read

        double peakDb = -100.0;
        double rmsDb = -100.0;
        double crestDb = 0.0;
    };

    inline std::vector<float> resampleTo16k (const std::vector<float>& in, double sourceRate);

    /**
        Reads the first `kPictureSeconds` of a file, mixes it to mono, and
        resamples that to 16 kHz.
    */
    inline SourceAudio readSource (const juce::File& file)
    {
        SourceAudio out;

        juce::AudioFormatManager formats;
        formats.registerBasicFormats();

        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));

        if (reader == nullptr || reader->lengthInSamples <= 0)
        {
            out.error = "unreadable";
            return out;
        }

        const double rate = reader->sampleRate > 0.0 ? reader->sampleRate : 44100.0;
        const int channels = juce::jmax (1, (int) reader->numChannels);
        const auto cap = (juce::int64) juce::jmin ((double) reader->lengthInSamples,
                                                   rate * (double) kPictureSeconds);
        const int n = (int) juce::jmax<juce::int64> (1, cap);

        juce::AudioBuffer<float> buffer (channels, n);
        buffer.clear();
        reader->read (&buffer, 0, n, 0, true, true);

        out.mono.assign ((size_t) n, 0.0f);

        for (int c = 0; c < channels; ++c)
        {
            const auto* s = buffer.getReadPointer (c);
            for (int i = 0; i < n; ++i)
                out.mono[(size_t) i] += s[i] / (float) channels;
        }

        double sumSq = 0.0, peak = 0.0;

        for (float v : out.mono)
        {
            sumSq += (double) v * (double) v;
            peak = juce::jmax (peak, (double) std::abs (v));
        }

        const double rms = std::sqrt (sumSq / (double) n);

        out.rate            = rate;
        out.channels        = channels;
        out.durationSeconds = (double) reader->lengthInSamples / rate;
        out.peakDb          = juce::Decibels::gainToDecibels (peak, -100.0);
        out.rmsDb           = juce::Decibels::gainToDecibels (rms, -100.0);
        out.crestDb         = out.peakDb - out.rmsDb;

        out.mono16k = resampleTo16k (out.mono, rate);
        out.ok = ! out.mono16k.empty();
        return out;
    }

    /**
        Band-limited resample of a mono buffer to kTargetRate.

        The kernel is a Blackman-windowed sinc whose cutoff is 48% of the *lower*
        of the two Nyquist frequencies, so it both anti-aliases a decimation and
        interpolates a rare upsample with the same code. Sampled positions are
        clamped at the ends, which produces half a kernel of edge smear rather
        than reading past the buffer.
    */
    inline std::vector<float> resampleTo16k (const std::vector<float>& in, double sourceRate)
    {
        if (in.empty())
            return {};

        if (std::abs (sourceRate - (double) kTargetRate) < 1.0e-6)
            return in;

        const int numIn = (int) in.size();
        const double ratio = sourceRate / (double) kTargetRate;      // source samples per output
        const int numOut = juce::jmax (1, (int) std::floor ((double) numIn / ratio));

        const double cutoff = 0.48 * juce::jmin (sourceRate, (double) kTargetRate);
        const double normalised = cutoff / sourceRate;               // cycles per source sample
        const int half = kResampleTaps / 2;

        std::vector<float> out ((size_t) numOut, 0.0f);

        for (int j = 0; j < numOut; ++j)
        {
            const double centre = (double) j * ratio;
            const int base = (int) std::floor (centre);
            const double frac = centre - (double) base;

            double acc = 0.0, weight = 0.0;

            for (int k = 0; k < kResampleTaps; ++k)
            {
                //  Offset in source samples, relative to the sample we want.
                const double offset = (double) (k - half) - frac;

                const double x = 2.0 * juce::MathConstants<double>::pi * normalised * offset;
                const double sinc = std::abs (offset) < 1.0e-9 ? 1.0 : std::sin (x) / x;

                //  Blackman over the kernel's own span.
                const double t = juce::MathConstants<double>::pi * 2.0 * (double) k
                                                               / (double) (kResampleTaps - 1);
                const double window = 0.42 - 0.5 * std::cos (t) + 0.08 * std::cos (2.0 * t);

                const double h = sinc * window;

                const int index = juce::jlimit (0, numIn - 1, base - half + k);
                acc    += (double) in[(size_t) index] * h;
                weight += h;
            }

            //  Unity DC gain: without it the table's level moves with the ratio,
            //  and loudness is what the ADSR head reads.
            out[(size_t) j] = (float) (std::abs (weight) > 1.0e-9 ? acc / weight : 0.0);
        }

        return out;
    }
}
