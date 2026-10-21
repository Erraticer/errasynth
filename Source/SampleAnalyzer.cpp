// // What a recording has to give up before it can become a patch - the arithmetic.
//
//   See SampleAnalyzer.h for what each number is for and why f0 is not measured
//   by Vital's PitchDetector. This file is the implementation, and the ordering
//   below follows the order the questions get asked in: how loud, is there a
//   period, how long is it at each frame, what shape is it, which branch.

#include "SampleAnalyzer.h"

#include <algorithm>
#include <cmath>

namespace ossample
{
    namespace
    {
        //  The same three helpers PluginProcessor.cpp keeps in an anonymous
        //  namespace (analysisBandEdges / analysisDb / the Hann taper). They are
        //  copied rather than hoisted into a shared header because the analysis
        //  command's definitions are the reference and moving them would put a
        //  second reason for that file to change in the path of every caller.
        //  If one of these ever needs to differ from the other, that is the
        //  moment to hoist them, not before.

        void bandEdges (double sampleRate, double (&edges)[kBands + 1])
        {
            const double low = kBandLow;
            const double high = juce::jmax (low * 2.0, sampleRate * 0.5);
            for (int i = 0; i <= kBands; ++i)
                edges[i] = low * std::pow (high / low, (double) i / kBands);
        }

        double dbOf (double amplitude)
        {
            return amplitude > 1.0e-9 ? 20.0 * std::log10 (amplitude) : -200.0;
        }

        //  Where the recording starts and ends, and where the sound starts inside
        //  that. A 10 ms RMS gate rather than a single-sample gate: one sample
        //  above the threshold in a noisy take is not the beginning of the sound,
        //  and taking it as one keeps whatever noise preceded it.
        //
        //  The margin kept in front exists for the table cut, which should not
        //  begin mid-attack - so it must not leak into the attack reading either.
        //  `onset` is that separation: on a 330 Hz hit behind 300 ms of silence,
        //  reading attack from the trimmed start reported the margin itself.
        struct Trim { int start; int end; int onset; };

        Trim trimSilence (const float* x, int n, double sampleRate)
        {
            const int hop = juce::jmax (1, (int) std::lround (sampleRate * 0.010));
            const int frames = n / hop;
            if (frames < 2)
                return { 0, n, 0 };

            const double gate = std::pow (10.0, kTrimDb / 20.0);
            int firstAbove = -1;
            int lastAbove = -1;

            for (int f = 0; f < frames; ++f)
            {
                double sum = 0.0;
                const int begin = f * hop;
                for (int i = begin; i < begin + hop; ++i)
                    sum += (double) x[i] * (double) x[i];

                if (std::sqrt (sum / (double) hop) >= gate)
                {
                    if (firstAbove < 0)
                        firstAbove = f;
                    lastAbove = f;
                }
            }

            if (firstAbove < 0)
                return { 0, n, 0 };

            const int first = firstAbove * hop;
            const int margin = (int) (sampleRate * kTrimMarginSeconds);
            const int start = juce::jmax (0, first - margin);
            const int end = juce::jmin (n, (lastAbove + 1) * hop + margin);
            return { start, end, first - start };
        }

        //  Scale to -1 dBFS. The descriptors are ratios, so they do not need it -
        //  but a recording at -40 dBFS would quantise badly in the FFT, and the
        //  autocorrelation's normalisation has more headroom above the noise
        //  floor this way.
        void normalise (std::vector<float>& x)
        {
            float peak = 0.0f;
            for (float v : x)
                peak = juce::jmax (peak, std::abs (v));

            if (peak <= 1.0e-9f)
                return;

            const float gain = (float) (kPeakTarget / (double) peak);
            for (float& v : x)
                v *= gain;
        }

        //  Parabolic interpolation across a peak of `r`, so the lag is not
        //  quantised to a sample. At 220 Hz one lag step is 0.5% of the period,
        //  which is the entire error budget.
        double refinePeak (const std::vector<double>& r, int i, double& height)
        {
            const double y0 = (i > 0) ? r[(size_t) (i - 1)] : 0.0;
            const double y1 = r[(size_t) i];
            const double y2 = (i + 1 < (int) r.size()) ? r[(size_t) (i + 1)] : 0.0;

            const double denom = y0 - 2.0 * y1 + y2;
            double delta = (std::abs (denom) < 1.0e-12) ? 0.0 : 0.5 * (y0 - y2) / denom;
            delta = juce::jlimit (-0.5, 0.5, delta);

            height = juce::jlimit (0.0, 1.0, y1);
            return (double) i + delta;
        }

