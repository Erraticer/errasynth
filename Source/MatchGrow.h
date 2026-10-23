#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <string>
#include <vector>

// ============================================================================
//  GROW — the search that the MATCH page's tree is a picture of.
//
//  This is tools/grow.py, moved inside the app. It was written outside first,
//  on purpose: 218 renders through the control port, a decibel number printed
//  in a terminal, and no rebuild between ideas. What it proved is in
//  docs/SAMPLE2PRESET.md - 15.47 dB from a fresh build down to 3.34 dB, four
//  strands that point at four different organs, strand ends 1.66 dB apart as
//  heard. What it could not do is let anybody *use* it: a terminal is not an
//  instrument, and the thing Synplant 2 actually sells is not a genetic
//  algorithm, it is a field of candidates you pick from by ear.
//
//  So the algorithm is here, and it is deliberately dumb about the engine: it
//  owns a gene table and a distance, and asks a `Field` to render one candidate
//  and to write one genome. That is what lets it run on a worker thread, be
//  cancelled between renders, and be reasoned about without a synth attached.
//
//  Nothing in this file includes vital, the processor or the UI. The one thing
//  it does know about the world is that a gene is a named control with a range
//  and a scale, because that is what a genome *is*.
// ============================================================================

namespace osgrow
{
    //  ---- the feature the distance is measured on ---------------------------
    //
    //  24 log bands, 50 frames a second, each frame's own mean removed so "turn
    //  it up" is not a way to improve a match, plus the amplitude envelope
    //  separately because a pluck's shape is half of what makes a pluck.
    //
    //  Every number here is from S5 section four and none of it is a guess:
    //  8 bands could not tell a sine from a two-frame table, and bands where
    //  both sides are silent outvoted the bands that carried the sound until
    //  they were floored at -60 dB.
    inline constexpr int    kFps      = 50;
    inline constexpr int    kFftOrder = 11;
    inline constexpr int    kFftSize  = 1 << kFftOrder;
    inline constexpr int    kBands    = 24;
    inline constexpr double kBandLo   = 60.0;
    inline constexpr double kBandHi   = 12000.0;
    inline constexpr float  kFloorDb  = -60.0f;

    //  A gene: one organ of the patch.
    //
    //  `control` is an engine control name, `lo`/`hi` its real range read back
    //  from the engine rather than 0..1, and `log` says how to move inside it -
    //  a log gene moves by ratio, so the search does not spend all its time in
    //  the long tail of a 0.01..2.378 second envelope.
    struct Gene
    {
        std::string name;
        std::string control;
        float lo = 0.0f, hi = 1.0f;
        bool log = false;

        //  0 for a continuous control, otherwise how many values it really has.
        //  `unison_voices` is the reason this field exists: it lives on 1..16,
        //  so a normalised step of 0.25 moves it by a thirtieth of a voice - a
        //  descent spends the whole search between 4.2 and 4.3 voices and never
        //  hears what four voices sound like. Indexed controls stay continuous
        //  coordinates inside the search (so the walk, the probes and the
        //  Gram-Schmidt all still work) and are rounded on the way out.
        int steps = 0;
    };

    //  The thirteen, and why they are these thirteen.
    //
    //  The first nine each change the *trajectory* of a note rather than only
    //  its colour: the frame it starts on, how far an envelope walks it, how
    //  fast that envelope moves, how bright the morph is, and the amplitude
    //  envelope that decides when any of it is heard.
    //
    //  The last four exist because nine genes only held five or six dimensions.
    //  Measured: with the nine alone, two strand ends came out 1.51 dB apart as
    //  heard, because `osc_1_wave_frame` and `osc_1_spectral_morph_amount` both
    //  move brightness and are one dimension wearing two names.
    //
    //  `cutoff` overlaps `morph` on purpose. Two genes that can compensate for
    //  each other turn the optimum from a point into a line, and a line is the
    //  only thing a strand can run along.
    //
    //  `depthControl` is passed in because it is not a fixed name: the depth is
    //  a modulation slot's amount, and the slot depends on where the frame
    //  connection landed in the matrix (modulation_7_amount, modulation_3_amount
    //  ...). Callers get it from connectModulation's reply.
    inline std::vector<Gene> genes (const std::string& depthControl)
    {
        return {
            { "FRAME",  "osc_1_wave_frame",             0.0f,   256.0f, false },
            { "DEPTH",  depthControl,                   0.0f,     1.0f, false },
            { "F-ATK",  "env_2_attack",                 0.010f,  2.378f, true },
            { "F-POW",  "env_2_attack_power",         -20.0f,   20.0f,  false },
            { "MORPH",  "osc_1_spectral_morph_amount",  0.0f,     1.0f, false },
            { "DIST",   "osc_1_distortion_amount",      0.0f,     0.5f, false },
            { "DECAY",  "env_1_decay",                  0.050f,  2.378f, true },
            { "SUS",    "env_1_sustain",                0.0f,     1.0f, false },
            { "REL",    "env_1_release",                0.050f,  2.378f, true },
            { "CUTOFF", "filter_1_cutoff",             40.0f,   130.0f, true },
            { "RES",    "filter_1_resonance",           0.0f,     0.75f, false },
            { "DRIVE",  "filter_1_drive",               0.0f,    20.0f,  false },
            { "A-POW",  "env_1_attack_power",         -20.0f,   20.0f,  false },
        };
    }

