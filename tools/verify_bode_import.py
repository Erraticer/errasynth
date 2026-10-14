"""Import presets with a Bode in them and check the shifter's controls agree.

`explain_import.py` answers "what did the converter say".  This answers the
question that sits underneath it: did the numbers actually land.  The mapping in
FxpVitalFx2.h bode() is a pile of unit conversions and inferred defaults, and
every one of them can be wrong in a way that produces no note at all - a shift
that should be -100% arriving as +1, a MIX of 0 arriving as 1, a range a
thousand times too wide.  So this reads the Serum parameters back out of the
preset with its own copy of the rules, imports it into a live instance, reads
the twelve frequency_shifter_* controls back, and compares.

The rules are deliberately re-derived here rather than shared with the C++: a
test that calls the code it is testing proves nothing.

    python tools/verify_bode_import.py                 # a spread of presets
    python tools/verify_bode_import.py "Factory/..."   # specific ones
    python tools/verify_bode_import.py --tolerance 0.02

Exit status is 0 only when every control on every preset is inside tolerance.
"""

import argparse
import math
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)

import explain_import as EI          # launch/teardown + preset resolution
import missing_modules as mm         # the .SerumPreset decoder
import errasynth_client as osx
import shoot_ui as S
import erra_procs as ep

# The defaults bode() uses.  Kept as a separate copy on purpose - see the docstring.
DEFAULTS = {
    "kParamWet": 100.0,
    "kParamOutputWidth": 100.0,
    "kParamOutputMix": 0.0,
    "kParamShift": 0.0,
    "kParamRange": 200.0,
    "kParamLevelOut": 0.5,
    "kParamBlur": 0.0,
    "kParamFeedback": 0.0,
    "kParamDelayTime": 0.0,
    "kParamDelayBalance": 0.0,
    "kParamMonoInput": 0.0,
    "kParamSwapAB": 0.0,
    "kParamEnable": 1.0,
}
LEVEL_DB = 24.0

DEFAULT_PRESETS = [
    # A spread of the shapes the mapping has to survive: a plain one, one whose
    # MIX is stored as 0 and is brought in by a modulation, ones whose racks can
    # be modelled so the effect order is checked as well, one with four Bode
    # instances so the single-instance conflict fires, and one whose rack holds
    # a module the effect-order check cannot model (it reports the skip).
    "Factory/Arp/ARP - Aardvark.SerumPreset",
    "Factory/String/STR - Early Memories.SerumPreset",
    "Factory/Bass/Modulated/MDL - Cyber Slug Bass.SerumPreset",
    "Factory/E Piano/EP - FM Piano.SerumPreset",
    "Factory/Hoover/HV - Whomever.SerumPreset",
    "Factory/Bass/Modulated/MDL - Slimy Swaying.SerumPreset",
    "Factory/Bass/Misc/BA - The Path.SerumPreset",
    "Factory/Keyboard/KY - The Magic Keys.SerumPreset",
    "Factory/Drum/DR - Kick Heavy.SerumPreset",
    "Factory/Bass/Reese/BA - Kitchen Sink.SerumPreset",
]


def clamp(v, lo, hi):
    return max(lo, min(hi, v))


def clamp01(v):
    return clamp(v, 0.0, 1.0)


# The effect order is a factorial-number-system code (utils::encodeOrderToFloat)
# over the number of effects Vital has.  Ten of them now, and the code for a
# given chain is completely different at nine - so this decodes it back and
# compares against the chain the Serum rack implies.  A size mismatch would not
# be caught by merely checking the decode produced a permutation, because any
# code decodes to *some* permutation; only the comparison catches it.
VITAL_EFFECTS = ["chorus", "compressor", "delay", "distortion", "eq", "filter_fx",
                 "flanger", "phaser", "reverb", "frequency_shifter"]

S2_TO_VITAL = {
    "FXDistortion": "distortion", "FXFlanger": "flanger", "FXPhaser": "phaser",
    "FXChorus": "chorus", "FXDelay": "delay", "FXComp": "compressor",
    "FXReverb": "reverb", "FXEQ": "eq", "FXFilter": "filter_fx",
    "FXBode": "frequency_shifter",
    # These re-home onto an effect the rack may already have used, so the chain
    # depends on the conflict rules rather than on the rack order alone. Left out
    # of the check rather than modelled wrongly.
    "FXHyperD": None, "FXConv": None, "FXUtils": None,
    "FXSplit": None, "FXSplit3": None, "FXSplitMS": None,
}


def decode_order(code, size):
    """Mirror of utils::decodeFloatToOrder()."""
    order = list(range(size))
    code = int(code)
    for i in range(size):
        remaining = size - i
        index = remaining - 1
        inversions = code % remaining
        code //= remaining
        placement = order[index - inversions]
        for j in range(index - inversions, index):
            order[j] = order[j + 1]
        order[index] = placement
    return order


def expected_chain(path):
    """The chain vitalChainFromRack() should have produced, or None to skip."""
    meta, doc = mm.load(path)
    used = []
    for name, position, params, entry in mm.modules(doc, 0):
        if name not in S2_TO_VITAL:
            return None                       # a module this check cannot model
        vital = S2_TO_VITAL[name]
        if vital is None:
            return None
        values = dict(DEFAULTS, **(params or {}))
        if values["kParamEnable"] <= 0.5:
            continue
        if vital not in used:
            used.append(vital)
    return used + [e for e in VITAL_EFFECTS if e not in used]


