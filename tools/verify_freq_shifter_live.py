#!/usr/bin/env python3
"""Measure the frequency shifter through the running plugin's control port.

The Python oracle (verify_freq_shifter.py) proves the *difference equations* do
single-sideband shifting.  This proves the thing that actually ships does it: it
drives a live instance, renders offline through the real DSP, and reads the
result back out of the spectrum.

Why the stimulus is a filtered tone
-----------------------------------
The obvious measurement - render a patch, read centroidHz, compare - does not
work on the default patch: five renders of the *same* configuration gave
centroids of 401, 706, 610, 401, 401 Hz.  The render is reproducible in level
(rmsDb is stable to 0.05 dB) but not in spectral shape, so a broadband stimulus
puts far more noise into the estimate than the effect under test contributes.

The fix is to make the stimulus a near-sine, which buys two things:

  * the spectral centroid of a single partial IS that partial's frequency, so
    the readout is the shifted pitch itself rather than a weighted average;
  * a sine has no harmonics, so nothing can alias when the shift pushes content
    past Nyquist - the one effect that would bias a broadband measurement by a
    note-dependent amount.

A 24 dB analog lowpass one semitone below the fundamental leaves the second
harmonic about 26 dB down, i.e. it moves the centroid by well under 1%, while a
raw sawtooth would fold its top octave on any upward shift.

One warm-up render per reading (do not remove this)
---------------------------------------------------
The first analyze() after a parameter change is NOT the steady state.  Measured
with the shifter off, six consecutive renders gave

    note 45:  108.58  110.14  110.14  110.14  110.14  110.14
    note 69:  199.77  440.55  440.55  440.55  440.55  440.55

- identical from the second render on, different only in the first, whose
  zcr is half and whose energy is spread across four bands.  That is a step
  transient (the render starts from wherever the previous parameters left the
  voices), and averaging it in shifts the result by a third of its size once,
  which is exactly how a baseline of 360 Hz appeared for a 440 Hz note.  So:
  throw one render away, then take the median.

Why two notes
-------------
A frequency shifter ADDS a fixed number of Hz to every partial, so the shifted
tone sits at f0 + S for any f0: one absolute delta, whatever the note.  A pitch
shifter MULTIPLIES, so the same knob setting moves a two-octave pair by 4x
different amounts.  Measuring two notes and comparing the deltas therefore
separates the two designs without needing to know anything about the patch.

The downward test uses a small shift on purpose
-----------------------------------------------
-700 Hz on a 110 Hz tone lands at -590 Hz, which a real signal cannot carry: it
folds to +590.  That is correct behaviour, but the delta is then +480, not -700,
so a naive "expect -700" check reports a failure that is not there.  The sign of
the shift is tested with a shift small enough to stay in band (-60 Hz keeps both
notes positive); folding is checked separately and on purpose.

WARNING - this cannot run against current builds (2026-10-06)
-------------------------------------------------------------
`analyze` is gated off in the shipped build: the control server replies
"analysis tools are disabled (they froze the UI; need a worker thread)"
(Source/ControlServer_Analyze.cpp:54) and it does not appear in `help`.  Every
reading below goes through analyze(), so the script dies on its first
measurement.  `readout` is not a workaround - its "driven" is the modulation
result and equals "raw" for a parameter nothing is driving, so it does not
expose the post-ExponentialScale port value either.

What that leaves is source, and it is enough: `frequency_shifter_range` is
declared kExponential, so SynthModule::createMonoModControl inserts
cr::ExponentialScale(min, max, 2.0f) (synth_module.cpp:130-134) whose process()
is pow(2, clamp(v, min, max)) (operators.h:622).  The control port therefore
carries log2(Hz) and the module's kRange port sees Hz - one conversion, not two.
The declared min/max/default say the same: -3.321928 / 14.287712 / 10.0 are
log2 of 0.1 Hz / 20 kHz / 1024 Hz, and `list` reports the unit as " Hz".

Usage
-----
    python tools/verify_freq_shifter_live.py --pid 1234
    python tools/verify_freq_shifter_live.py --port 9766 --shift 700 --down 60
    python tools/verify_freq_shifter_live.py --pid 1234 --repeats 5 --keep-params

The instance must be a build that has the tenth effect; the script says so and
exits rather than silently measuring nothing.  Do not trust `tasklist` to tell
you whether that instance is up - it cannot see ErraSynth.exe under the agent
shell; the only judge is the pid `hello` returns.
"""

from __future__ import annotations

import argparse
import math
import statistics
import sys
import time

try:
    import errasynth_client as osx
except ImportError:
    import os

    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import errasynth_client as osx

