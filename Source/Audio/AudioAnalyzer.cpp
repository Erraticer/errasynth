#include "AudioAnalyzer.h"
#include <juce_dsp/juce_dsp.h>
#include <json/json.h>
#include <cmath>
#include <vector>

// ================= offline analysis =================
namespace erra_analysis
{
    // 2048 points is 46 ms at 44.1 kHz: long enough to tell a low note's harmonics
    // apart, short enough to sit inside a note rather than across its decay.
    constexpr int kAnalysisFftOrder = 11;
    constexpr int kAnalysisFftSize = 1 << kAnalysisFftOrder;
    constexpr int kAnalysisBands = 8;

    // Eight log-spaced bands from 40 Hz to Nyquist.  This is the part that sees a
    // wrong wavetable: a sine, a saw and a two-frame "Default Shapes" table land in
    // visibly different bands at the same level.
    void analysisBandEdges (double sampleRate, double (&edges)[kAnalysisBands + 1])
    {
        const double low = 40.0;
        const double high = juce::jmax (low * 2.0, sampleRate * 0.5);
        for (int i = 0; i <= kAnalysisBands; ++i)
            edges[i] = low * std::pow (high / low, (double) i / kAnalysisBands);
    }

    double analysisDb (double amplitude)
    {
        return amplitude > 1.0e-9 ? 20.0 * std::log10 (amplitude) : -200.0;
    }