def first_bode(path):
    """The Bode instance the converter will use: first enabled one in rack 0."""
    meta, doc = mm.load(path)
    for name, position, params, entry in mm.modules(doc, 0):
        if name != "FXBode":
            continue
        values = dict(DEFAULTS)
        values.update(params)
        if values["kParamEnable"] <= 0.5:
            continue
        return position, values
    return None, None


def expected(values):
    """What bode() should have written, computed from the Serum side alone."""
    shift = clamp(values["kParamShift"] * 0.01, -1.0, 1.0)
    range_hz = clamp(values["kParamRange"], 0.1, 20000.0)
    direction = values["kParamOutputMix"] * 0.01
    width = clamp01(values["kParamOutputWidth"] * 0.01)
    swap = values["kParamSwapAB"] > 0.5
    level_db = (values["kParamLevelOut"] - 0.5) * 2.0 * LEVEL_DB

    return {
        "frequency_shifter_on": 1.0,
        "frequency_shifter_shift": shift,
        "frequency_shifter_range": math.log2(range_hz),
        # DIR owns the 0 .. 1 half of the axis (centre = the pair is opposite,
        # full = the pair is shifted one way) and WIDTH the 0.5 .. 1 half (single
        # channel = the right one is dry, 100 = the mirror image).  See bode().
        "frequency_shifter_width": clamp01((1.0 - abs(direction)) * (0.5 + 0.5 * width)),
        "frequency_shifter_direction": 1.0 if (direction > 0.0) != swap else 0.0,
        "frequency_shifter_mono_input": 1.0 if values["kParamMonoInput"] > 0.5 else 0.0,
        "frequency_shifter_dry_wet": clamp01(values["kParamWet"] * 0.01),
        "frequency_shifter_delay": clamp(values["kParamDelayTime"], 0.0, 2.0),
        "frequency_shifter_feedback": clamp01(values["kParamFeedback"] * 0.01),
        "frequency_shifter_delay_balance": clamp01((values["kParamDelayBalance"] + 100.0) * 0.005),
        "frequency_shifter_blur": clamp01(values["kParamBlur"] * 0.01),
        "frequency_shifter_level": clamp01(10.0 ** (level_db / 20.0)),
    }


def check(client, target, tolerance):
    path = EI.resolve(target)
    name = os.path.basename(target)
    if path is None:
        print("%-42s cannot resolve" % name)
        return 1, 0

    position, values = first_bode(path)
    if values is None:
        print("%-42s no enabled Bode in rack 0" % name)
        return 0, 0

    reply = client.import_preset(path)
    if not reply.get("ok"):
        print("%-42s import failed" % name)
        return 1, 0

    want = expected(values)
    got = client.get_many(list(want.keys()))

    bad = []
    for key in sorted(want):
        w, g = want[key], float(got.get(key, float("nan")))
        if not (abs(w - g) <= tolerance):
            bad.append((key, w, g))

    print("%-42s slot %2d  %s" % (name, position + 1,
                                  "OK" if not bad else "FAIL (%d)" % len(bad)))
    for key, w, g in bad:
        print("      %-34s expected %10.5f  got %10.5f" % (key, w, g))
    if not bad and "--verbose" in sys.argv:
        for key in sorted(want):
            print("      %-34s %10.5f" % (key, want[key]))

    # Modulations aimed at the shifter are the other half of the mapping: 84
    # presets in the library modulate the Bode, and 75 of those modulate its
    # MIX, which is how the effect gets heard at all when the stored MIX is 0.
    mods = [m for m in client.mod_list()
            if str(m.get("destination", "")).startswith("frequency_shifter_")]
    print("%-42s %d modulation(s) aimed at the shifter" % ("", len(mods)))

    want_chain = expected_chain(path)
    if want_chain is None:
        print("%-42s effect order not checked (rack holds a module this "
              "check cannot model)" % "")
    else:
        got_chain = [VITAL_EFFECTS[i]
                     for i in decode_order(client.get("effect_chain_order"), len(VITAL_EFFECTS))]
        if got_chain == want_chain:
            print("%-42s effect order OK (%s first)"
                  % ("", ", ".join(got_chain[:3])))
        else:
            bad.append(("effect_chain_order", 0.0, 0.0))
            print("%-42s effect order MISMATCH" % "")
            print("      want %s" % ", ".join(want_chain))
            print("      got  %s" % ", ".join(got_chain))

    return len(bad), len(want)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("preset", nargs="*", default=None,
                        help="path, or a path relative to a preset library")
    parser.add_argument("--tolerance", type=float, default=0.005,
                        help="absolute tolerance per control (default 0.005, "
                             "i.e. half a percent of full travel)")
    args = parser.parse_args()

    targets = args.preset or DEFAULT_PRESETS

    EI.kill()
    time.sleep(1.0)
    proc, inst = S.launchStandalone()
    print("instance: pid %d port %d controls %s version %s"
          % (inst.pid, inst.port, inst.info.get("controls"), inst.info.get("version")))
    print()

    failures = checks = 0
    try:
        with osx.connect(pid=inst.pid) as client:
            for target in targets:
                f, c = check(client, target, args.tolerance)
                failures += f
                checks += c
                print()
    finally:
        #  By path, not by name - `taskkill /IM` would also take down the
        #  instance running from D:\errasynth (tools/erra_procs.py explains why).
        ep.kill_instances_of(S.EXE)

    print("%d control(s) checked, %d outside tolerance" % (checks, failures))
    print("RESULT: %s" % ("PASS" if failures == 0 else "FAIL"))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
