#!/usr/bin/env python3
"""What does the Serum 2 library actually use that we cannot render?

Reads the .SerumPreset files straight off disk (XferJson -> zstd -> CBOR, no
plugin), so it measures the LIBRARY, not our converter's opinion of it.  The
plugin-side walk - the one that drives a standalone through the control port and
reads back the notes - says what our conversion loses per preset; this says how
much of the library that gap sits on top of.

A module counts as *used* when its `plainParams` is a non-empty object: Serum
writes only the parameters that differ from the module's default, so a module
with nothing to say is a module at its default.  Where a count rests on that
assumption it is printed alongside the total, so it can be checked rather than
believed.

An oscillator's engine is the one exception: it is not read off the sub-blocks
but off `kParamType` in the oscillator's own `plainParams` (absent = the default,
which is the wavetable engine).  See `tools/verify_serum2_osc_engine.py` for why
the sub-blocks are not a reliable answer.

    python tools/serum2_corpus_stats.py
"""

from __future__ import annotations

import collections
import glob
import os
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, "tools"))
import missing_modules as mm                                          # noqa: E402

ENGINE_LABELS = {"kOsc_MultiSample": "multisample", "kOsc_Sample": "sample",
                 "kOsc_Spectral": "spectral", "kOsc_Granular": "granular"}

# Slots and modules Serum 2 has and Vital's engine does not.  The last column is what
# the converter does with it, because "the library uses it" and "we lose it" are not
# the same claim - VoiceFilter 2 lands on filter_2_*, and the sub/noise oscillators are
# borrowed rather than ignored.
SLOT_MODULES = {
    "Macro4": ("Macro 5", "no home: Vital has 4 macros"),
    "Macro5": ("Macro 6", "no home: Vital has 4 macros"),
    "Macro6": ("Macro 7", "no home: Vital has 4 macros"),
    "Macro7": ("Macro 8", "no home: Vital has 4 macros"),
    "LFO8": ("LFO 9", "no home: Vital has 8 LFOs"),
    "LFO9": ("LFO 10", "no home: Vital has 8 LFOs"),
    "Arp0": ("arpeggiator (Arp0)", "no module at all"),
    "VoiceFilter1": ("VoiceFilter 2", "mapped to filter_2_*"),
    "Oscillator3": ("oscillator 4 (Oscillator3)", "noise/sample: folded into sample_on"),
    "Oscillator4": ("oscillator 5 (Oscillator4)", "sub: dropped when osc 3 is taken"),
}


def pp_of(patch, name):
    """Module `name` in use, and its non-default parameters."""
    m = patch.get(name)
    if not isinstance(m, dict):
        return None
    pp = m.get("plainParams")
    return pp if isinstance(pp, dict) else None


def pp_nonempty(patch, name):
    pp = pp_of(patch, name)
    return bool(pp)


def engine_of(patch, osc_index):
    """The engine an enabled oscillator slot runs, or None when the slot is off.

    "Enabled" follows the converter: `kParamEnable`, defaulting to on for the first
    slot only.
    """
    m = patch.get("Oscillator%d" % osc_index)
    if not isinstance(m, dict):
        return None
    pp = m.get("plainParams")
    pp = pp if isinstance(pp, dict) else {}
    enable = pp.get("kParamEnable")
    on = (enable if isinstance(enable, bool)
          else (float(enable) > 0.5 if isinstance(enable, (int, float)) else osc_index == 0))
    if not on:
        return None
    kind = pp.get("kParamType")
    if not isinstance(kind, str):
        return "wavetable"
    return ENGINE_LABELS.get(kind, kind)


def fx_types(patch, rack):
    root = patch.get("FXRack%d" % rack)
    if not isinstance(root, dict):
        return []
    fx = root.get("FX")
    if not isinstance(fx, list):
        return []
    out = []
    for entry in fx:
        if not isinstance(entry, dict):
            continue
        for key, body in entry.items():
            if key.startswith("FX") and isinstance(body, dict):
                out.append(key)
                break
    return out