        //  Normalised correlation of `x` against itself at one lag, over the
        //  window [0, n - lag). Used frame by frame, where the lag range is
        //  narrow enough that the direct form is cheaper than an FFT.
        double lagCorrelation (const float* x, int n, int lag)
        {
            const int span = n - lag;
            if (span < 8 || lag < 2)
                return 0.0;

            double ab = 0.0;
            double aa = 0.0;
            double bb = 0.0;
            for (int i = 0; i < span; ++i)
            {
                const double a = x[i];
                const double b = x[i + lag];
                ab += a * b;
                aa += a * a;
                bb += b * b;
            }

            const double denom = std::sqrt (aa * bb);
            return denom > 1.0e-12 ? ab / denom : 0.0;
        }

        double median (std::vector<float> v)
        {
            if (v.empty())
                return 0.0f;

            const size_t mid = v.size() / 2;
            std::nth_element (v.begin(), v.begin() + (long) mid, v.end());
            return (double) v[mid];
        }
    } // namespace

    const char* branchName (Branch branch)
    {
        switch (branch)
        {
            case Branch::kWavetable:     return "L1 WAVETABLE";
            case Branch::kWavetableWeak: return "L1 WEAK";
            case Branch::kSampler:       break;
        }
        return "L0 SAMPLER";
    }

    nlohmann::json Analysis::toJson() const
    {
        nlohmann::json out = nlohmann::json::object();
        out["file"] = file.toStdString();
        out["sampleRate"] = sampleRate;
        out["samples"] = numSamples;
        out["durationSeconds"] = durationSeconds;
        out["channels"] = channels;

        out["peakDb"] = peakDb;
        out["rmsDb"] = rmsDb;
        out["crestDb"] = crestDb;

        out["f0Hz"] = f0Hz;
        out["midiNote"] = midiNote;
        out["periodicity"] = periodicity;
        out["branch"] = branchName (branch);

        out["attackMs"] = attackMs;
        out["centroidHz"] = centroidHz;

        nlohmann::json bands = nlohmann::json::array();
        for (float db : targetDb)
            bands.push_back (db);
        out["targetDb"] = bands;

        //  The per-frame periods are deliberately not sent: there are up to 256
        //  of them and nothing outside this build consumes them - the cut reads
        //  them in process. What a caller needs to know is how many frames the
        //  cut will produce and how steady the period was, which is what the two
        //  numbers below say.
        out["frames"] = frames;
        if (! periods.empty())
        {
            float lo = periods.front();
            float hi = periods.front();
            for (float p : periods)
            {
                lo = juce::jmin (lo, p);
                hi = juce::jmax (hi, p);
            }
            out["periodSamplesMin"] = lo;
            out["periodSamplesMax"] = hi;
            out["periodDriftPercent"] = lo > 0.0f ? 100.0 * (hi - lo) / hi : 0.0;
        }

        if (notes.isNotEmpty())
            out["notes"] = notes.toStdString();

        return out;
    }

    // -------------------------------------------------------------------------
    //  Autocorrelation
    // -------------------------------------------------------------------------
    std::vector<double> autocorrelation (const double* x, int n)
    {
        std::vector<double> out ((size_t) juce::jmax (0, n), 0.0);
        if (n < 4)
            return out;

        //  The linear correlation of an n-sample signal needs room for 2n, or the
        //  wrap-around from a circular FFT lands on top of the lags we read.
        int size = 1;
        int order = 0;
        while (size < 2 * n)
        {
            size <<= 1;
            ++order;
        }

        using Complex = juce::dsp::Complex<float>;
        std::vector<Complex> a ((size_t) size), b ((size_t) size);

        //  float, not double, because juce::dsp::FFT works on float. The lost
        //  precision is far below the noise floor of any recording and the
        //  correlation is normalised afterwards.
        for (int i = 0; i < n; ++i)
            a[(size_t) i] = Complex ((float) x[i], 0.0f);

        juce::dsp::FFT fft (order);
        fft.perform (a.data(), b.data(), false);

        //  Power spectrum: |X|^2, whose inverse transform is the autocorrelation
        //  (Wiener-Khinchin). Writing it back into `b` as real reuses the buffer.
        for (int i = 0; i < size; ++i)
        {
            const float re = b[(size_t) i].real();
            const float im = b[(size_t) i].imag();
            b[(size_t) i] = Complex (re * re + im * im, 0.0f);
        }

        fft.perform (b.data(), a.data(), true);

        //  JUCE's inverse does not divide by the size, and dividing by r[0]
        //  removes it anyway - which is the normalisation that makes the peak
        //  height readable as a periodicity in the first place.
        const double r0 = (double) a[0].real();
        if (r0 <= 1.0e-12)
            return out;

        for (int i = 0; i < n; ++i)
            out[(size_t) i] = (double) a[(size_t) i].real() / r0;

        return out;
    }