    //  Pinned, never searched.
    //
    //  The first three make the frame envelope walk the table once and stay
    //  there: with sustain below 1 it walks up and then back down, which is the
    //  opposite of what a plucked source does. The last three exist because
    //  three of the genes above were dead controls - measured on a fresh
    //  instance, filter_1_on was 0, so cutoff, resonance and drive did nothing
    //  no matter what the search wrote into them. A gene that cannot be heard is
    //  worse than no gene: it dilutes every distance.
    inline const std::vector<std::pair<std::string, float>>& pinned()
    {
        static const std::vector<std::pair<std::string, float>> p {
            { "env_2_sustain", 1.0f }, { "env_2_decay", 0.0f }, { "env_2_release", 0.0f },
            { "filter_1_on",   1.0f }, { "filter_1_model", 0.0f }, { "filter_1_mix", 1.0f },
        };
        return p;
    }

    //  The synthesizer's own parameters, on top of the four that make a table
    //  move.
    //
    //  Why not genes() with more names on it
    //  ------------------------------------
    //  genes() was written when slot 0 held a sliced recording, and it describes
    //  a playback: frame, how far an envelope walks it, how fast. Those four are
    //  kept here - the first measured attempt to drop them stalled at 8.2 dB, and
    //  the axis probes said why: not one of the eighteen directions away from the
    //  root bought more than 0.06 dB. A stack of static waveforms and a filter
    //  cannot follow a spectrum that moves, and the recording being grown against
    //  moves over its two seconds.
    //
    //  What is new is everything a synthesizer adds on top of a waveform: the
    //  oscillator's stack (unison voices, detune, stereo spread, phase), its
    //  phase-distortion and spectral-morph amounts, a second oscillator layer,
    //  the filter's model as well as its cutoff, and the amplitude envelope's
    //  shape. Each is a knob with a name in the UI, and unlike the four above
    //  each can be turned afterwards without the patch falling apart - which is
    //  the property that makes a grown node a patch rather than a re-render.
    inline std::vector<Gene> synthGenes (const std::string& depthControl)
    {
        //  Eight, from vital::FilterModel: analog, dirty, ladder, digital,
        //  diode, formant, comb, phase. Spelled out because this file
        //  deliberately knows nothing about vital - see the note at the top.
        constexpr int kFilterModels = 8;

        return {
            //  Movement first, and this is the correction that mattered: an
            //  eighteen-gene table without these three stalled at 8.2 dB, and
            //  the probes said so plainly - from the root, not one of the
            //  eighteen directions bought more than 0.06 dB. The recording the
            //  tree is grown against changes over its two seconds, and a stack of
            //  static waveforms plus a filter cannot follow a spectrum that
            //  moves. These three are what let the table walk.
            { "FRAME",   "osc_1_wave_frame",             0.0f,     256.0f, false,  0 },
            { "DEPTH",   depthControl,                   0.0f,       1.0f, false,  0 },
            { "F-ATK",   "env_2_attack",              0.0100f,     2.378f, true,   0 },
            { "F-POW",   "env_2_attack_power",        -20.0f,      20.0f, false,  0 },

            //  Then the synthesizer's own parameters.
            { "UNISON",  "osc_1_unison_voices",          1.0f,      16.0f, false, 16 },
            { "DETUNE",  "osc_1_unison_detune",          0.0f,      10.0f, false,  0 },
            { "SPREAD",  "osc_1_stereo_spread",          0.0f,       1.0f, false,  0 },
            { "PHASE",   "osc_1_phase",                  0.0f,       1.0f, false,  0 },
            { "PD-AMT",  "osc_1_distortion_amount",      0.0f,       1.0f, false,  0 },
            { "MORPH",   "osc_1_spectral_morph_amount",  0.0f,       1.0f, false,  0 },
            { "SUB-LV",  "osc_2_level",                  0.0f,       1.0f, false,  0 },
            { "SUB-TR",  "osc_2_transpose",            -24.0f,      24.0f, false, 49 },
            { "SUB-SH",  "osc_2_wave_frame",             0.0f,     256.0f, false,  0 },
            { "CUTOFF",  "filter_1_cutoff",             40.0f,     130.0f, true,   0 },
            { "RES",     "filter_1_resonance",           0.0f,      0.75f, false,  0 },
            { "DRIVE",   "filter_1_drive",               0.0f,      20.0f, false,  0 },
            { "FMODEL",  "filter_1_model",               0.0f, (float) (kFilterModels - 1),
                                                                          false, kFilterModels },
            { "ATK",     "env_1_attack",              0.0010f,     2.378f, true,   0 },
            { "DECAY",   "env_1_decay",               0.0500f,     2.378f, true,   0 },
            { "SUS",     "env_1_sustain",                0.0f,       1.0f, false,  0 },
            { "REL",     "env_1_release",             0.0500f,     2.378f, true,   0 },
        };
    }