def main():
    files = sorted(glob.glob(os.path.join(mm.PRESET_DIR, "**", "*.SerumPreset"),
                             recursive=True))
    print("%d presets under %s\n" % (len(files), mm.PRESET_DIR))

    eng = collections.defaultdict(collections.Counter)      # slot -> engine -> presets
    eng_any = collections.Counter()
    used = collections.Counter()
    fx = collections.Counter()                              # module type -> instances
    fx_presets = collections.Counter()
    warp2 = 0
    modslots = collections.Counter()
    routing = collections.Counter()
    failed = []
    n = 0

    for path in files:
        try:
            _, patch = mm.load(path)
        except Exception as e:                              # noqa: BLE001
            failed.append((os.path.basename(path), str(e)))
            continue
        n += 1

        nonwt = []
        for i in (0, 1, 2):
            e = engine_of(patch, i)
            if e is None:
                continue                             # slot off: it renders nothing
            eng[i][e] += 1
            if e != "wavetable":
                nonwt.append(e)
        if nonwt:
            eng_any[",".join(sorted(set(nonwt)))] += 1

        for name, (label, _) in SLOT_MODULES.items():
            if pp_nonempty(patch, name):
                used[label] += 1

        for i in (0, 1, 2):
            pp = pp_of(patch, "Oscillator%d" % i)
            if pp is None:
                continue
            w = patch["Oscillator%d" % i].get("WTOsc%d" % i)
            wp = w.get("plainParams") if isinstance(w, dict) else None
            if isinstance(wp, dict) and any(k.endswith("Warp2") for k in wp):
                warp2 += 1
                break

        n_slots = sum(1 for i in range(64) if pp_nonempty(patch, "ModSlot%d" % i))
        modslots[n_slots] += 1
        routing[sum(1 for i in range(8) if pp_nonempty(patch, "RoutingSlot%d" % i))] += 1

        here = set()
        for rack in (0, 1, 2):
            for t in fx_types(patch, rack):
                fx[t] += 1
                here.add(t)
        for t in here:
            fx_presets[t] += 1

    print("== oscillator engines, by slot (enabled slots) ==")
    for i in sorted(eng):
        tot = sum(eng[i].values())
        parts = ", ".join("%s %d (%.0f%%)" % (k, v, 100.0 * v / tot)
                          for k, v in eng[i].most_common())
        print("  oscillator %d: %d -> %s" % (i + 1, tot, parts))
    print("\n== presets using any non-wavetable engine: %d / %d ==" % (sum(eng_any.values()), n))
    for k, v in eng_any.most_common():
        print("  %-40s %d" % (k, v))

    print("\n== slots and modules Vital's engine has no room for "
          "(presets, plainParams non-empty) ==")
    status = {label: note for _, (label, note) in SLOT_MODULES.items()}
    for label, v in used.most_common():
        print("  %-28s %4d  (%.0f%%)  %s"
              % (label, v, 100.0 * v / max(n, 1), status.get(label, "")))
    print("  %-28s %4d  %s" % ("oscillator with a Warp2 key", warp2,
                               "Vital has one warp slot per oscillator"))

    print("\n== modulation slots per preset ==")
    for k in sorted(modslots)[:20]:
        print("  %d slots: %d presets" % (k, modslots[k]))
    tot_slots = sum(k * v for k, v in modslots.items())
    print("  total slots across library: %d (mean %.1f/preset)" % (tot_slots, tot_slots / max(n, 1)))

    print("\n== FX routes (RoutingSlot = FX bus) per preset ==")
    for k in sorted(routing):
        print("  %d routes: %d presets" % (k, routing[k]))

    print("\n== FX module types in the library (presets that instantiate one) ==")
    for t, v in fx_presets.most_common():
        mark = ("supported" if t in mm.SUPPORTED
                else ("flattened" if t in mm.FLATTENED else "DROPPED"))
        print("  %-16s %4d presets  %4d instances  %s" % (t, v, fx[t], mark))

    if failed:
        print("\n== failed to read (%d) ==" % len(failed))
        for name, why in failed[:20]:
            print("  %s: %s" % (name, why))


if __name__ == "__main__":
    main()