    // -------------------------------------------------------------------------
    //  f0
    // -------------------------------------------------------------------------
    void estimateF0 (const std::vector<double>& r, double sampleRate,
                     double& f0Hz, double& periodicity)
    {
        f0Hz = 0.0;
        periodicity = 0.0;

        if (r.size() < 8 || sampleRate <= 0.0)
            return;

        const int lo = juce::jmax (2, (int) std::floor (sampleRate / kF0Max));
        const int hi = juce::jmin ((int) r.size() - 2, (int) std::ceil (sampleRate / kF0Min));
        if (hi <= lo + 2)
            return;

        double best = 0.0;
        int bestIndex = lo;
        for (int i = lo; i <= hi; ++i)
        {
            if (r[(size_t) i] > best)
            {
                best = r[(size_t) i];
                bestIndex = i;
            }
        }

        //  A signal with no period has no peak worth trusting. The floor is well
        //  below the 0.30 sampler threshold on purpose: rejecting here would
        //  hide the numbers the page needs to explain the rejection.
        if (best <= 1.0e-6)
            return;

        //  First peak, not the global one. A periodic signal peaks at every
        //  multiple of its period and the 2x peak is often taller, so argmax
        //  reads 220 Hz as 110 - one octave down, table flat with it.
        const double threshold = kFirstPeakRatio * best;
        int chosen = bestIndex;
        for (int i = lo + 1; i < hi; ++i)
        {
            const double here = r[(size_t) i];
            if (here >= threshold
                && here >= r[(size_t) (i - 1)]
                && here >= r[(size_t) (i + 1)])
            {
                chosen = i;
                break;
            }
        }

        double height = 0.0;
        const double lag = refinePeak (r, chosen, height);
        if (lag <= 0.0)
            return;

        f0Hz = sampleRate / lag;
        periodicity = height;
    }

    // -------------------------------------------------------------------------
    //  Per-frame period
    // -------------------------------------------------------------------------
    std::vector<float> trackPeriods (const float* mono, int numSamples,
                                     double sampleRate, double f0Hz)
    {
        std::vector<float> periods;
        if (f0Hz <= 0.0 || numSamples < kFrameSize || sampleRate <= 0.0)
            return periods;

        const double guess = sampleRate / f0Hz;
        const int numFrames = juce::jmin (kMaxFrames,
                                          juce::jmax (1, numSamples - kFrameSize) / kFrameHop + 1);

        periods.reserve ((size_t) numFrames);
        std::vector<float> raw;
        raw.reserve ((size_t) numFrames);

        for (int f = 0; f < numFrames; ++f)
        {
            const int start = f * kFrameHop;
            const float* frame = mono + start;
            const int available = juce::jmin (kFrameSize, numSamples - start);
            if (available < 16)
                break;

            //  A period has to fit at least twice in the window, or "the same
            //  again one period later" has nothing to compare against.
            const int maxLag = available / 2;
            int lo = juce::jmax (2, (int) std::floor (guess * (1.0 - kTrackSpan)));
            int hi = juce::jmin (maxLag, (int) std::ceil (guess * (1.0 + kTrackSpan)));
            if (hi <= lo)
            {
                raw.push_back ((float) guess);
                continue;
            }

            double bestCorrelation = -2.0;
            int bestLag = lo;
            for (int lag = lo; lag <= hi; ++lag)
            {
                const double c = lagCorrelation (frame, available, lag);
                if (c > bestCorrelation)
                {
                    bestCorrelation = c;
                    bestLag = lag;
                }
            }

            //  Interpolate only when the peak is interior; the ends have no
            //  neighbour to fit through.
            double lag = bestLag;
            if (bestLag > lo && bestLag < hi)
            {
                std::vector<double> triple {
                    lagCorrelation (frame, available, bestLag - 1),
                    lagCorrelation (frame, available, bestLag),
                    lagCorrelation (frame, available, bestLag + 1)
                };
                double height = 0.0;
                lag = bestLag + (refinePeak (triple, 1, height) - 1.0);
            }

            raw.push_back ((float) juce::jlimit ((double) lo, (double) hi, lag));
        }

        //  5-frame median. A single frame caught on a transient or a zero
        //  crossing reports a period that is not the note's, and one frame of
        //  that in the middle of a table is a click in every note played from it.
        periods.reserve (raw.size());
        for (int i = 0; i < (int) raw.size(); ++i)
        {
            const int from = juce::jmax (0, i - kTrackMedian / 2);
            const int to = juce::jmin ((int) raw.size() - 1, i + kTrackMedian / 2);
            std::vector<float> window (raw.begin() + from, raw.begin() + to + 1);
            periods.push_back ((float) median (window));
        }

        return periods;
    }