    juce::String analysisToJson (const juce::AudioBuffer<float>& buffer, double sampleRate,
                                 double seconds, int note, float velocity)
    {
        using Json = nlohmann::json;
        Json out = Json::object();

        const int numSamples = buffer.getNumSamples();
        const int numChannels = buffer.getNumChannels();
        out["samples"] = numSamples;
        out["sampleRate"] = sampleRate;
        out["note"] = note;
        out["velocity"] = velocity;
        out["requestedSeconds"] = seconds;

        if (numSamples <= 0 || numChannels <= 0)
        {
            out["silent"] = true;
            out["empty"] = true;
            return juce::String (Json (out).dump());
        }

        // ------------------------------------------------------------------
        // Where the measurement starts.
        //
        // The first quarter second of a note is not the note: the envelope is
        // still rising, vital's parameter smoothing is still catching up, and any
        // tail an earlier render left behind is still decaying. It is also where
        // all of the irreproducibility lives, which was measured before this was
        // added - the same patch rendered four times over 0.5 s gave levels 6.2 dB
        // apart, while the same patch rendered for 2 s gave 1.0 dB. A spread that
        // wide is worse than most of the changes a measurement exists to see, so
        // the statistics below skip it.
        //
        // Silence, full-window levels and attack include the onset.
        // ------------------------------------------------------------------
        const int settle = juce::jmin (numSamples / 4,
                                       (int) std::lround (sampleRate * 0.25));
        const int from = juce::jlimit (0, juce::jmax (0, numSamples - 1), settle);
        const int counted = juce::jmax (1, numSamples - from);

        // Keep the mid signal for spectral analysis. Measure power per channel.
        const auto* leftData = buffer.getReadPointer (0);
        const auto* rightData = buffer.getReadPointer (numChannels > 1 ? 1 : 0);
        auto power = [&] (int i) {
            const double l = leftData[i], r = rightData[i];
            return (l*l + r*r) * 0.5;
        };
        std::vector<float> mono ((size_t) numSamples);
        double l2 = 0, r2 = 0, mid2 = 0, side2 = 0, steady = 0;
        double lp = 0, rp = 0, peak = 0, onset = 0;
        double midSquares = 0, sideSquares = 0, cross = 0;
        double leftSquares = 0, rightSquares = 0;
        int crossings = 0;
        for (int i = 0; i < numSamples; ++i)
        {
            const double l = leftData[i], r = rightData[i];
            const double m = (l + r) * 0.5, side = (l - r) * 0.5;
            mono[(size_t) i] = (float) m;
            l2 += l*l;
            r2 += r*r;
            mid2 += m*m;
            side2 += side*side;
            lp = juce::jmax (lp, std::abs (l));
            rp = juce::jmax (rp, std::abs (r));
            const double magnitude = juce::jmax (std::abs (l), std::abs (r));
            if (i < from)
                onset = juce::jmax (onset, magnitude);
            else
            {
                steady += power (i);
                if (numChannels >= 2)
                {
                    midSquares += m*m;
                    sideSquares += side*side;
                    cross += l*r;
                    leftSquares += l*l;
                    rightSquares += r*r;
                }
                peak = juce::jmax (peak, magnitude);
                if (i > from && ((mono[(size_t) (i - 1)] < 0) != (m < 0)))
                    ++crossings;
            }
        }

        const double rms = std::sqrt (steady / counted);
        const double fullPeak = juce::jmax (lp, rp);
        out["rmsLeft"] = std::sqrt (l2 / numSamples);
        out["rmsRight"] = std::sqrt (r2 / numSamples);
        out["peakLeft"] = lp;
        out["peakRight"] = rp;
        out["fullPeak"] = fullPeak;
        out["fullRms"] = std::sqrt ((l2 + r2) / (2.0 * numSamples));
        out["midEnergy"] = mid2 / numSamples;
        out["sideEnergy"] = side2 / numSamples;
        out["stereoWidth"] = mid2 + side2 > 0 ? std::sqrt (side2 / (mid2 + side2)) : 0.0;
        out["transientPeak"] = onset;
        out["clipping"] = fullPeak >= 1.0;
        out["settledRms"] = rms;
        out["rms"] = rms;
        out["rmsDb"] = analysisDb (rms);
        out["peak"] = peak;
        out["peakDb"] = analysisDb (peak);
        out["crest"] = rms > 1.0e-9 ? peak / rms : 0.0;
        out["zcr"] = counted > 1 ? crossings * sampleRate / (double) (counted - 1) : 0.0;
        out["silent"] = fullPeak < 1.0e-5f;
        out["settledMs"] = 1000.0 * (double) from / sampleRate;
        out["analysedMs"] = 1000.0 * (double) counted / sampleRate;

        // ---- stereo: how much of the signal the two channels do not share ----
        // Side-to-mid in dB is the number that moves when the edges
        // move: a mono signal has no side at all, and 0 dB is as much side as
        // mid. Correlation says the same thing between -1 and 1.
        if (numChannels >= 2)
        {
            const double midRms = std::sqrt (midSquares / (double) counted);
            const double sideRms = std::sqrt (sideSquares / (double) counted);
            const double energy = std::sqrt (leftSquares * rightSquares);
            out["midRms"] = midRms;
            out["sideRms"] = sideRms;
            out["sideRmsDb"] = analysisDb (sideRms);
            out["sideToMidDb"] = (sideRms > 1.0e-9 && midRms > 1.0e-9)
                               ? 20.0 * std::log10 (sideRms / midRms) : -120.0;
            out["correlation"] = energy > 1.0e-12 ? cross / energy : 0.0;
        }

        // ---- envelope: how long the note takes to reach half its loudest 1 ms ----
        {
            const int hop = juce::jmax (1, (int) std::lround (sampleRate * 0.001));
            std::vector<double> envelope;
            envelope.reserve ((size_t) (numSamples / hop + 1));
            double loudestHop = 0.0;
            for (int start = 0; start + hop <= numSamples; start += hop)
            {
                double sum = 0.0;
                for (int i = start; i < start + hop; ++i)
                    sum += power (i);
                const double value = std::sqrt (sum / hop);
                envelope.push_back (value);
                loudestHop = juce::jmax (loudestHop, value);
            }

            double attackSeconds = 0.0;
            if (loudestHop > 1.0e-9)
                for (size_t i = 0; i < envelope.size(); ++i)
                    if (envelope[i] >= loudestHop * 0.5)
                    {
                        attackSeconds = (double) i * hop / sampleRate;
                        break;
                    }
            out["attackMs"] = attackSeconds * 1000.0;
        }

        // ---- spectrum of the loudest window ----
        Json bands = Json::array();
        double centroid = 0.0;
        double bandwidth = 0.0;
        {
            const int size = juce::jmin (kAnalysisFftSize, numSamples);
            int best = 0;
            double bestEnergy = -1.0;
            const int stride = juce::jmax (1, size / 4);
            const int first = (from + size <= numSamples) ? from : 0;
            for (int start = first; start + size <= numSamples; start += stride)
            {
                double energy = 0.0;
                for (int i = start; i < start + size; ++i)
                    energy += (double) mono[(size_t) i] * mono[(size_t) i];
                if (energy > bestEnergy)
                {
                    bestEnergy = energy;
                    best = start;
                }
            }

            std::vector<float> fftData ((size_t) kAnalysisFftSize * 2, 0.0f);
            const double windowScale = juce::MathConstants<double>::twoPi / juce::jmax (1, size - 1);
            for (int i = 0; i < size; ++i)
                fftData[(size_t) i] = mono[(size_t) (best + i)]
                                    * (float) (0.5 - 0.5 * std::cos (windowScale * i));

            // The FFT owns reusable scratch space. Separate simultaneous renders.
            thread_local juce::dsp::FFT fft (kAnalysisFftOrder);
            fft.performFrequencyOnlyForwardTransform (fftData.data(), true);

            const int bins = kAnalysisFftSize / 2 + 1;
            const double binHz = sampleRate / (double) kAnalysisFftSize;
            std::vector<double> power ((size_t) bins, 0.0);
            double total = 0.0;
            for (int b = 0; b < bins; ++b)
            {
                const double value = (double) fftData[(size_t) b];
                power[(size_t) b] = value * value;
                total += power[(size_t) b];
            }

            if (total > 1.0e-12)
            {
                for (int b = 0; b < bins; ++b)
                    centroid += (b * binHz) * power[(size_t) b];
                centroid /= total;
                for (int b = 0; b < bins; ++b)
                {
                    const double delta = b * binHz - centroid;
                    bandwidth += delta * delta * power[(size_t) b];
                }
                bandwidth = std::sqrt (bandwidth / total);
            }

            double edges[kAnalysisBands + 1];
            analysisBandEdges (sampleRate, edges);
            for (int i = 0; i < kAnalysisBands; ++i)
            {
                double band = 0.0;
                for (int b = 0; b < bins; ++b)
                {
                    const double hz = b * binHz;
                    // half-open so the shared edge is not counted twice
                    const bool inside = hz >= edges[i]
                                     && (i == kAnalysisBands - 1 ? hz <= edges[i + 1] : hz < edges[i + 1]);
                    if (inside)
                        band += power[(size_t) b];
                }
                bands.push_back (total > 1.0e-12
                                     ? 10.0 * std::log10 (juce::jmax (band, 1.0e-12) / total)
                                     : -200.0);
            }
        }
        out["centroidHz"] = centroid;
        out["bandwidthHz"] = bandwidth;
        out["bandsDb"] = bands;

        // ---- short id: the numbers above, quantised and hashed ----
        // Deliberately coarse.  It answers "did anything move", not "is this
        // bit-identical" - two runs of the same build still differ in the last
        // decimal because an effect tail carries over from the previous block.
        {
            juce::String material;
            material << juce::String (analysisDb (rms), 1)
                     << juce::String (centroid / 10.0, 0)
                     << juce::String (bandwidth / 10.0, 0);
            for (auto& band : bands)
                material << juce::String (band.get<double>(), 1);

            juce::uint32 hash = 2166136261u;
            for (auto* p = material.toRawUTF8(); *p != 0; ++p)
            {
                hash ^= (juce::uint32) (juce::uint8) *p;
                hash *= 16777619u;
            }
            out["fingerprint"] = juce::String::toHexString ((juce::int64) hash)
                                     .paddedLeft ('0', 8).toStdString();
        }

        return juce::String (Json (out).dump());
    }
}