    //  What has to be true before any of the genes can be heard: the second
    //  oscillator has to be on and routed into the filter, or SUB-LV, SUB-TR and
    //  SUB-SH are three dead controls - the same trap genes() documents with
    //  filter_1_on. The frame envelope is pinned the way genes() pins it: it has
    //  to walk the table once and stay, or a plucked source walks up and back
    //  down.
    inline const std::vector<std::pair<std::string, float>>& pinnedSynth()
    {
        static const std::vector<std::pair<std::string, float>> p {
            { "osc_1_on", 1.0f }, { "osc_1_level", 0.70710678f },
            { "osc_2_on", 1.0f },
            { "filter_1_on", 1.0f }, { "filter_1_mix", 1.0f },
            { "filter_1_osc1_input", 1.0f }, { "filter_1_osc2_input", 1.0f },
            { "filter_1_sample_input", 0.0f },
            { "env_2_sustain", 1.0f }, { "env_2_decay", 0.0f }, { "env_2_release", 0.0f },
            { "env_1_delay", 0.0f }, { "env_1_hold", 0.0f },
        };
        return p;
    }

    // ---- the measurement ----------------------------------------------------
    struct Features
    {
        int frames = 0;
        std::vector<float> shape;      // frames * kBands, dB with each frame's mean removed
        std::vector<float> env;        // frames, dB

        bool valid() const { return frames >= 20; }
    };