    // -------------------------------------------------------------------------
    //  The measurement
    // -------------------------------------------------------------------------
    Analysis analyze (const float* mono, int numSamples, double sampleRate)
    {
        Analysis out;
        out.sampleRate = sampleRate;
        out.numSamples = numSamples;
        out.durationSeconds = sampleRate > 0.0 ? numSamples / sampleRate : 0.0;

        if (mono == nullptr || numSamples < 64 || sampleRate <= 0.0)
        {
            out.notes = "too short to measure";
            return out;
        }

        //  Work on a trimmed, normalised copy. Everything below measures the
        //  sound, not the padding around it.
        const Trim trim = trimSilence (mono, numSamples, sampleRate);
        std::vector<float> work (mono + trim.start, mono + trim.end);
        normalise (work);

        const int n = (int) work.size();
        if (n < 64)
        {
            out.notes = "no audible content above " + juce::String (kTrimDb, 0) + " dBFS";
            return out;
        }

        //  ---- settled window, same rule as the analyze command ----
        const int settle = juce::jmin (n / 4, (int) std::lround (sampleRate * kSettleSeconds));
        const int from = juce::jlimit (0, juce::jmax (0, n - 1), settle);
        const int counted = juce::jmax (1, n - from);

        double sumSquares = 0.0;
        float peak = 0.0f;
        for (int i = from; i < n; ++i)
        {
            const double v = (double) work[(size_t) i];
            sumSquares += v * v;
            peak = juce::jmax (peak, (float) std::abs (v));
        }

        const double rms = std::sqrt (sumSquares / (double) counted);
        out.peakDb = dbOf ((double) peak);
        out.rmsDb = dbOf (rms);
        out.crestDb = rms > 1.0e-9 ? dbOf ((double) peak / rms) : 0.0;

        //  ---- attack: first 1 ms hop that reaches half the loudest one ----
        //  RMS per hop, not peak per hop: that is what the analyze command
        //  computes (PluginProcessor.cpp's envelope loop), and a peak-per-hop
        //  version reports a shorter attack on any signal with a transient inside
        //  the hop. Measured as a 1 ms disagreement before this was corrected.
        //
        //  Measured from `onset`, not from the trimmed start: the margin in front
        //  of the sound exists for the table cut, and counting it as attack would
        //  report 50 ms of silence as a slow attack.
        {
            const int begin = juce::jlimit (0, juce::jmax (0, n - 1), trim.onset);
            const int hop = juce::jmax (1, (int) std::lround (sampleRate * 0.001));
            const int hops = juce::jmax (1, (n - begin) / hop);
            std::vector<double> envelope ((size_t) hops, 0.0);
            double loudest = 0.0;
            for (int h = 0; h < hops; ++h)
            {
                double sum = 0.0;
                const int from = begin + h * hop;
                for (int i = from; i < from + hop; ++i)
                    sum += (double) work[(size_t) i] * (double) work[(size_t) i];

                const double value = std::sqrt (sum / (double) hop);
                envelope[(size_t) h] = value;
                loudest = juce::jmax (loudest, value);
            }

            out.attackMs = 0.0;
            if (loudest > 1.0e-9)
            {
                for (int h = 0; h < hops; ++h)
                {
                    if (envelope[(size_t) h] >= loudest * 0.5)
                    {
                        out.attackMs = 1000.0 * (double) (h * hop) / sampleRate;
                        break;
                    }
                }
            }
        }

        //  ---- spectrum of the loudest window, and the 8 bands ----
        {
            const int size = juce::jmin (kFftSize, n);
            const int stride = juce::jmax (1, size / 4);
            int best = 0;
            double bestEnergy = -1.0;
            //  From the settled region, which is what the analyze command does
            //  (PluginProcessor.cpp's `first`). Scanning from sample zero lets the
            //  attack win the "loudest window" contest on a percussive sample and
            //  then reports the attack's brightness as the sound's - measured as a
            //  3.7 dB disagreement in the lowest band against the Python side,
            //  which had the `first` and this did not.
            const int firstStart = (from + size <= n) ? from : 0;
            for (int start = firstStart; start + size <= n; start += stride)
            {
                double energy = 0.0;
                for (int i = start; i < start + size; ++i)
                    energy += (double) work[(size_t) i] * work[(size_t) i];
                if (energy > bestEnergy)
                {
                    bestEnergy = energy;
                    best = start;
                }
            }

            std::vector<float> fftData ((size_t) kFftSize * 2, 0.0f);
            const double windowScale = juce::MathConstants<double>::twoPi
                                     / (double) juce::jmax (1, size - 1);
            for (int i = 0; i < size; ++i)
                fftData[(size_t) i] = work[(size_t) (best + i)]
                                    * (float) (0.5 - 0.5 * std::cos (windowScale * i));

            juce::dsp::FFT fft (kFftOrder);
            fft.performFrequencyOnlyForwardTransform (fftData.data(), true);

            const int bins = kFftSize / 2 + 1;
            const double binHz = sampleRate / (double) kFftSize;
            std::vector<double> power ((size_t) bins, 0.0);
            double total = 0.0;
            for (int b = 0; b < bins; ++b)
            {
                const double v = (double) fftData[(size_t) b];
                power[(size_t) b] = v * v;
                total += power[(size_t) b];
            }

            if (total > 1.0e-12)
            {
                for (int b = 0; b < bins; ++b)
                    out.centroidHz += (b * binHz) * power[(size_t) b];
                out.centroidHz /= total;
            }

            double edges[kBands + 1];
            bandEdges (sampleRate, edges);
            for (int i = 0; i < kBands; ++i)
            {
                double band = 0.0;
                for (int b = 0; b < bins; ++b)
                {
                    const double hz = b * binHz;
                    //  half-open so the shared edge is not counted twice
                    const bool inside = hz >= edges[i]
                                     && (i == kBands - 1 ? hz <= edges[i + 1] : hz < edges[i + 1]);
                    if (inside)
                        band += power[(size_t) b];
                }
                out.targetDb[(size_t) i] = total > 1.0e-12
                    ? (float) (10.0 * std::log10 (juce::jmax (band, 1.0e-12) / total))
                    : -200.0f;
            }
        }

        //  ---- f0 and periodicity ----
        //  The autocorrelation is taken over the settled part only, capped at two
        //  seconds: a long file costs FFT size without adding evidence, and the
        //  attack of a plucked note is exactly where the period is least steady.
        {
            const int cap = (int) std::lround (sampleRate * 2.0);
            const int span = juce::jmin (n - from, cap);
            std::vector<double> signal ((size_t) span, 0.0);
            for (int i = 0; i < span; ++i)
                signal[(size_t) i] = (double) work[(size_t) (from + i)];

            const auto r = autocorrelation (signal.data(), span);
            estimateF0 (r, sampleRate, out.f0Hz, out.periodicity);
        }

        out.midiNote = out.f0Hz > 0.0
            ? juce::jlimit (0, 127, (int) std::lround (69.0 + 12.0 * std::log2 (out.f0Hz / 440.0)))
            : -1;

        if (out.periodicity >= 0.45)
            out.branch = Branch::kWavetable;
        else if (out.periodicity >= 0.30)
            out.branch = Branch::kWavetableWeak;
        else
            out.branch = Branch::kSampler;

        if (out.branch != Branch::kSampler)
        {
            out.periods = trackPeriods (work.data(), n, sampleRate, out.f0Hz);
            out.frames = (int) out.periods.size();
            if (out.frames < kMinFrames)
            {
                //  A period was found but not across enough frames to cut. Say so
                //  rather than shipping a one-frame table.
                out.periods.clear();
                out.frames = 0;
                out.branch = Branch::kSampler;
                out.notes = "period found but too few stable frames to cut";
            }
        }
        else
        {
            out.notes = "no stable period; a wavetable cut would not reproduce this";
        }

        return out;
    }

