#!/usr/bin/env python3
"""Does the plugin's oscillator-engine note match the engine the file says?

Serum 2 records an oscillator slot's engine in the oscillator's own `plainParams`
under `kParamType` - `kOsc_MultiSample`, `kOsc_Sample`, `kOsc_Spectral`,
`kOsc_Granular`.  There is no wavetable value: `plainParams` holds only what
differs from the default, and an oscillator slot's default engine is the
wavetable one, so the key is simply absent on a wavetable slot.

`Source/Serum2Importer.h`'s `oscType()` reads that key, and
`Source/Serum2Converter.h` turns every engine except wavetable and sample into one
note on the import report:

    unsupported: oscillator N uses Serum 2's <engine> engine; converted as a
    wavetable oscillator only

This compares the two.  The expected side is derived from the preset files alone;
the actual side comes from a live plugin.  So it catches both directions:

  * an engine we do not render going unreported (the note that never appears), and
  * a note naming an engine the slot does not run.

    # what the library should report - offline, no plugin, seconds
    python tools/verify_serum2_osc_engine.py

    # ... and what the plugin actually reported, from a scan's preset CSV
    python tools/verify_serum2_osc_engine.py --notes reports/serum2_presets.csv

Exit status is 1 when anything disagrees, so it works as a regression test.

History, for when the numbers look arbitrary: `oscType()` used to answer "which
engine sub-block (`WTOscN`, `MultiSampleOscN`, ...) carries a non-empty
`plainParams`?".  The sub-blocks keep the parameters of engines the slot has been
switched away from, and wavetable is the one tested first, so a leftover `WTOscN`
parameter pinned the answer to wavetable.  Against the factory library that rule
disagreed with the file on 155 of 1559 enabled slots (9.9%): 57 slots that really
run another engine were called wavetable and drew no note at all, 19 were named
as an engine they do not run, 8 more were named wrongly.
"""

from __future__ import annotations

import argparse
import collections
import csv
import glob
import os
import re
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, "tools"))
import missing_modules as mm                                          # noqa: E402

# Engines the converter deliberately does not warn about, because it renders them
# as a wavetable oscillator either way and considers that close enough.
QUIET = (None, "kOsc_Wavetable", "kOsc_Sample")

# The sentence Serum2Converter.h writes, as the report hands it back.
NOTE = re.compile(r"^unsupported:\s*oscillator\s+(\d+)\s+uses Serum 2's\s+(\S+)\s+engine")


def label(kind):
    """`kOsc_MultiSample` -> `multisample`, the way the note spells it."""
    return kind[5:] if kind.startswith("kOsc_") else kind


def truth(patch, src):
    """The engine slot `src` runs, per the file.  None when the slot is not there."""
    m = patch.get("Oscillator%d" % src)
    if not isinstance(m, dict):
        return None
    pp = m.get("plainParams")
    pp = pp if isinstance(pp, dict) else {}
    enable = pp.get("kParamEnable")
    on = (enable if isinstance(enable, bool)
          else (float(enable) > 0.5 if isinstance(enable, (int, float)) else src == 0))
    if not on:
        return None
    kind = pp.get("kParamType")
    return kind if isinstance(kind, str) else "kOsc_Wavetable"


def expected():
    """rel path -> {slot (1-based): engine label}, for slots that ought to be reported."""
    out = {}
    engines = collections.Counter()
    files = sorted(glob.glob(os.path.join(mm.PRESET_DIR, "**", "*.SerumPreset"),
                             recursive=True))
    for path in files:
        try:
            _, patch = mm.load(path)
        except Exception:                                             # noqa: BLE001
            continue
        rel = os.path.relpath(path, mm.PRESET_DIR).replace(os.sep, "/")
        want = {}
        for src in (0, 1, 2):
            kind = truth(patch, src)
            if kind is None:
                continue
            engines[kind] += 1
            if kind not in QUIET:
                want[src + 1] = label(kind)
        out[rel] = want
    return out, engines


def actual(csv_path):
    """rel path -> {slot: engine label}, from the notes column of a scan CSV."""
    out = {}
    with open(csv_path, newline="", encoding="utf-8") as fh:
        for row in csv.DictReader(fh):
            rel = (row.get("preset") or "").replace("\\", "/")
            if not rel:
                continue
            got = {}
            for note in (row.get("detail") or "").split(" | "):
                m = NOTE.match(note.strip())
                if m:
                    # builds before this tool existed wrote the raw `kOsc_MultiSample`;
                    # label() accepts either spelling.
                    got[int(m.group(1))] = label(m.group(2))
            out[rel] = got
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--notes", metavar="CSV",
                    help="a scan's per-preset CSV (columns preset, ..., detail); "
                         "diff the plugin's own notes against the files")
    ap.add_argument("--show", type=int, default=10,
                    help="how many disagreements to list per kind (default 10)")
    args = ap.parse_args()

    want, engines = expected()
    slots = sum(engines.values())
    print("%d presets, %d enabled oscillator slots" % (len(want), slots))
    print("engines in the library: " +
          ", ".join("%s %d" % (label(k), v) for k, v in engines.most_common()))
    print("of those, %d slots should carry a note (the rest are wavetable or sample)"
          % sum(len(v) for v in want.values()))

    if not args.notes:
        print("\nexpected notes per preset (first 10 with any):")
        shown = 0
        for rel, got in sorted(want.items()):
            if not got:
                continue
            print("   %-58s osc%s %s" % (rel,
                  ",".join(str(k) for k in sorted(got)),
                  ", ".join(got[k] for k in sorted(got))))
            shown += 1
            if shown >= args.show:
                break
        return 0

    got = actual(args.notes)
    covered = sorted(set(want) & set(got))
    print("\ncompared against %s: %d presets in common (of %d in the CSV)"
          % (args.notes, len(covered), len(got)))

    missing, extra, wrong = [], [], []
    for rel in covered:
        w, g = want[rel], got[rel]
        for slot, name in sorted(w.items()):
            if slot not in g:
                missing.append((rel, slot, name))
            elif g[slot] != name:
                wrong.append((rel, slot, name, g[slot]))
        for slot, name in sorted(g.items()):
            if slot not in w:
                extra.append((rel, slot, name))

    def dump(title, rows, fmt):
        if not rows:
            return
        print("\n%s: %d" % (title, len(rows)))
        for r in rows[:args.show]:
            print("   " + fmt % r)

    dump("MISSING (the file says another engine, the plugin said nothing)",
         missing, "%-58s osc%d should say %s")
    dump("WRONG ENGINE NAME", wrong,
         "%-58s osc%d is %s, plugin said %s")
    dump("SPURIOUS (the plugin warned, the file sees nothing to warn about)",
         extra, "%-58s osc%d said %s")

    bad = len(missing) + len(wrong) + len(extra)
    print("\n%d disagreement(s) across %d presets" % (bad, len(covered)))
    if len(got) > len(covered):
        print("note: %d CSV rows had no matching preset file" % (len(got) - len(covered)))
    if len(want) > len(covered):
        print("note: %d presets were not in the CSV (the scan did not finish them)"
              % (len(want) - len(covered)))
    return 1 if bad else 0


if __name__ == "__main__":
    raise SystemExit(main())
