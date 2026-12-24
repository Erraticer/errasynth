#!/usr/bin/env python3
"""How many presets each candidate work package would touch.

Read-only, offline (same reader as tools/serum2_corpus_stats.py).  The point is
to rank work by the number of presets it changes rather than by how interesting
it looks: a package that touches 19 presets should not be scheduled ahead of one
that touches 613.

    python tools/serum2_packages.py
"""
from __future__ import annotations

import collections
import glob
import os
import re
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, "tools"))
from serum2_coverage import destination_kind
import missing_modules as mm                                          # noqa: E402

HDR = open(os.path.join(REPO, "Source", "SerumTables.h"), encoding="utf-8").read()


def block(start):
    i = HDR.index(start)
    return HDR[i:HDR.index("\n    };", i)]


WARP = {m.group(1) for m in re.finditer(r'\{\s*"([^"]+)",\s*\d+,\s*\d\s*\}', block("kS2Warps[]"))}
FILTER = {m.group(1) for m in re.finditer(
    r'\{\s*"([^"]+)",.*?"(?:exact|approximation|character|unsupported)",\s*"', block("kS2FilterTargets[]"), re.S)}
UNSUP_FILTER = {m.group(1) for m in re.finditer(
    r'\{\s*"([^"]+)",.*?"unsupported",\s*"', block("kS2FilterTargets[]"), re.S)}


def pps(patch, name):
    m = patch.get(name)
    if not isinstance(m, dict):
        return {}
    pp = m.get("plainParams")
    return pp if isinstance(pp, dict) else {}


def main():
    files = sorted(glob.glob(os.path.join(mm.PRESET_DIR, "**", "*.SerumPreset"), recursive=True))
    hits = collections.defaultdict(set)
    n = 0
    for f in files:
        try:
            _, p = mm.load(f)
        except Exception:                                     # noqa: BLE001
            continue
        n += 1

        # A. modulation from macros 5-8 / LFOs 9-10, non-zero amount only
        for i in range(64):
            s = p.get("ModSlot%d" % i)
            if not isinstance(s, dict):
                continue
            src = s.get("source")
            if not (isinstance(src, list) and src and isinstance(src[0], int)):
                continue
            a = pps(p, "ModSlot%d" % i).get("kParamAmount", 0)
            a = a if isinstance(a, (int, float)) else 0
            if abs(a) < 1e-6:
                continue
            if src[0] in (29, 30, 31, 32):
                hits["A macros 5-8"].add(f)
            elif src[0] in (14, 15):
                hits["B LFO 9-10"].add(f)
            # C. unmapped destination
            mt, pn = s.get("destModuleTypeString"), s.get("destModuleParamName")
            if isinstance(mt, str) and isinstance(pn, str) and destination_kind(mt, pn) == "not in static tables":
                hits["C unmapped mod dest"].add(f)

        # D/E. Active WT oscillators only. Warp 2 can replace an unavailable warp 1.
        for i in (0, 1, 2):
            m = p.get("Oscillator%d" % i)
            w = m.get("WTOsc%d" % i) if isinstance(m, dict) else None
            wp = w.get("plainParams") if isinstance(w, dict) else None
            if not isinstance(wp, dict):
                continue
            op = pps(p, "Oscillator%d" % i)
            if not op.get("kParamEnable", i == 0) or op.get("kParamType", "kOsc_Wavetable") != "kOsc_Wavetable":
                continue
            w1, w2 = wp.get("kParamWarpMenu"), wp.get("kParamWarpMenu2")
            if any(w and w not in WARP for w in (w1, w2)):
                hits["D warp mode unmapped"].add(f)
            if w1 in WARP and w2:
                hits["E second warp dropped"].add(f)

        # F. oscillator on an engine we do not have
        for i in (0, 1, 2):
            kind = pps(p, "Oscillator%d" % i).get("kParamType")
            if isinstance(kind, str) and kind != "kOsc_Wavetable" and kind != "kOsc_Sample":
                hits["F non-wavetable engine"].add(f)

        # G. filter with no counterpart / placeholder
        for i in (0, 1):
            pp = pps(p, "VoiceFilter%d" % i)
            on = pp.get("kParamEnable")
            if not (on is True or on == 1):
                continue
            t = pp.get("kParamType") or "MgL12"
            if t in UNSUP_FILTER or t not in FILTER:
                hits["G filter unsupported"].add(f)

        # H. FX racks beyond the main one, or a split that gets flattened
        for rack in (1, 2):
            root = p.get("FXRack%d" % rack)
            if isinstance(root, dict) and root.get("FX"):
                hits["H FX bus dropped"].add(f)
        for rack in (0, 1, 2):
            root = p.get("FXRack%d" % rack)
            fx = root.get("FX") if isinstance(root, dict) else None
            if not isinstance(fx, list):
                continue
            for e in fx:
                if not isinstance(e, dict):
                    continue
                for k in e:
                    if k in ("FXSplit", "FXSplit3", "FXSplitMS", "FXSplitL"):
                        hits["I FX split flattened"].add(f)

        # J. arpeggiator
        if pps(p, "Arp0"):
            hits["J arpeggiator"].add(f)

        # K. sub oscillator / noise oscillator with no free slot
        if pps(p, "Oscillator4"):
            hits["K sub osc"].add(f)

    print("%d presets\n" % n)
    print("%-26s %5s %6s" % ("package", "presets", "share"))
    for k in sorted(hits):
        print("%-26s %5d %5.0f%%" % (k, len(hits[k]), 100.0 * len(hits[k]) / n))

    print("\n-- overlap of the four biggest --")
    big = sorted(hits, key=lambda k: -len(hits[k]))[:4]
    for a in big:
        for b in big:
            if a < b:
                print("  %-26s & %-26s %d" % (a, b, len(hits[a] & hits[b])))

    def union(names):
        s = set()
        for x in names:
            s |= hits[x]
        return len(s)

    print("\n-- unions --")
    print("  A+B+C (modulation)            %d" % union([k for k in hits if k[0] in "ABC"]))
    print("  D+E (warp)                    %d" % union([k for k in hits if k[0] in "DE"]))
    print("  F (engines)                   %d" % union(["F non-wavetable engine"]))
    print("  H+I (FX routing)              %d" % union([k for k in hits if k[0] in "HI"]))
    print("  A..K (anything at all)        %d" % union(list(hits)))


if __name__ == "__main__":
    main()