# A two-octave pair: 110 Hz and 440 Hz.  A pitch shifter asked for the same
# shift would move these by 4x different amounts, which is the contrast the
# additivity check needs.
NOTES = (45, 69)

OTHER_EFFECTS = ("distortion", "chorus", "flanger", "phaser", "compressor",
                 "eq", "delay", "reverb", "filter_fx")

FILTER_MODEL_ANALOG = 0.0
FILTER_STYLE_24DB = 1.0


def hz_to_range_control(hz: float) -> float:
    """frequency_shifter_range carries log2(Hz).

    The parameter is declared kExponential, so vital's createMonoModControl puts
    an ExponentialScale in front of it: the *stored* value is log2(Hz) and the
    module's input port sees Hz.  The control port reads and writes stored
    values, so the conversion belongs here and not in the DSP.
    """
    return math.log2(hz)


def stimulus(note: int) -> dict:
    """A reproducible, stationary single-partial tone at `note`."""
    values = {fx + "_on": 0.0 for fx in OTHER_EFFECTS}
    values.update({
        "bypass": 0.0, "volume": 1.0,
        "osc_1_on": 1.0, "osc_2_on": 0.0, "osc_3_on": 0.0, "sample_on": 0.0,
        "osc_1_phase": 0.0, "osc_1_random_phase": 0.0, "osc_1_wave_frame": 0.0,
        "osc_1_unison_voices": 1.0, "osc_1_spectral_morph_amount": 0.0,
        "osc_1_level": 1.0, "osc_1_pan": 0.0, "osc_1_transpose": 0.0, "osc_1_tune": 0.0,
        "filter_1_on": 1.0,
        "filter_1_model": FILTER_MODEL_ANALOG,
        "filter_1_style": FILTER_STYLE_24DB,
        # cutoff is in semitones (MIDI note numbers); one semitone below the
        # played note keeps the fundamental and drops the second harmonic far
        # enough that it no longer moves the centroid.
        "filter_1_cutoff": float(note - 1),
        "filter_1_resonance": 0.0,
        "filter_1_mix": 1.0,
        "filter_1_blend": 0.0,
        "filter_2_on": 0.0,
        "env_1_delay": 0.0, "env_1_attack": 0.0, "env_1_hold": 0.0,
        "env_1_decay": 0.0, "env_1_sustain": 1.0, "env_1_release": 0.0,
        "frequency_shifter_on": 0.0,
    })
    return values


