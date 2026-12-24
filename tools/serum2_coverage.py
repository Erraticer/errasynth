#!/usr/bin/env python3
"""Mapping coverage of the Serum 2 converter, measured off the library on disk.

Read-only.  For each thing the converter has to translate -- filter type, warp
menu, modulation source, modulation destination -- this counts how many presets
use each value and what the C++ tables in Source/SerumTables.h will do with it.
Static coverage is not an import success rate. A conditional destination
requires a matching oscillator slot or an available FX band at import time.

    python tools/serum2_coverage.py
"""
from __future__ import annotations

import collections
import glob
import os
import re
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, "tools"))
import missing_modules as mm                                          # noqa: E402

HDR = open(os.path.join(REPO, "Source", "SerumTables.h"), encoding="utf-8").read()


def block(start):
    i = HDR.index(start)
    return HDR[i:HDR.index("\n    };", i)]


# ---- filter types: name -> fidelity -----------------------------------------
FILTER = {}
for m in re.finditer(r'\{\s*"([^"]+)",.*?"(exact|approximation|character|unsupported)",\s*"',
                     block("kS2FilterTargets[]"), re.S):
    FILTER[m.group(1)] = m.group(2)

# ---- warp menus: name -> exact? ---------------------------------------------
WARP = {}
for m in re.finditer(r'\{\s*"([^"]+)",\s*(\d+),\s*(\d)\s*\}', block("kS2Warps[]")):
    WARP[m.group(1)] = int(m.group(3)) == 1

# ---- modulation destinations: (moduleType, paramName) ------------------------
DEST = set()
for m in re.finditer(r'\{\s*"([^"]+)",\s*"([^"]+)",\s*"([^"]+)"\s*\}', block("kS2DestTargets[]")):
    DEST.add((m.group(1), m.group(2)))

FAN = set(re.findall(r'\{\s*"([^"]+)",\s*"([^"]+)",', block("kS2FanOuts[]")))


def destination_kind(mt, pn):
    if ((mt == "WTOsc" and pn in ("kParamWarp", "kParamWarp2"))
            or (mt == "FXEQ" and re.fullmatch(r"kParam(?:Gain|Freq|Reso)[12]", pn or ""))
            or (mt == "FXComp" and re.fullmatch(r"kParamGain[012]", pn or ""))):
        return "conditional"
    if (mt, pn) in FAN:
        return "fan-out"
    return "mapped" if (mt, pn) in DEST else "not in static tables"


# ---- modulation sources: id -> name (empty string = unmapped) ---------------
SRC_BLOCK = block("kS2SourceNames[]")
SRC = [s or "" for s in re.findall(r'^\s*"([^"]*)",\s*//\s*\d+', SRC_BLOCK, re.M)]
UNSUP = {int(a): b for a, b in re.findall(r'\{\s*(\d+),\s*"([^"]+)"\s*\}',
                                          block("kS2UnsupportedSources[]"))}


def pps(patch, name):
    m = patch.get(name)
    if not isinstance(m, dict):
        return None
    pp = m.get("plainParams")
    return pp if isinstance(pp, dict) else None