    //  One buffer of mono audio -> the feature vector.
    //
    //  `seconds` is the window the search renders, not the length of the input:
    //  a ten-second take is measured by its first two seconds, which is the part
    //  every candidate is also rendered for. Comparing different lengths would
    //  make a long source look closer to a candidate that has a long tail.
    inline Features featuresOf (const float* mono, int numSamples, double sampleRate,
                               double seconds = 2.0)
    {
        Features out;

        if (mono == nullptr || numSamples < kFftSize || sampleRate <= 0.0)
            return out;

        const int hop = juce::jmax (1, (int) std::lround (sampleRate / (double) kFps));
        const int wanted = (int) std::lround (seconds * kFps);
        const int frames = juce::jmin (wanted, (numSamples - kFftSize) / hop + 1);

        if (frames < 20)
            return out;

        //  Band edges, and the bins each band owns, computed once per call.
        std::array<double, kBands + 1> edges { };
        for (int i = 0; i <= kBands; ++i)
            edges[(size_t) i] = kBandLo * std::pow (kBandHi / kBandLo, (double) i / kBands);

        std::array<int, kBands> binLo { }, binHi { };
        for (int b = 0; b < kBands; ++b)
        {
            binLo[(size_t) b] = (int) std::ceil (edges[(size_t) b] * kFftSize / sampleRate);
            binHi[(size_t) b] = (int) std::ceil (edges[(size_t) b + 1] * kFftSize / sampleRate);
            binLo[(size_t) b] = juce::jlimit (0, kFftSize / 2, binLo[(size_t) b]);
            binHi[(size_t) b] = juce::jlimit (0, kFftSize / 2 + 1, binHi[(size_t) b]);
        }

        //  numpy.hanning's denominator is N-1, and this is that window: the
        //  numbers in docs/SAMPLE2PRESET.md were measured with it, and a
        //  half-sample difference in a window is a difference in every distance
        //  below, so it is worth matching rather than rounding.
        std::vector<float> window ((size_t) kFftSize);
        for (int i = 0; i < kFftSize; ++i)
            window[(size_t) i] = 0.5f - 0.5f * (float) std::cos (2.0 * juce::MathConstants<double>::pi
                                                                 * i / (kFftSize - 1));

        juce::dsp::FFT fft (kFftOrder);
        std::vector<juce::dsp::Complex<float>> in ((size_t) kFftSize), outBuf ((size_t) kFftSize);

        out.frames = frames;
        out.shape.assign ((size_t) frames * kBands, 0.0f);
        out.env.assign ((size_t) frames, 0.0f);

        std::array<double, kBands> power { };

        for (int f = 0; f < frames; ++f)
        {
            const int start = f * hop;

            double sumSquares = 0.0;
            for (int i = 0; i < kFftSize; ++i)
            {
                const float s = mono[start + i];
                in[(size_t) i] = { s * window[(size_t) i], 0.0f };
                sumSquares += (double) s * (double) s;
            }

            fft.perform (in.data(), outBuf.data(), false);

            power.fill (0.0);

            for (int b = 0; b < kBands; ++b)
            {
                double sum = 0.0;
                for (int k = binLo[(size_t) b]; k < binHi[(size_t) b]; ++k)
                {
                    const auto c = outBuf[(size_t) k];
                    sum += (double) c.real() * c.real() + (double) c.imag() * c.imag();
                }
                power[(size_t) b] = sum;
            }

            double total = 0.0;
            for (double p : power)
                total += p;
            total = juce::jmax (total, 1.0e-30);

            //  Each band as a fraction of that frame's total, floored at -60 dB.
            //  Without the floor the search optimises the noise floor: a 16-partial
            //  source leaves nine of these twenty-four bands empty, and empty bands
            //  where both sides are silent still differ by tens of decibels.
            float mean = 0.0f;
            for (int b = 0; b < kBands; ++b)
            {
                const float db = 10.0f * (float) std::log10 (juce::jmax (power[(size_t) b], 1.0e-14)
                                                             / total);
                const float floored = juce::jmax (db, kFloorDb);
                out.shape[(size_t) f * kBands + b] = floored;
                mean += floored;
            }

            mean /= (float) kBands;
            for (int b = 0; b < kBands; ++b)
                out.shape[(size_t) f * kBands + b] -= mean;      // shape, not loudness

            out.env[(size_t) f] = 20.0f * (float) std::log10 (
                juce::jmax ((float) std::sqrt (sumSquares / kFftSize), 1.0e-9f));
        }

        float envMean = 0.0f;
        for (float e : out.env)
            envMean += e;
        envMean /= (float) frames;
        for (float& e : out.env)
            e -= envMean;

        return out;
    }

    //  Weighted L1: spectrum 1.0, envelope 0.5. Zero means indistinguishable,
    //  and that is not a figure of speech - it is the same function that says
    //  how far apart two strand ends are as *heard*.
    inline float distance (const Features& target, const Features& candidate)
    {
        if (! target.valid() || ! candidate.valid())
            return 1.0e9f;

        const int n = juce::jmin (target.frames, candidate.frames);

        double dShape = 0.0, dEnv = 0.0;
        for (int f = 0; f < n; ++f)
        {
            for (int b = 0; b < kBands; ++b)
                dShape += std::abs ((double) target.shape[(size_t) f * kBands + b]
                                    - (double) candidate.shape[(size_t) f * kBands + b]);

            dEnv += std::abs ((double) target.env[(size_t) f] - (double) candidate.env[(size_t) f]);
        }

        return (float) (dShape / (n * kBands) + 0.5 * dEnv / n);
    }

    // ---- gene space ---------------------------------------------------------
    //
    //  Everything inside the loop is normalised to [-1, 1], because that is the
    //  only way a distance along a strand means the same thing for a 2.4 second
    //  envelope and a 256-frame index.
    inline std::vector<float> toReal (const std::vector<float>& unit, const std::vector<Gene>& table)
    {
        std::vector<float> out ((size_t) table.size(), 0.0f);

        for (size_t i = 0; i < table.size() && i < unit.size(); ++i)
        {
            const auto& g = table[i];
            const float u = juce::jlimit (-1.0f, 1.0f, unit[i]);

            if (g.steps > 1)
            {
                const float span = (float) (g.steps - 1);
                const float k = std::round ((u + 1.0f) * 0.5f * span);
                out[i] = g.lo + k / span * (g.hi - g.lo);
            }
            else if (g.log && g.lo > 0.0f && g.hi > g.lo)
            {
                const float mid = std::sqrt (g.lo * g.hi);
                out[i] = juce::jlimit (g.lo, g.hi,
                                       mid * std::pow (g.hi / g.lo, u * 0.5f));
            }
            else
            {
                out[i] = juce::jlimit (g.lo, g.hi,
                                       (g.lo + g.hi) * 0.5f + u * (g.hi - g.lo) * 0.5f);
            }
        }

        return out;
    }