def shifter(knob: float, range_hz: float, on: bool = True) -> dict:
    """The plain SSB path: no feedback delay, no blur, wet only.

    A delay would add a comb of its own and blur would smear it; both would add
    structure to the measurement without testing anything the oracle has not
    already covered.
    """
    return {
        "frequency_shifter_range": hz_to_range_control(range_hz),
        "frequency_shifter_shift": knob,
        "frequency_shifter_width": 0.0,
        "frequency_shifter_direction": 0.0,
        "frequency_shifter_mono_input": 0.0,
        "frequency_shifter_delay": 0.0,
        "frequency_shifter_feedback": 0.0,
        "frequency_shifter_delay_balance": 1.0,
        "frequency_shifter_blur": 0.0,
        "frequency_shifter_dry_wet": 1.0,
        "frequency_shifter_level": 1.0,
        "frequency_shifter_on": 1.0 if on else 0.0,
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--pid", type=int, help="instance pid (see tools/errasynth.py instances)")
    parser.add_argument("--port", type=int, help="instance port, if you know it")
    parser.add_argument("--shift", type=float, default=700.0, help="Hz to shift up by (default 700)")
    parser.add_argument("--down", type=float, default=60.0,
                        help="Hz to shift down by; must stay under the low note (default 60)")
    parser.add_argument("--range", type=float, default=1000.0,
                        help="SHIFT RANGE in Hz; the knob is shift/range (default 1000)")
    parser.add_argument("--seconds", type=float, default=2.0, help="render length (default 2)")
    parser.add_argument("--repeats", type=int, default=3, help="settled renders per reading (default 3)")
    parser.add_argument("--tolerance", type=float, default=0.03,
                        help="allowed error as a fraction of the requested shift (default 0.03)")
    parser.add_argument("--keep-params", action="store_true",
                        help="leave the shifter on when finished")
    args = parser.parse_args()

    client = osx.connect(pid=args.pid, port=args.port)

    info = client.hello()
    names = {c["name"] for c in client.schema()}
    print("instance pid %s  port %s  controls %d  version %s"
          % (info.get("pid"), info.get("port"), info.get("controls"), info.get("version")))
    if "frequency_shifter_on" not in names:
        print("FAIL: this build has no frequency_shifter_on - it is not the build with the "
              "tenth effect, so there is nothing to measure.")
        return 2
    if "frequency_shifter_range" not in names:
        print("FAIL: frequency_shifter_on exists but frequency_shifter_range does not; the "
              "parameter table is inconsistent.")
        return 2

    def reading(note: int):
        """Median of the settled renders, after discarding the first one."""
        client.analyze(seconds=args.seconds, note=note)      # warm-up, see the module docstring
        vals = [float(client.analyze(seconds=args.seconds, note=note)["centroidHz"])
                for _ in range(args.repeats)]
        return statistics.median(vals), max(vals) - min(vals), vals

    def measure(note: int, params: dict):
        client.set_many(stimulus(note))
        client.set_many(params)
        time.sleep(0.05)
        return reading(note)

    # ---- stimulus, then baseline ----------------------------------------
    print("\nstimulus: osc 1 only, frame 0, 24 dB analog LP one semitone under the note")
    base = {}
    for note in NOTES:
        mean, spread, vals = measure(note, shifter(0.0, args.range, on=False))
        base[note] = mean
        print("  note %3d  shifter off  centroid %8.1f Hz  (runs %s, spread %.2f)"
              % (note, mean, " ".join("%.1f" % v for v in vals), spread))

    ok = True
    delta_tol = args.tolerance * args.shift

    # ---- upward, at both notes -------------------------------------------
    knob = args.shift / args.range
    print("\nshift requested: %+g Hz  (knob %.4f x range %g Hz)" % (args.shift, knob, args.range))
    print("  note   centroid     delta      want       err    spread")
    deltas = []
    for note in NOTES:
        mean, spread, vals = measure(note, shifter(knob, args.range))
        delta = mean - base[note]
        err = delta - args.shift
        deltas.append(delta)
        print("  %4d  %9.1f  %+8.1f  %+8.1f  %+8.1f  %7.2f"
              % (note, mean, delta, args.shift, err, spread))
        if abs(err) > delta_tol:
            ok = False

    # The two notes must land on the SAME absolute delta.  A pitch shifter
    # fails this; it is reported separately because it is the check that
    # distinguishes the two designs rather than a check on accuracy.
    note_spread = abs(deltas[0] - deltas[1])
    additive = note_spread <= delta_tol
    print("\n  delta spread between the two notes: %.1f Hz  (%s)"
          % (note_spread, "additive" if additive else "NOT additive"))
    if not additive:
        print("    a pitch shifter maps f -> f*r, so this pair would differ by 4x")
    if not additive:
        ok = False

    # ---- downward, small enough to stay in band --------------------------
    print("\nshift requested: %+g Hz (downward; the request is small enough that a %g Hz\n"
          "note stays above 0 Hz, so the delta is the shift itself)"
          % (-args.down, 440.0))
    down_knob = -args.down / args.range
    down_tol = args.tolerance * args.down
    down_deltas = []
    print("  note   centroid     delta      want       err    spread")
    for note in NOTES:
        mean, spread, vals = measure(note, shifter(down_knob, args.range))
        delta = mean - base[note]
        err = delta + args.down
        down_deltas.append(delta)
        print("  %4d  %9.1f  %+8.1f  %+8.1f  %+8.1f  %7.2f"
              % (note, mean, delta, -args.down, err, spread))
        if abs(err) > down_tol:
            ok = False

    down_spread = abs(down_deltas[0] - down_deltas[1])
    down_additive = down_spread <= down_tol
    print("\n  delta spread between the two notes: %.1f Hz  (%s)"
          % (down_spread, "additive" if down_additive else "NOT additive"))
    if not down_additive:
        ok = False

    # ---- folding, on purpose ---------------------------------------------
    # 110 - 700 = -590, which no real signal can carry, so it folds to +590.
    # This is the case that used to look like a sign bug.
    fold_target = abs(base[NOTES[0]] + -args.shift)
    mean, spread, vals = measure(NOTES[0], shifter(-knob, args.range))
    fold_err = mean - fold_target
    fold_ok = abs(fold_err) <= delta_tol
    print("\nfold check: note %d with %+g Hz -> %g - %g = %+g Hz, folds to %g Hz"
          % (NOTES[0], -args.shift, base[NOTES[0]], args.shift,
             base[NOTES[0]] - args.shift, fold_target))
    print("  centroid %8.1f Hz   err %+8.1f   %s"
          % (mean, fold_err, "ok" if fold_ok else "MISMATCH"))
    if not fold_ok:
        ok = False

    if not args.keep_params:
        client.set("frequency_shifter_on", 0.0)

    passed = ok
    print("\nRESULT: %s" % ("PASS" if passed else "FAIL"))
    return 0 if passed else 1


if __name__ == "__main__":
    sys.exit(main())