def main():
    files = sorted(glob.glob(os.path.join(mm.PRESET_DIR, "**", "*.SerumPreset"), recursive=True))
    print("%d presets under %s\n" % (len(files), mm.PRESET_DIR))

    filt = collections.Counter()          # type -> presets
    warp = collections.Counter()
    warp2 = collections.Counter()
    selected, conflicts = set(), set()
    src = collections.Counter()
    dst = collections.Counter()
    n = 0
    off_by_default = 0

    for path in files:
        try:
            _, patch = mm.load(path)
        except Exception:                                     # noqa: BLE001
            continue
        n += 1

        here_f, here_w, here_w2, here_s, here_d = set(), set(), set(), set(), set()
        for i in (0, 1):
            pp = pps(patch, "VoiceFilter%d" % i) or {}
            if pp.get("kParamEnable") is True or pp.get("kParamEnable") == 1:
                here_f.add(pp.get("kParamType") or "MgL12")
        for i in (0, 1, 2):
            m = patch.get("Oscillator%d" % i)
            w = m.get("WTOsc%d" % i) if isinstance(m, dict) else None
            wp = w.get("plainParams") if isinstance(w, dict) else None
            if not isinstance(wp, dict):
                continue
            if wp.get("kParamWarpMenu"):
                here_w.add(wp["kParamWarpMenu"])
            if wp.get("kParamWarpMenu2"):
                here_w2.add(wp["kParamWarpMenu2"])
                op = pps(patch, "Oscillator%d" % i) or {}
                if op.get("kParamEnable", i == 0) and op.get("kParamType", "kOsc_Wavetable") == "kOsc_Wavetable":
                    if wp.get("kParamWarpMenu") in WARP:
                        conflicts.add(path)
                    elif wp["kParamWarpMenu2"] in WARP:
                        selected.add(path)
        for i in range(64):
            slot = patch.get("ModSlot%d" % i)
            if not isinstance(slot, dict):
                continue
            s = slot.get("source")
            if isinstance(s, list) and s and isinstance(s[0], int):
                here_s.add(s[0])
            mt = slot.get("destModuleTypeString")
            pn = slot.get("destModuleParamName")
            if isinstance(mt, str) and isinstance(pn, str):
                here_d.add((mt, pn))

        for x in here_f:
            filt[x] += 1
        for x in here_w:
            warp[x] += 1
        for x in here_w2:
            warp2[x] += 1
        for x in here_s:
            src[x] += 1
        for x in here_d:
            dst[x] += 1

    def cls_f(t):
        return FILTER.get(t, "UNC%S" if False else "unmapped")

    print("== voice filter types (presets with that filter on) ==")
    for t, c in filt.most_common():
        print("  %-16s %4d  %s" % (t, c, cls_f(t)))
    tot = sum(filt.values())
    print("  -- %d presets, %d filter slots" % (n, tot))
    agg = collections.Counter()
    for t, c in filt.items():
        agg[cls_f(t)] += c
    print("  -- by class: " + ", ".join("%s %d" % (k, v) for k, v in agg.most_common()))

    print("\n== warp menus (presets) ==")
    for t, c in warp.most_common():
        e = WARP.get(t)
        tag = "unmapped" if e is None else ("exact" if e else "approximation")
        print("  %-20s %4d  %s" % (t, c, tag))
    print("  -- %d preset/menu pairs use warp 1" % sum(warp.values()))
    if warp2:
        for t, c in warp2.most_common():
            print("  warp2 %-20s %4d  %s" % (t, c, "conditional" if t in WARP else "unsupported"))
        print("  -- %d presets select warp 2, %d have a slot conflict (may overlap)"
              % (len(selected), len(conflicts)))

    print("\n== modulation sources (presets) ==")
    for i, c in src.most_common():
        name = SRC[i] if 0 <= i < len(SRC) else ""
        if name:
            tag = "mapped -> " + name
        elif i in UNSUP:
            tag = "UNSUPPORTED (" + UNSUP[i] + ")"
        else:
            tag = "unknown id"
        print("  id %-3d %4d  %s" % (i, c, tag))

    print("\n== modulation destinations (presets) ==")
    unmapped = 0
    for (mt, pn), c in dst.most_common():
        kind = destination_kind(mt, pn)
        if kind == "not in static tables":
            unmapped += c
        print("  %-16s %-28s %4d  %s" % (mt, pn, c, kind))
    print("  -- %d distinct, %d/%d preset-hits absent from static tables (%.0f%%)"
          % (len(dst), unmapped, sum(dst.values()), 100.0 * unmapped / max(sum(dst.values()), 1)))


if __name__ == "__main__":
    main()