    inline std::vector<float> fromReal (const std::vector<float>& values, const std::vector<Gene>& table)
    {
        std::vector<float> out ((size_t) table.size(), 0.0f);

        for (size_t i = 0; i < table.size(); ++i)
        {
            const auto& g = table[i];
            const float v = juce::jlimit (g.lo, g.hi, i < values.size() ? values[i]
                                                                       : (g.lo + g.hi) * 0.5f);

            if (g.log && g.lo > 0.0f && g.hi > g.lo)
            {
                const float mid = std::sqrt (g.lo * g.hi);
                out[i] = 2.0f * std::log (v / mid) / std::log (g.hi / g.lo);
            }
            else
            {
                out[i] = (v - (g.lo + g.hi) * 0.5f) / juce::jmax ((g.hi - g.lo) * 0.5f, 1.0e-9f);
            }
        }

        return out;
    }

    // ---- what the tree is ---------------------------------------------------
    struct Node
    {
        float t = 0.0f;                 // 0.2 .. 1.0 along the strand
        float db = 0.0f;                // distance at this node
        std::vector<float> vec;         // normalised genome
    };

    struct Strand
    {
        std::string gene;               // which organ it grows, for the label
        bool closer = false;            // the last one heads at the source
        std::vector<Node> nodes;
        int bestNode = -1;              // index of the closest node on this strand
    };

    struct Tree
    {
        std::vector<Strand> strands;
        std::vector<float> seedVec;     // where the search started (the built patch)
        std::vector<float> rootVec;     // the node every strand grows from
        std::vector<float> bestVec;     // the winner
        float seedDb = 0.0f, rootDb = 0.0f, bestDb = 0.0f;

        //  How far apart the strand ends are *as heard* - the same distance
        //  function, so zero would mean two strands render to the same sound.
        //  Measured because it is the number that decides whether a tree is worth
        //  drawing: four strands that sound alike are one strand drawn four
        //  times, no matter how far apart their genomes are.
        float minHeard = 0.0f, meanHeard = 0.0f;

        //  What one step along each gene costs and buys, from the root: [0] is
        //  +1 step, [1] is -1. Kept because it is the only record of whether the
        //  search had anywhere to go. A strand that walks five nodes without
        //  moving is ambiguous on its own - is the gene dead, or is the root a
        //  local optimum in that direction? These two numbers tell them apart,
        //  and they are what the genome list is read against.
        std::vector<std::array<float, 2>> probeDb;
        std::vector<std::array<float, 2>> probeSpread;

        int renders = 0;
        double elapsedSeconds = 0.0;
    };

    //  Everything the algorithm needs from the outside world. Two functions and
    //  two flags: write a genome, render it, stop?, tell me how far along.
    struct Field
    {
        std::function<void (const std::vector<float>& /*real values*/)> apply;
        std::function<bool (juce::AudioBuffer<float>&, double& /*sample rate*/)> render;
        std::function<bool ()> cancelled;
        std::function<void (int done, int total)> progress;
    };

    struct Settings
    {
        int box = 56;                   // Halton points that fill the box
        int nodes = 5;                  // per strand
        int strands = 4;
        float radius = 0.35f;           // how far one full step moves, in [-1,1] units
        int refineGenes = 6;
        double seconds = 2.0;
    };

    namespace detail
    {
        inline float halton (int index, int base)
        {
            float f = 1.0f, r = 0.0f;

            for (int i = index; i > 0; i /= base)
            {
                f /= (float) base;
                r += f * (float) (i % base);
            }

            return r;
        }

        //  One prime per dimension: independent uniforms clump in thirteen
        //  dimensions, and a clumped box is a box with corners nobody looked in.
        inline const std::vector<int>& primes()
        {
            static const std::vector<int> p { 2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37, 41, 43, 47, 53 };
            return p;
        }
    }

