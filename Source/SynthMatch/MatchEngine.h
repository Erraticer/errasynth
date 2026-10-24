//  The whole Syntheon sample -> preset chain, in one call.
//
//      audio (mono 16 kHz)
//        -> CREPE pitch, 400 frames                       PitchTrack.cpp
//        -> onsets + monotonize that curve                OnsetTrack.cpp
//        -> cut one period, resample to 2048              WavetablePick.cpp
//        -> A-weighted loudness, 400 frames               Loudness.cpp
//        -> ADSR head                                     wtsv2_tail.onnx
//
//  Nothing here decides what a preset *looks* like; it produces the four numbers
//  a preset needs (a wavetable and attack/decay/sustain) and leaves the template
//  to the caller.
#pragma once

#include <string>
#include <vector>

namespace ossm
{

/** Syntheon analyses exactly four seconds at 16 kHz. */
constexpr int kAnalysisRate   = 16000;
constexpr int kAnalysisLength = kAnalysisRate * 4;
constexpr int kWavetableSize  = 2048;

struct MatchResult
{
    bool ok = false;
    std::string error;

    /** 2048 samples in [-1, 1]. */
    std::vector<float> wavetable;

    /** Seconds, and a 0..1 level - the units a .vital env expects. */
    double attackSec = 0.0;
    double decaySec  = 0.0;
    double sustain   = 0.0;

    /** The single wavetable's oscillator level. 1.0 for a one-table model. */
    double attention = 1.0;

    // ---- what the cut decided, for the readout ----------------------------
    double tablePitchHz  = 0.0;
    int    periodSamples = 0;
    int    startSample   = 0;
    bool   stableRunFound = false;
    bool   tableSilent    = false;

    // ---- diagnostics -----------------------------------------------------
    int sampleCount = 0;
    int crepeFrames = 0;
    /** Samples skipped by the leading-silence trim, 0 when nothing was cut. */
    int trimmedSamples = 0;
    std::vector<int>   onsets;
    std::vector<float> pitch400;        // monotonised
    std::vector<float> loudnessDb;      // 400 values
};

/**
    Knobs that are *not* part of Syntheon's algorithms.

    The trim is a repair, not a port.  Upstream hands the raw recording straight
    to CREPE, and any material with more than ~60 ms of leading silence produces a
    pitch curve of all zeros, which makes `int(1/pitch*16000)` raise
    OverflowError in numpy - measured, not assumed: every padded pluck16 and
    abstract_comb case in probe_trim_fix.py crashed that way.  Starting the
    analysis on the first audible window fixes it without touching a single stage:
    pluck16 then lands within 5.8e-5 of its un-padded table.
*/
struct MatchOptions
{
    /**
        Off by default, and that is the point.

        The trim is a repair, not a port.  Upstream hands the raw recording
        straight to CREPE, and any material with more than ~60 ms of leading
        silence produces a pitch curve of all zeros, which makes
        `int(1/pitch*16000)` raise OverflowError in numpy - measured, not
        assumed: every padded pluck16 and abstract_comb case in probe_trim_fix.py
        crashed that way.

        But it also moves the window: the pitch grid, the loudness frames and
        the cut point are all indexed from the trimmed start, so a trimmed run
        is not comparable with the native one by construction.  With the cut
        point restored to upstream's form (WavetablePick.cpp), trimming and
        alignment are mutually exclusive - pick one.

        Alignment won.  Leading silence is to be handled in front of the engine
        (on the audio buffer) rather than inside it, which keeps this whole file
        the same chain upstream runs.  See docs/PRESET_ALIGNMENT_PLAN.md W1.
    */
    bool   trimLeadingSilence = false;

    /** A 64-sample window counts as silence below this fraction of the peak. */
    double trimRelative = 1e-3;

    int    trimWindow = 64;

    /**
        The offset is snapped down to a multiple of this.

        A trim of any size used to shift every analysis frame centre by the same
        fraction of a frame, and CREPE's Viterbi path is sensitive to it:
        abstract_spark carries 96 samples of lead-in, and trimming those moved
        the table 3.3 Hz (1965.65 against upstream's 1968.92) and lost an onset
        (19 against 20) - nothing was wrong with the chain, the frames had simply
        moved.  Snapped to the hop, a trim shorter than one hop is a no-op and
        the padded cases reproduce upstream exactly, while real lead-in silence
        is still cut.  160 is CREPE's hop.
    */
    int    trimHop = 160;
};

/**
    Runs the chain on mono 16 kHz samples.

    Input longer than four seconds is truncated, shorter input is zero-padded -
    the same window preprocess(signal_length=sr*4) takes.  Returns false with
    `error` set when a stage cannot run; a *silent* recording is one of those
    cases, because no period can be cut from it.
*/
bool runMatch (const float* mono16k, int numSamples, MatchResult& out);

/** Overload with the non-port knobs exposed. */
bool runMatch (const float* mono16k, int numSamples,
               const MatchOptions& options, MatchResult& out);

} // namespace ossm
