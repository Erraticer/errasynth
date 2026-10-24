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
//
//  ---------------------------------------------------------------------------
//  Two callers, one engine.  `MatchOptions` defaults to *reproducing upstream*,
//  bugs included, because that is the only way the output can be compared with
//  the native engine's sample for sample - and the alignment gate
//  (tools/check_alignment.py) is built on exactly that comparison.  The MATCH
//  page turns three knobs on for a person, and each one is a repair of something
//  measured to be broken upstream:
//
//      trimLeadingSilence     a recording with room tone in front of the note is
//                             an ordinary recording, not a broken one
//      extendToWindowLength   two seconds of audio are not four seconds of audio
//      cutAtAbsoluteMinimum   upstream's cut point is dragged back to the top of
//                             the file; the file no longer starts on the note
//
//  Turning them on is what makes the page usable, and it is why the output no
//  longer matches the native `.vital` - measured, not assumed.  Both answers are
//  kept because they answer different questions; tools/check_duration_invariance.py
//  covers the product one.
//
//  The fourth thing that was broken is not a knob: a cut that lands on silence
//  used to install 2048 zeros and report success.  That is now a failure, because
//  there is no version of "here is your preset" that is worth shipping a silent
//  table for.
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
    /**
        Samples the tail loop added to fill the four-second window, 0 when the
        recording already filled it.  A non-zero value means attack/decay/sustain
        describe the recording *plus* a synthesised hold, so it is the number to
        read when the envelope looks unrelated to the material.
    */
    int extendedSamples = 0;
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

    /**
        Fill the four-second window by looping the recording's tail instead of
        padding it with silence.

        Off by default for the same reason the trim is: zero-padding *is* what
        upstream does, so leaving it off is what keeps this chain comparable with
        the native engine.

        What it fixes.  The ADSR head reads four seconds of A-weighted loudness
        whatever it is given, so a two-second recording arrives as two seconds of
        signal followed by two seconds of digital silence - and the head reports
        the decay it sees.  Measured on the real engine with one steady 220 Hz
        sine at 2, 3 and 4 seconds: sustain 0.00041 / 0.00047 / 0.50857, decay
        73 / 269 / 283 ms.  The same waveform, only the length changed, and the
        envelope differs by three orders of magnitude.  Every reference material
        in _ws/scratch is exactly 2.000 s, so the whole golden set sits in the
        broken corner of that curve.

        Why the tail and not the whole recording.  A decaying pluck loops to a
        quiet tail and keeps a low sustain, which is right; a steady pad loops to
        a steady tail and keeps a high one, which is also right.  Looping the
        whole file instead would re-trigger the loudest part every time round and
        push both towards the same answer.

        The loop's wrap point is ramped over 5 ms from the last real sample, so
        the seam does not put a broadband click into the loudness STFT.
    */
    bool   extendToWindowLength = false;

    /** Longest stretch of the tail that gets looped, in samples (0.5 s). */
    int    extendTailSamples = 8000;

    /** Ramp at each loop seam, in samples (5 ms at 16 kHz). */
    int    extendFadeSamples = 80;

    /**
        Cut the period at the minimum's real position instead of upstream's.

        Upstream computes `relMin = argmin(y[offset : offset+1600])` and then
        slices `y[relMin : relMin+period]` - a window-relative index used as an
        absolute one (model.py:98). Whenever `offset` is not zero the cut is
        therefore dragged back towards the top of the file, away from the region
        the minimum was actually found in.

        On the three reference materials `offset` is small and the first 1600
        samples already hold the note, so the drift lands somewhere harmless and
        the tables match the native ones to 3e-8. Off by default keeps that.

        It stops being harmless the moment the lead-in is trimmed. Measured, a
        2.06 s pluck16 with 960 samples of lead-in: the trim leaves the window
        starting 800 samples in, the cut is dragged back to the top, and the
        period it slices is digital silence - 2048 zeros installed as a
        "success". With the offset added back the cut lands on the minimum the
        search actually found, which is what the wavetable was always meant to
        be.

        Turning it on moves every table by roughly its search offset, so the
        output no longer matches the native `.vital` sample for sample (measured
        0.072 on the reference set). That is the whole reason it is a separate
        knob from the trim: the alignment gate needs one answer, a person needs
        the other. See docs/PRESET_ALIGNMENT_PLAN.md W1.
    */
    bool   cutAtAbsoluteMinimum = false;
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
