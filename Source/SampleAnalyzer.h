// // What a recording has to give up before it can become a patch.
//
//   The MATCH page shows a claim ("this recording can become a wavetable") and
//   the evidence for it side by side. This is where the evidence comes from -
//   and it is deliberately the *only* place it comes from. A second
//   implementation, in the page or in the Python tooling, would eventually
//   disagree with this one and both readings would look correct, which is worse
//   than having no reading at all. `tools/sample2preset/analyze.py` is the same
//   arithmetic in another language, kept in step on purpose so the two can be
//   diffed; it is a check on this file, not a peer of it.
//
//   Two kinds of number live here and they have different owners:
//
//   * the descriptors - attack, centroid, band levels, crest. These mirror the
//     `analyze` command's own definitions term for term, so the numbers on the
//     MATCH page can be compared against a rendered patch (see the constants
//     below, each of which names the line it copies).
//   * f0 and periodicity. `analyze` has no use for them - it measures a patch
//     that already exists - but a *sample* needs them to decide which branch it
//     belongs on, and how to cut a wavetable if it belongs on the first one.
//
//   f0 is measured by FFT autocorrelation, not by Vital's PitchDetector. That
//   detector is a difference method with a fixed number of samples per wave, so
//   its resolution falls away as the period shortens: with its scan floor
//   corrected (see pitch_detector.cpp) it reaches 1000 Hz, but a 1200 Hz
//   sawtooth still locks onto its fourth subharmonic. Autocorrelation over the
//   whole signal has the same resolution at every lag, which matters because the
//   interesting recordings are not all bass.
//
//   The "first peak" rule exists because of a measured failure, not a theory: a
//   periodic signal peaks at *every* multiple of its period and the 2x peak is
//   often the taller one, so argmax read a 220 Hz sawtooth as 110 Hz - one
//   octave down, and the whole table flat with it.

#pragma once

#include <array>
#include <vector>

#include "JuceHeader.h"
#include "json/json.h"          // the nlohmann json already vendored with vital

namespace ossample
{
    //  ---- constants the `analyze` command also uses --------------------------
    //  Each one is copied from PluginProcessor.cpp and must stay equal to it,
    //  or the MATCH page's targets stop describing what a render will measure.
    inline constexpr int   kFftOrder  = 11;            // kAnalysisFftOrder
    inline constexpr int   kFftSize   = 1 << kFftOrder; // kAnalysisFftSize = 2048
    inline constexpr int   kBands     = 8;             // kAnalysisBands
    inline constexpr double kBandLow  = 40.0;          // analysisBandEdges()
    inline constexpr double kSettleSeconds   = 0.25;   // min(n/4, 250 ms)
    inline constexpr double kSettleFraction  = 0.25;

    //  ---- constants that are this file's own --------------------------------
    inline constexpr double kF0Min = 40.0;
    inline constexpr double kF0Max = 2000.0;
    inline constexpr double kTrimDb = -50.0;           // the silence gate
    inline constexpr double kTrimMarginSeconds = 0.05;
    inline constexpr double kPeakTarget = 0.8912509;   // -1 dBFS
    inline constexpr double kFirstPeakRatio = 0.90;    // see the banner
    inline constexpr int    kFrameSize = 2048;         // one wavetable frame
    inline constexpr int    kFrameHop  = 512;
    inline constexpr double kTrackSpan = 0.08;         // +-8% around the frame's f0
    inline constexpr int    kTrackMedian = 5;          // frames either side
    inline constexpr int    kMaxFrames = 256;
    inline constexpr int    kMinFrames = 2;

    //  Which branch a recording belongs on. The thresholds are not physics - they
    //  are where the two conversions were seen to swap over on real material:
    //  above 0.45 the period-synchronous cut reconstructs the waveform, below
    //  0.30 there is no period to cut at and a sampler is the honest answer.
    enum class Branch
    {
        kSampler = 0,   // L0: no usable period
        kWavetableWeak, // L1 weak: a period, but the frames will drift
        kWavetable,     // L1: cut it
    };

    const char* branchName (Branch branch);

    struct Analysis
    {
        //  The recording, as it was measured.
        juce::String file;
        double sampleRate = 44100.0;
        int    numSamples = 0;
        double durationSeconds = 0.0;
        int    channels = 0;

        //  Level, over the settled part. Same three numbers the analyze command
        //  reports, because they are the ones a user compares.
        double peakDb = -200.0;
        double rmsDb = -200.0;
        double crestDb = 0.0;

        //  The evidence the branch decision rests on.
        double f0Hz = 0.0;          // 0 when nothing periodic was found
        int    midiNote = -1;       // the note f0 is nearest to
        double periodicity = 0.0;   // 0..1, the height of the first peak
        Branch branch = Branch::kSampler;

        //  Shape.
        double attackMs = 0.0;
        double centroidHz = 0.0;
        std::array<float, kBands> targetDb { };

        //  How the table will be cut: one period per frame, in samples, already
        //  median-filtered. Empty when there is no period to cut at.
        std::vector<float> periods;
        int frames = 0;             // what the cut will actually produce

        //  Why the numbers look the way they do, for the page's foot line and for
        //  the report. Never parsed.
        juce::String notes;

        bool hasPeriod() const { return f0Hz > 0.0 && ! periods.empty(); }

        nlohmann::json toJson() const;
    };

    //  Reads the file, mixes to mono, and measures it. Returns a default-filled
    //  Analysis with `notes` explaining the refusal when the file cannot be read -
    //  an empty Analysis with a silent failure is the one outcome the page cannot
    //  render.
    Analysis analyzeFile (const juce::File& file);

    //  The same measurement on samples already in memory. `mono` is expected to be
    //  one channel; analyzeFile() is what does the mixing.
    Analysis analyze (const float* mono, int numSamples, double sampleRate);

    //  ---- the pieces, exposed because they are the ones worth testing ---------

    //  Normalised autocorrelation through the FFT, r[0] == 1. O(n log n); the
    //  direct form would take tens of seconds on a two-second file.
    std::vector<double> autocorrelation (const double* x, int n);

    //  (f0, periodicity) from one autocorrelation. Takes the first local maximum
    //  that reaches kFirstPeakRatio of the global one, then interpolates
    //  parabolically across it - at 220 Hz one lag step is 0.5% of the period,
    //  which is the whole error budget.
    void estimateF0 (const std::vector<double>& r, double sampleRate,
                     double& f0Hz, double& periodicity);

    //  One period per frame, in samples, tracked locally around `f0Hz` and then
    //  median-filtered. A single global f0 is what makes a glide come out
    //  smeared: the cut keeps the first period's length while the recording's
    //  period is moving.
    std::vector<float> trackPeriods (const float* mono, int numSamples,
                                     double sampleRate, double f0Hz);

    //  Processes a synthetic file at `f0Hz` and checks the reading agrees. Used by
    //  the control port's `sample action=selftest`; returns an empty string on
    //  success, the failure in words otherwise.
    juce::String selftest();

} // namespace ossample