    // ---- the search ---------------------------------------------------------
    //
    //  The loop, in the order it was proved:
    //
    //    1. a Halton sample of the whole box, because coordinate descent from a
    //       seed cannot cross a valley and a seed is one opinion, not a start;
    //    2. descent from the best of those (1.0 / 0.5 / 0.25);
    //    3. one probe each way along every gene, which measures how loud each
    //       organ is and what it charges;
    //    4. three strands along the highest gain-per-cost genes, and one along
    //       the gradient pushed off those axes;
    //    5. five nodes per strand, all rooted at the same node;
    //    6. refine on the six genes the strand heads disagreed about.
    inline Tree grow (const Field& field,
                      const Features& target,
                      const std::vector<float>& seedVec,
                      const std::vector<Gene>& table,
                      const Settings& set)
    {
        const int D = (int) table.size();

        Tree tree;
        tree.seedVec = seedVec;

        const int total = 1 + set.box + 3 * D * 2 + 1 + 2 * D
                        + set.strands * set.nodes + 3 * set.refineGenes * 2;

        struct Judge
        {
            const Field& field;
            const Features& target;
            const Settings& set;
            int total = 0;
            int n = 0;
            bool stopped = false;
            Features last;

            float eval (const std::vector<float>& vec)
            {
                if (stopped)
                    return 1.0e9f;

                if (field.cancelled && field.cancelled())
                {
                    stopped = true;
                    return 1.0e9f;
                }

                field.apply (vec);

                juce::AudioBuffer<float> buffer;
                double rate = 0.0;

                if (! field.render (buffer, rate) || buffer.getNumSamples() <= 0)
                {
                    stopped = true;
                    return 1.0e9f;
                }

                std::vector<float> mono ((size_t) buffer.getNumSamples(), 0.0f);
                const int channels = juce::jmax (1, buffer.getNumChannels());

                for (int ch = 0; ch < channels; ++ch)
                    for (int i = 0; i < buffer.getNumSamples(); ++i)
                        mono[(size_t) i] += buffer.getSample (ch, i);

                for (float& v : mono)
                    v /= (float) channels;

                last = featuresOf (mono.data(), (int) mono.size(), rate, set.seconds);
                ++n;

                if (field.progress && (n % 4) == 0)
                    field.progress (n, total);

                return distance (target, last);
            }
        };

        Judge judge { field, target, set, total, 0, false, {} };

        float seedDb = judge.eval (seedVec);
        tree.seedDb = seedDb;

        std::vector<float> bestVec = seedVec;
        float bestDb = seedDb;

        //  ---- 1. fill the box ------------------------------------------------
        std::vector<std::pair<float, std::vector<float>>> box;
        box.reserve ((size_t) set.box);

        for (int i = 0; i < set.box && ! judge.stopped; ++i)
        {
            std::vector<float> v ((size_t) D, 0.0f);

            for (int d = 0; d < D; ++d)
                v[(size_t) d] = detail::halton (i + 1, detail::primes()[(size_t) (d % (int) detail::primes().size())])
                              * 2.0f - 1.0f;

            box.emplace_back (judge.eval (v), v);
        }

        std::sort (box.begin(), box.end(),
                   [] (const auto& a, const auto& b) { return a.first < b.first; });

        if (! box.empty() && box.front().first < bestDb)
        {
            bestDb = box.front().first;
            bestVec = box.front().second;
        }

        //  ---- descent --------------------------------------------------------
        auto descend = [&] (const std::vector<float>& startVec, float startDb,
                            const std::vector<int>& order, const std::vector<float>& steps)
        {
            std::vector<float> bv = startVec;
            float bd = startDb;

            for (float step : steps)
            {
                for (int i : order)
                {
                    for (float sign : { 1.0f, -1.0f })
                    {
                        if (judge.stopped)
                            return std::pair<std::vector<float>, float> { bv, bd };

                        std::vector<float> node = bv;
                        node[(size_t) i] = juce::jlimit (-1.0f, 1.0f,
                                                         node[(size_t) i] + sign * set.radius * step);
                        const float d = judge.eval (node);

                        if (d < bd)
                        {
                            bd = d;
                            bv = node;
                        }
                    }
                }
            }

            return std::pair<std::vector<float>, float> { bv, bd };
        };

        std::vector<int> all ((size_t) D);
        for (int i = 0; i < D; ++i)
            all[(size_t) i] = i;

        if (! judge.stopped)
        {
            auto r = descend (bestVec, bestDb, all, { 1.0f, 0.5f, 0.25f });
            bestVec = r.first;
            bestDb = r.second;
        }

        //  ---- 2. one probe each way along every gene -------------------------
        //
        //  This replaced an isotropic scatter and the reason is dimensional:
        //  24 random directions in 13 dimensions cover almost nothing, so the
        //  principal axes they imply are noise. Twenty-six axis probes cost the
        //  same and say something exact - how loud one organ is, and what it
        //  charges for the change. It also names the strand, which a principal
        //  axis can never do.
        const float rootDb = judge.eval (bestVec);
        const std::vector<float> rootVec = bestVec;
        const Features rootFeat = judge.last;

        if (! judge.stopped)
        {
            bestDb = juce::jmin (bestDb, rootDb);
        }

        std::vector<std::array<float, 2>> probeDb ((size_t) D);      // +1, -1
        std::vector<std::array<float, 2>> probeSpread ((size_t) D);

        for (int i = 0; i < D; ++i)
            for (int s = 0; s < 2; ++s)
            {
                const float sign = s == 0 ? 1.0f : -1.0f;

                std::vector<float> v = rootVec;
                v[(size_t) i] = juce::jlimit (-1.0f, 1.0f, v[(size_t) i] + sign * set.radius);

                const float dm = judge.eval (v);
                probeDb[(size_t) i][(size_t) s] = dm;
                probeSpread[(size_t) i][(size_t) s] = distance (rootFeat, judge.last);
            }

        //  Gain: decibels of new sound per decibel of match given up. The 0.3 is
        //  a soft floor so a gene that costs nothing divides by something.
        struct Gain { float gain = 0.0f; float sign = 1.0f; float spread = 0.0f; float cost = 0.0f; };
        std::vector<Gain> gains ((size_t) D);

        for (int i = 0; i < D; ++i)
        {
            for (int s = 0; s < 2; ++s)
            {
                const float sign = s == 0 ? 1.0f : -1.0f;
                const float cost = juce::jmax (0.0f, probeDb[(size_t) i][(size_t) s] - rootDb);
                const float g = probeSpread[(size_t) i][(size_t) s] / (0.3f + cost);

                if (s == 0 || g > gains[(size_t) i].gain)
                {
                    gains[(size_t) i].gain = g;
                    gains[(size_t) i].sign = sign;
                    gains[(size_t) i].spread = probeSpread[(size_t) i][(size_t) s];
                    gains[(size_t) i].cost = cost;
                }
            }
        }

        std::vector<int> order ((size_t) D);
        for (int i = 0; i < D; ++i)
            order[(size_t) i] = i;

        std::sort (order.begin(), order.end(),
                   [&] (int a, int b) { return gains[(size_t) a].gain > gains[(size_t) b].gain; });

        //  ---- 3. strands -----------------------------------------------------
        std::vector<std::vector<float>> dirs;

        for (int k = 0; k < set.strands - 1 && k < (int) order.size(); ++k)
        {
            std::vector<float> u ((size_t) D, 0.0f);
            const int i = order[(size_t) k];
            u[(size_t) i] = gains[(size_t) i].sign;
            dirs.push_back (u);
        }

        //  The last strand walks the gradient - the direction that buys the most
        //  match per step. It is rarely one gene, so it has to be pushed off the
        //  axes the others already cover: measured, the raw gradient pointed 0.87
        //  along `cutoff`, which *is* another strand, and the two came out 0.81 dB
        //  apart as heard.
        {
            std::vector<float> u ((size_t) D, 0.0f);

            for (int i = 0; i < D; ++i)
                u[(size_t) i] = probeDb[(size_t) i][0] - probeDb[(size_t) i][1];

            for (auto& v : dirs)
            {
                float dot = 0.0f;
                for (int i = 0; i < D; ++i)
                    dot += u[(size_t) i] * v[(size_t) i];

                for (int i = 0; i < D; ++i)
                    u[(size_t) i] -= dot * v[(size_t) i];
            }

            float norm = 0.0f;
            for (float x : u)
                norm += x * x;
            norm = std::sqrt (norm);

            if (norm < 1.0e-6f)
            {
                //  Nothing left once the chosen axes are removed: take the best
                //  gene that has not already got a strand instead of a duplicate.
                std::vector<bool> taken ((size_t) D, false);
                for (auto& v : dirs)
                {
                    int arg = 0;
                    for (int i = 1; i < D; ++i)
                        if (std::abs (v[(size_t) i]) > std::abs (v[(size_t) arg]))
                            arg = i;
                    taken[(size_t) arg] = true;
                }

                u.assign ((size_t) D, 0.0f);

                for (int i : order)
                    if (! taken[(size_t) i])
                    {
                        u[(size_t) i] = gains[(size_t) i].sign;
                        break;
                    }
            }

            norm = 0.0f;
            for (float x : u)
                norm += x * x;
            norm = std::sqrt (juce::jmax (norm, 1.0e-12f));

            for (float& x : u)
                x /= norm;

            dirs.push_back (u);
        }

        tree.rootVec = rootVec;
        tree.rootDb = rootDb;
        tree.probeDb = probeDb;
        tree.probeSpread = probeSpread;

        std::vector<std::vector<float>> headVecs;
        std::vector<Features> endFeats;

        for (int s = 0; s < (int) dirs.size() && ! judge.stopped; ++s)
        {
            Strand strand;
            const auto& u = dirs[(size_t) s];

            int arg = 0;
            for (int i = 1; i < D; ++i)
                if (std::abs (u[(size_t) i]) > std::abs (u[(size_t) arg]))
                    arg = i;

            strand.gene = table[(size_t) arg].name;

            //  "Closer" is a claim about the walk, not about the direction it
            //  started in, so it is only set when the walk actually arrived
            //  somewhere better. Measured: the gradient strand often does not -
            //  the root is a local optimum and every direction leaves it worse -
            //  and a label that says CLOSER above a column of worse nodes is a
            //  promise the picture breaks.
            strand.closer = s == (int) dirs.size() - 1;

            float bestHereDb = rootDb;
            std::vector<float> bestHereVec = rootVec;

            for (int k = 0; k < set.nodes; ++k)
            {
                const float t = set.nodes > 1
                                  ? 0.2f + 0.8f * (float) k / (float) (set.nodes - 1)
                                  : 1.0f;

                std::vector<float> node ((size_t) D, 0.0f);
                for (int i = 0; i < D; ++i)
                    node[(size_t) i] = juce::jlimit (-1.0f, 1.0f,
                                                    rootVec[(size_t) i] + u[(size_t) i] * set.radius * t);

                const float d = judge.eval (node);

                Node n;
                n.t = t;
                n.db = d;
                n.vec = node;
                strand.nodes.push_back (n);

                if (d < bestHereDb)
                {
                    bestHereDb = d;
                    bestHereVec = node;
                    strand.bestNode = k;
                }
            }

            if (bestHereDb < bestDb)
            {
                bestDb = bestHereDb;
                bestVec = bestHereVec;
            }

            //  Settled after the walk, not before it: see the note above.
            strand.closer = strand.closer && bestHereDb < rootDb - 0.05f;

            headVecs.push_back (bestHereVec);
            endFeats.push_back (judge.last);
            tree.strands.push_back (strand);
        }

        //  The strand ends, compared with the search's own ruler.
        if (endFeats.size() > 1)
        {
            float minGap = 1.0e9f, sum = 0.0f;
            int pairs = 0;

            for (size_t a = 0; a < endFeats.size(); ++a)
                for (size_t b = a + 1; b < endFeats.size(); ++b)
                {
                    const float gap = distance (endFeats[a], endFeats[b]);
                    minGap = juce::jmin (minGap, gap);
                    sum += gap;
                    ++pairs;
                }

            tree.minHeard  = minGap;
            tree.meanHeard = pairs > 0 ? sum / (float) pairs : 0.0f;
        }

        //  ---- 4. refine ------------------------------------------------------
        //
        //  Only the genes the strand heads disagreed about: a gene every head
        //  agrees on is not where the answer is hiding.
        if (! judge.stopped && ! headVecs.empty())
        {
            std::vector<std::pair<float, int>> spread;
            spread.reserve ((size_t) D);

            for (int i = 0; i < D; ++i)
            {
                float mean = 0.0f;
                for (auto& v : headVecs)
                    mean += v[(size_t) i];
                mean /= (float) headVecs.size();

                float var = 0.0f;
                for (auto& v : headVecs)
                    var += (v[(size_t) i] - mean) * (v[(size_t) i] - mean);

                spread.emplace_back (std::sqrt (var / (float) headVecs.size()), i);
            }

            std::sort (spread.begin(), spread.end(),
                       [] (const auto& a, const auto& b) { return a.first > b.first; });

            std::vector<int> refineOrder;
            for (int k = 0; k < set.refineGenes && k < (int) spread.size(); ++k)
                refineOrder.push_back (spread[(size_t) k].second);

            auto r = descend (bestVec, bestDb, refineOrder, { 0.5f, 0.25f, 0.125f });
            bestVec = r.first;
            bestDb = r.second;
        }

        tree.bestVec = bestVec;
        tree.bestDb = bestDb;
        tree.renders = judge.n;

        if (field.progress)
            field.progress (judge.n, juce::jmax (judge.n, total));

        return tree;
    }
}