    // -------------------------------------------------------------------------
    //  Reading the file
    // -------------------------------------------------------------------------
    Analysis analyzeFile (const juce::File& file)
    {
        Analysis out;
        out.file = file.getFullPathName();

        if (! file.existsAsFile())
        {
            out.notes = "no such file: " + file.getFullPathName();
            return out;
        }

        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));

        if (reader == nullptr || reader->lengthInSamples <= 0)
        {
            out.notes = "not an audio file this build can read";
            return out;
        }

        //  Same cap as the wavetable drop: the analysis is O(n log n) on an FFT
        //  of the whole signal, and a half-hour file would hold the caller.
        const int numSamples = (int) juce::jmin<juce::int64> (reader->lengthInSamples,
                                                              (juce::int64) (1 << 24));
        juce::AudioBuffer<float> buffer ((int) reader->numChannels, numSamples);
        buffer.clear();
        reader->read (&buffer, 0, numSamples, 0, true, true);

        //  Mono mix, averaged - the same rule the analyze command applies to a
        //  preset, so a stereo sample does not read louder than a mono one.
        std::vector<float> mono ((size_t) numSamples, 0.0f);
        const int channels = juce::jmax (1, (int) buffer.getNumChannels());
        for (int ch = 0; ch < channels; ++ch)
        {
            const float* src = buffer.getReadPointer (ch);
            for (int i = 0; i < numSamples; ++i)
                mono[(size_t) i] += src[i] / (float) channels;
        }

        out = analyze (mono.data(), numSamples, reader->sampleRate);
        out.file = file.getFullPathName();
        out.channels = channels;
        return out;
    }

    // -------------------------------------------------------------------------
    //  Self-test
    // -------------------------------------------------------------------------
    juce::String selftest()
    {
        struct Case { double hz; const char* name; };
        const Case cases[] = {
            { 55.0,  "55 Hz"  },
            { 110.0, "110 Hz" },
            { 220.0, "220 Hz" },
            { 440.0, "440 Hz" },
            { 640.0, "640 Hz" },
            { 880.0, "880 Hz" },
            { 1000.0,"1 kHz"  },
        };

        constexpr double sr = 44100.0;
        juce::StringArray failures;

        for (const auto& c : cases)
        {
            const int n = (int) sr;     // one second
            std::vector<float> x ((size_t) n, 0.0f);
            for (int i = 0; i < n; ++i)
            {
                const double t = (double) i / sr;
                const double saw = 2.0 * (t * c.hz - std::floor (t * c.hz + 0.5));
                //  A decay, so the check also exercises the settled window and
                //  the per-frame tracking rather than a flat tone.
                x[(size_t) i] = (float) (0.8 * saw * std::exp (-1.2 * t));
            }

            const auto a = analyze (x.data(), n, sr);
            const double errorPercent = (a.f0Hz > 0.0)
                ? 100.0 * std::abs (a.f0Hz - c.hz) / c.hz
                : 1000.0;

            if (errorPercent > 1.0)
            {
                failures.add (juce::String (c.name) + " read as "
                              + juce::String (a.f0Hz, 2) + " Hz ("
                              + juce::String (errorPercent, 2) + "% off)");
            }
            else if (a.branch != Branch::kWavetable)
            {
                failures.add (juce::String (c.name) + " measured "
                              + juce::String (a.periodicity, 2) + " periodicity, not L1");
            }
        }

        //  Noise must not be mistaken for a period.
        {
            juce::Random random (0x5eed);
            const int n = (int) sr;
            std::vector<float> x ((size_t) n, 0.0f);
            for (int i = 0; i < n; ++i)
                x[(size_t) i] = random.nextFloat() * 2.0f - 1.0f;

            const auto a = analyze (x.data(), n, sr);
            if (a.periodicity >= 0.30 || a.branch != Branch::kSampler)
            {
                failures.add ("white noise read as periodicity "
                              + juce::String (a.periodicity, 2)
                              + " (branch " + branchName (a.branch) + ")");
            }
        }

        return failures.isEmpty() ? juce::String() : failures.joinIntoString ("; ");
    }

} // namespace ossample
