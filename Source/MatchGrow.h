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

            //  Every one of these defaults to 1.0, which means a different
            //  oscillator phase on every note-on. For a search that is fatal in a
            //  way that is easy to miss: measured on one genome, three renders
            //  spread 0.329 dB with the lottery on and 0.002 dB with it off, so
            //  every tree was hill-climbing a score that jittered by a third of a
            //  decibel per call. The best of 218 such samples came out 0.37 dB
            //  below what the same genome renders deterministically - the
            //  search was partly reporting its luck.
            { "osc_1_random_phase", 0.0f }, { "osc_2_random_phase", 0.0f },
            { "osc_3_random_phase", 0.0f }, { "sample_random_phase", 0.0f },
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
    inline std::vector<Gene> synthGenes (const std::string& depthControl,
                                        const std::string& lfoAmountControl = {})
    {
        //  Eight, from vital::FilterModel: analog, dirty, ladder, digital,
        //  diode, formant, comb, phase. Spelled out because this file
        //  deliberately knows nothing about vital - see the note at the top.
        constexpr int kFilterModels = 8;

        std::vector<Gene> g {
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

        //  The second way to make the table move, and the one a synth player
        //  would reach for. The frame envelope walks once and stops: it can
        //  follow a swell, not a vibrato. An LFO repeats, and - this is the
        //  part that matters for "is the result a patch" - its rate, phase and
        //  fade are knobs with names on the front panel, so a node that leans
        //  on them can be read and edited by somebody who was not here.
        //
        //  Both wires land on osc_1_wave_frame and their amounts add. That is
        //  deliberate: how much of the movement is the one-shot sweep and how
        //  much is the repeating one is a property of the recording, so the
        //  search decides it instead of me. Fixing the split by hand would be a
        //  guess, and the four-source measurement in docs 17.8 says the guess
        //  would be wrong for at least one of them.
        //
        //  lfo_1_frequency is kExponential with 2^v Hz, so -1.5..2 is 0.35 Hz
        //  to 4 Hz - one sweep per three seconds up to one per 250 ms, which is
        //  the range that covers both "slow filter-ish drift" and "audible
        //  wobble" inside a two-second window.
        if (! lfoAmountControl.empty())
        {
            g.push_back ({ "L-RATE",  "lfo_1_frequency",    -1.5f,     2.0f, false, 0 });
            g.push_back ({ "L-AMT",   lfoAmountControl,      0.0f,     1.0f, false, 0 });
            g.push_back ({ "L-PHASE", "lfo_1_phase",         0.0f,     1.0f, false, 0 });
            g.push_back ({ "L-FADE",  "lfo_1_fade_time",     0.0f,     8.0f, false, 0 });
        }

        //  The one gene that is not an engine control, and the reason the
        //  genome stops at twenty-five for a different reason than it used to.
        //
        //  FOLD is a wave modifier, not a knob: it changes *which harmonics the
        //  table holds*, which is the axis every gene above misses. Doc 18.10
        //  measured three waveform axes one at a time on a finished tree and
        //  found warpH and warpV both strictly best at zero - but fold at 0.5
        //  read 3.7067 against 3.9600 at fold 0, three repeats inside 0.0002.
        //  That is a real axis with a real valley, and freezing it at a
        //  hand-picked 0.5 would make the number unearnable: a genome measured
        //  at 3.9601 and the same genome folded to 3.7067 are the same preset
        //  unless fold is part of the genome.
        //
        //  `control` is empty on purpose. The search's write path skips it and
        //  the render's prepare hook reads it instead, because a fold is a
        //  wavetable rebuild inside the measurement window, not a control
        //  write - see renderLoadedNote's prepare parameter and
        //  installShapedTable. Empty is the marker: no engine control can have
        //  an empty name, so the two are never confused.
        //
        //  Range 0..1, not 0..3. Fold repeats with period 1.0 - measured, the
        //  sweep read 3.9600 at both 0.0 and 1.0 - so 1.0 is the far edge of
        //  one period and anything past it is a second lap over the same waves.
        g.push_back ({ "FOLD", "", 0.0f, 1.0f, false, 0 });

        return g;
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

            //  Three names used to be here - filter_1_osc1_input,
            //  filter_1_osc2_input, filter_1_sample_input - and none of them
            //  exists. `list prefix=filter_1` returns sixteen controls and the
            //  routing ones are not among them, so those three writes went
            //  nowhere and the entry read like a pin that was holding something.
            //  A write to an unknown name is silent on this port, which is why it
            //  survived: the only symptom of a no-op pin is a gene that looks
            //  dead, and CUTOFF measured +0.25 dB on a single step, so the filter
            //  was already receiving the oscillator through `osc_1_destination`.
            { "env_2_sustain", 1.0f }, { "env_2_decay", 0.0f }, { "env_2_release", 0.0f },
            { "env_1_delay", 0.0f }, { "env_1_hold", 0.0f },

            //  L-RATE is meaningless against the host's tempo: an offline render
            //  has no transport, so a synced LFO either free-runs at whatever the
            //  last tempo was or stops. Sync = 0 is "Seconds", the free rate, and
            //  the one setting that makes the gene mean the same thing on every
            //  machine and in every render.
            { "lfo_1_sync", 0.0f },

            //  See pinned(): the random-phase lottery. Pinned here for the same
            //  reason and measured the same way - 0.329 dB of spread per render
            //  against a 0.002 dB floor.
            { "osc_1_random_phase", 0.0f }, { "osc_2_random_phase", 0.0f },
            { "osc_3_random_phase", 0.0f }, { "sample_random_phase", 0.0f },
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

    //  One offset, fixed by the data rather than chosen by the search.
    //
    //  This replaces an earlier version that took the *smallest* distance over
    //  every offset in range. That one was measured and thrown away: the offset
    //  becomes a free parameter the search can spend, and it spends it. On the
    //  strong-attack source it walked the offset to the edge of the range
    //  (-6 frames, the limit) and paid for it with 2.1 dB of real accuracy
    //  (3.19 -> 5.28). A search that is offered a discount will take it.
    //
    //  What is left is a single offset per candidate, decided by the correlation
    //  of the two envelopes. It corrects a rigid slip between "the recording
    //  starts here" and "this patch starts here" without handing the search a
    //  knob. The offset is still a function of the candidate, so it is not
    //  perfectly inert - but it is not optimised, which was the whole problem.
    inline int envelopeShift (const Features& target, const Features& candidate, int maxShift)
    {
        if (! target.valid() || ! candidate.valid())
            return 0;

        const int n = juce::jmin (target.frames, candidate.frames);
        const int lim = juce::jmin (maxShift, n / 4);

        int best = 0;
        double bestScore = -1.0e30;

        for (int s = -lim; s <= lim; ++s)
        {
            const int lo = juce::jmax (0, -s);
            const int hi = juce::jmin (n, n - s);
            const int m = hi - lo;

            if (m < n - n / 4)
                continue;

            double dot = 0.0, ta = 0.0, cb = 0.0;

            for (int f = lo; f < hi; ++f)
            {
                const double a = target.env[(size_t) f];
                const double b = candidate.env[(size_t) (f + s)];

                dot += a * b;
                ta += a * a;
                cb += b * b;
            }

            const double score = dot / std::sqrt (juce::jmax (ta * cb, 1.0e-12));

            if (score > bestScore)
            {
                bestScore = score;
                best = s;
            }
        }

        return best;
    }

    //  The distance at one given offset. Split out so the aligned ruler and any
    //  diagnostic use the same arithmetic as distance().
    inline float distanceAt (const Features& target, const Features& candidate, int shift)
    {
        if (! target.valid() || ! candidate.valid())
            return 1.0e9f;

        if (shift == 0)
            return distance (target, candidate);

        const int n = juce::jmin (target.frames, candidate.frames);
        const int lo = juce::jmax (0, -shift);
        const int hi = juce::jmin (n, n - shift);

        if (hi - lo < n / 2)
            return distance (target, candidate);

        double dShape = 0.0, dEnv = 0.0;

        for (int f = lo; f < hi; ++f)
        {
            const size_t ti = (size_t) f * kBands;
            const size_t ci = (size_t) (f + shift) * kBands;

            for (int b = 0; b < kBands; ++b)
                dShape += std::abs ((double) target.shape[ti + (size_t) b]
                                    - (double) candidate.shape[ci + (size_t) b]);

            dEnv += std::abs ((double) target.env[(size_t) f]
                              - (double) candidate.env[(size_t) (f + shift)]);
        }

        const int m = hi - lo;

        return (float) (dShape / (m * kBands) + 0.5 * dEnv / m);
    }

    inline float distanceAligned (const Features& target, const Features& candidate,
                                 int maxShift, int* shiftOut = nullptr)
    {
        const int s = envelopeShift (target, candidate, maxShift);

        if (shiftOut != nullptr)
            *shiftOut = s;

        return distanceAt (target, candidate, s);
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

        //  The winner measured twice: with the ruler the search used, and with
        //  the strict one. Kept because an aligned search reports a smaller
        //  number than a strict search by construction - the offset is a free
        //  parameter it may spend - so a comparison across modes that only
        //  quotes bestDb would be comparing two different rulers.
        float bestStrictDb = 0.0f;
        int   bestShift = 0;            // frames the winner sits late (negative: early)

        //  How far apart the strand ends are *as heard* - the same distance
        //  function, so zero would mean two strands render to the same sound.
        //  Measured because it is the number that decides whether a tree is worth
        //  drawing: four strands that sound alike are one strand drawn four
        //  times, no matter how far apart their genomes are.
        float minHeard = 0.0f, meanHeard = 0.0f;

        //  Every box point's score, in the order it was rendered.
        //
        //  The box is where the answer comes from - descent buys 0.07 to 0.70 dB
        //  on these sources - so "box 300 came out 2.2 dB worse than box 56" is
        //  only explicable if a point scores differently depending on the run it
        //  is part of. The 56 points of that run are the first 56 of this one, so
        //  with both lists on the record the claim can be checked instead of
        //  argued about.
        std::vector<float> boxScores;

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
        //  Points that fill the box. Fifty-six was the old default and 300 is
        //  what the numbers were finally taken at; 512 does not help, it hurts
        //  (pluck 3.960 -> 4.933 at starts 5), because a denser box pushes a
        //  better-scoring point into the top K and descent then walks into a
        //  worse valley. More points is not more search.
        int box = 300;
        int nodes = 5;                  // per strand
        int strands = 4;
        float radius = 0.35f;           // how far one full step moves, in [-1,1] units
        int refineGenes = 6;
        double seconds = 2.0;

        //  How far a candidate is allowed to slide in time before it is
        //  compared, in frames (50 a second). Zero is the strict ruler this
        //  search has always used: frame f of the candidate against frame f of
        //  the recording, so a patch that arrives 80 ms late is wrong for the
        //  whole two seconds even if every frame of it sounds right.
        //
        //  That is a real bias, not a detail. A recording's first transient
        //  lands where the player played it; a candidate's lands where the
        //  oscillator's attack and the filter's settle put it. Measured on a
        //  speech source, the best tree sat at 100 ms of slip and could never
        //  spend it - which is what a ruler that measures alignment as timbre
        //  looks like.
        int alignFrames = 0;

        //  How many of the box's best points get their own descent. 1 is the
        //  search as it always ran. Raising it cannot make the result worse -
        //  the old single start is still one of the starts - but it saturates:
        //  measured at 3 and at 5 on the 25-gene genome with Kronecker fill,
        //  the result was bit-identical and the extra two descents cost 300
        //  renders. Three is where it stops paying.
        int starts = 3;

        //  How much better a candidate must be before descent takes the step,
        //  in dB. Zero is the search as it has always run: every improvement,
        //  however small, wins the step.
        //
        //  That is not free, and the price was measured. The same genome
        //  renders to ~1e-7 inside one process but moves by 0.003-0.01 dB when
        //  the process's memory layout changes, and nine of three hundred box
        //  points jump 0.2-0.9 dB where the grader's discrete choices land near
        //  a tie. A step won by 0.004 dB is won by that drift, and the walk
        //  then goes wherever the drift pointed: the same exe run from four
        //  directories gave 5.09, 5.10, 5.10 and 7.99 on one seed - two basins
        //  2.9 dB apart. 0.05 dB is below what a listener hears and above every
        //  drift measured so far.
        float tolerance = 0.05f;

        //  Which low-discrepancy sequence fills the box: false is Halton on
        //  primes, true is the Kronecker rotation of the same primes.
        //
        //  Default is Kronecker, because the measurement is not close. On the
        //  25-gene genome at 300 points the box is the whole search's starting
        //  set, and Halton's 2-D projections correlate at |r| = 0.65 there
        //  (docs 18.13), so much of the box is a tied shuffle that drift
        //  reorders. Swapping the sequence gave pluck 5.043 -> 3.960 and swell
        //  5.806 -> 5.154, with repeats bit-identical and the two-directory
        //  gap down from 2.90 dB to 0.047. ERRA_SYNTH_MATCH_BOXSEQ=halton
        //  restores the old fill.
        bool kronecker = true;
    };

    //  Which ruler a Settings asks for, and the frame offset the last call
    //  settled on. One place, so the grader and the report cannot disagree.
    inline float grade (const Features& target, const Features& candidate,
                        const Settings& set, int* shiftOut = nullptr)
    {
        if (set.alignFrames <= 0)
        {
            if (shiftOut != nullptr)
                *shiftOut = 0;

            return distance (target, candidate);
        }

        return distanceAligned (target, candidate, set.alignFrames, shiftOut);
    }

    //  Move the target's time zero to where the sound actually starts.
    //
    //  This is not the same thing as the sliding ruler above, and the difference
    //  was measured rather than argued. A candidate is rendered from the moment
    //  the note is sent: its first frame is already loud. A recording starts
    //  wherever the recorder was running - on the speech source used here, the
    //  first 80 ms are room noise. A ruler that compares frame 0 against frame 0
    //  charges the patch for that silence, every frame, for the whole window.
    //
    //  Measured on huihui_zh.wav: root 39.25 dB strict vs 14.79 with the ruler
    //  sliding 4 frames. The 24 dB was not the patch being wrong, it was the
    //  recording's lead-in. Trimming it once, on the target, is a correction;
    //  letting the search choose an offset is a free parameter it can spend, and
    //  on the strong-attack source that cost 2.1 dB of real accuracy (3.19 ->
    //  5.28). Both are in docs 17.8.4.
    //
    //  -25 dB below the target's own peak is deliberate: a wide gate lets a
    //  breath through as the start, a narrow one trims the attack.
    inline int trimLead (Features& f, float belowDb = 25.0f)
    {
        if (! f.valid())
            return 0;

        float peak = -1.0e9f;

        for (float e : f.env)
            peak = juce::jmax (peak, e);

        int first = 0;

        for (; first < f.frames; ++first)
            if (f.env[(size_t) first] > peak - belowDb)
                break;

        //  Nothing worth cutting, and never cut the whole window: a target that
        //  is silent throughout is a target the search should still be allowed
        //  to fail against.
        if (first < 2 || first > f.frames / 2)
            return 0;

        const int left = f.frames - first;
        const auto cutShape = (std::vector<float>::difference_type) first * kBands;
        const auto cutEnv   = (std::vector<float>::difference_type) first;

        f.shape.erase (f.shape.begin(), f.shape.begin() + cutShape);
        f.env.erase (f.env.begin(), f.env.begin() + cutEnv);
        f.frames = left;

        return first;
    }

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

        //  Kronecker / Weyl: x_d (i) = frac (i * frac (sqrt (p_d))).
        //
        //  Same "one generator per dimension" idea as Halton, but the generator
        //  is an irrational rotation instead of a digit reversal. Measured on
        //  the box this search actually fills (25 genes, 300 points, every
        //  2-D projection correlated), halton-with-48-primes scores
        //  |r| = 0.65 worst-case and Kronecker 0.17; at 56 points Halton is a
        //  perfect 1.0 - two of its dimensions are the same variable again -
        //  and Kronecker holds 0.70. R2 was tried and threw out: its per-axis
        //  generators decay geometrically, so at fourteen dimensions the last
        //  axis spans 3e-4 of the box and 300 points land in one cell.
        inline float kronecker (int index, int prime)
        {
            const double root = std::sqrt ((double) prime);
            const double alpha = root - std::floor (root);
            const double v = (double) index * alpha;

            return (float) (v - std::floor (v));
        }

        //  One prime per dimension: independent uniforms clump in thirteen
        //  dimensions, and a clumped box is a box with corners nobody looked in.
        //
        //  Forty-eight bases, not sixteen. The list used to stop at 53 and the
        //  fill asked for it modulo its own length, so the moment the genome
        //  passed sixteen genes every later dimension was handed a base that
        //  was already in use - at 25 genes nine pairs walked in lockstep
        //  (FRAME with UNISON, ATK with DEPTH, ...) and the box never covered
        //  half of its own grid. The first sixteen entries are unchanged, so a
        //  seed of sixteen genes or fewer keeps its exact points; from the
        //  seventeenth on, every base is new and has to be re-measured.
        inline const std::vector<int>& primes()
        {
            static const std::vector<int> p {
                2,   3,   5,   7,   11,  13,  17,  19,  23,  29,  31,  37,
                41,  43,  47,  53,  59,  61,  67,  71,  73,  79,  83,  89,
                97,  101, 103, 107, 109, 113, 127, 131, 137, 139, 149, 151,
                157, 163, 167, 173, 179, 181, 191, 193, 197, 199, 211, 223 };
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

        //  The waveform gene, if the genome has one.
        //
        //  It is in the table like every other gene - the caller's write path
        //  skips it and its render rebuilds the table instead - but it is not
        //  *searched*. Measured (docs 18.15): running the same 300-point
        //  Kronecker box with fold as a twenty-sixth gene gave 4.3369 dB against
        //  the 3.9601 the twenty-five-gene search reached on the same build,
        //  one after the other. The box's first twenty-five coordinates are
        //  identical in both runs (Kronecker is per-dimension), so nothing was
        //  lost to a thinner grid: the extra coordinate changed each point's
        //  score, which changed the top K, which changed where descent started.
        //  A fold cannot open a new valley - it only reshapes the harmonics of
        //  the wave the oscillator is already reading - so it has no business
        //  steering the walk. It gets polished at the end instead.
        int foldDim = -1;

        for (int i = 0; i < D; ++i)
            if (table[(size_t) i].control.empty())
                foldDim = i;

        //  Twelve points across one fold period, on top of everything else.
        const int foldPoints = foldDim >= 0 ? 12 : 0;

        Tree tree;
        tree.seedVec = seedVec;

        const int total = 1 + set.box + (set.starts > 1 ? (set.starts - 1) * 3 * D * 2 : 0)
                        + 3 * D * 2 + 1 + 2 * D
                        + set.strands * set.nodes + 3 * set.refineGenes * 2
                        + foldPoints;

        struct Judge
        {
            const Field& field;
            const Features& target;
            const Settings& set;
            int total = 0;
            int n = 0;
            bool stopped = false;
            Features last;
            int lastShift = 0;              // frames the last candidate had to slide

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

                return grade (target, last, set, &lastShift);
            }
        };

        Judge judge { field, target, set, total, 0, false, {}, 0 };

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
                v[(size_t) d] = (set.kronecker
                                    ? detail::kronecker (i + 1, detail::primes()[(size_t) (d % (int) detail::primes().size())])
                                    : detail::halton (i + 1, detail::primes()[(size_t) (d % (int) detail::primes().size())]))
                              * 2.0f - 1.0f;

            //  The waveform gene stays at its bottom while the box is being
            //  filled, so these are the twenty-five-gene points with a column of
            //  zeros beside them. Left at the Kronecker value instead, this loop
            //  reproduces the 26-gene run exactly - the 4.3369 above - which is
            //  the experiment this line exists to not repeat.
            if (foldDim >= 0)
                v[(size_t) foldDim] = -1.0f;

            box.emplace_back (judge.eval (v), v);
            tree.boxScores.push_back (box.back().first);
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

                        if (d < bd - set.tolerance)
                        {
                            bd = d;
                            bv = node;
                        }
                    }
                }
            }

            return std::pair<std::vector<float>, float> { bv, bd };
        };

        std::vector<int> all;
        all.reserve ((size_t) D);

        for (int i = 0; i < D; ++i)
            if (i != foldDim)
                all.push_back (i);

        if (! judge.stopped)
        {
            //  Descent is not monotone in its start, and the measurement says so
            //  louder than any argument: raising the box from 56 to 160 points
            //  gives a better best point and a **worse** tree on three of four
            //  sources (saw 3.27 -> 4.23, det 3.19 -> 5.27, zh 21.49 -> 21.45).
            //  A better starting point walked into a worse valley.
            //
            //  What is monotone is descending from the top K and keeping the best
            //  ending: the one start this search has always used is inside that
            //  set, so more starts can only add. `starts` is 1 by default, which
            //  is bit-for-bit the old behaviour.
            const int k = juce::jlimit (1, juce::jmax (1, (int) box.size()), set.starts);

            for (int s = 0; s < k && ! judge.stopped; ++s)
            {
                std::vector<float> startVec = s == 0 ? bestVec : box[(size_t) s].second;
                const float startDb = s == 0 ? bestDb : box[(size_t) s].first;

                auto r = descend (startVec, startDb, all, { 1.0f, 0.5f, 0.25f });

                if (r.second < bestDb)
                {
                    bestVec = r.first;
                    bestDb = r.second;
                }
            }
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
        {
            //  Not probed: a probe is one step along one axis, and the waveform
            //  axis is not searched. Leaving it unprobed also means its gain
            //  stays zero, so it cannot be named as a strand or picked for the
            //  refine pass - which is the whole point of keeping it out of the
            //  walk.
            if (i == foldDim)
                continue;

            for (int s = 0; s < 2; ++s)
            {
                const float sign = s == 0 ? 1.0f : -1.0f;

                std::vector<float> v = rootVec;
                v[(size_t) i] = juce::jlimit (-1.0f, 1.0f, v[(size_t) i] + sign * set.radius);

                const float dm = judge.eval (v);
                probeDb[(size_t) i][(size_t) s] = dm;
                probeSpread[(size_t) i][(size_t) s] = distance (rootFeat, judge.last);
            }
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

                if (d < bestHereDb - set.tolerance)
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
            strand.closer = strand.closer && bestHereDb < rootDb - juce::jmax (0.05f, set.tolerance);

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
                if (i == foldDim)
                    continue;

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

        //  ---- 5. the waveform polish -----------------------------------------
        //
        //  Twelve points across one fold period, at the genome the tree settled
        //  on. This is where the 0.25 dB the axis is worth gets collected, and
        //  it is deliberately the last thing that happens: every number above is
        //  a twenty-five-gene number, so this stage can only improve on them,
        //  never move them.
        //
        //  fold 0 is not swept. It is the incumbent - it is the table every
        //  candidate above was rendered through - so measuring it again would be
        //  a render spent to learn zero.
        if (foldDim >= 0 && ! judge.stopped)
        {
            std::vector<float> foldBestVec = bestVec;
            float foldBestDb = bestDb;

            for (int k = 1; k <= foldPoints; ++k)
            {
                if (judge.stopped)
                    break;

                std::vector<float> v = bestVec;
                v[(size_t) foldDim] = ((float) k / (float) foldPoints) * 2.0f - 1.0f;

                const float d = judge.eval (v);

                if (d < foldBestDb - set.tolerance)
                {
                    foldBestDb = d;
                    foldBestVec = v;
                }
            }

            if (foldBestDb < bestDb)
            {
                bestDb = foldBestDb;
                bestVec = foldBestVec;
            }
        }

        tree.bestVec = bestVec;
        tree.bestDb = bestDb;
        tree.bestStrictDb = bestDb;
        tree.renders = judge.n;

        //  One more render, and only when the ruler could slide. The offset the
        //  winner settled on is not something the descent carries around, and
        //  the number a strict ruler gives for the same patch is the only
        //  honest way to say what the alignment bought - the two figures are the
        //  same render through two rulers, not two searches.
        if (set.alignFrames > 0 && ! judge.stopped)
        {
            tree.bestDb       = judge.eval (bestVec);
            tree.bestStrictDb = distance (target, judge.last);
            tree.bestShift    = judge.lastShift;
        }

        if (field.progress)
            field.progress (judge.n, juce::jmax (judge.n, total));

        return tree;
    }
}
