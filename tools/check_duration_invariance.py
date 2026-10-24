"""Duration invariance: the same waveform at 2, 3 and 4 s must give the same
envelope, and a recording that starts with room tone must still convert.

Why this gate exists.  The engine reads a fixed four-second loudness window
(`kAnalysisLength`) whatever it is handed, so a two-second recording reaches the
ADSR head as two seconds of signal followed by two seconds of digital silence and
the head reports the decay it sees.  Measured on the installed build before the
fix, one steady 220 Hz sine:

    length   attack    decay    sustain
    2 s      11.2 ms    73 ms   0.00041
    3 s      11.4 ms   269 ms   0.00047
    4 s      20.2 ms   283 ms   0.50857

Same waveform, only the length changed, three orders of magnitude in the answer.
Every material in _ws/scratch/src is exactly 2.000 s, so the whole golden set sits
in the broken corner.

This runs the *product* path - input shaping on - which is what a drop gesture
takes. The alignment gate runs the same page with `raw=1` and does not overlap
with this one: that gate asks "does the engine match upstream", this one asks
"does a person get a sensible preset from a two-second sample".

usage: check_duration_invariance.py [--raw]   (--raw reports both paths)
"""
import json
import os
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import errasynth_client as ec

import numpy as np
import soundfile as sf

EXE = os.environ.get("ERRA_ALIGN_EXE", r"D:\errasynth\ErraSynth.exe")
GEN = os.path.join(ROOT, "_ws", "scratch", "gen")
SRC = os.path.join(ROOT, "_ws", "scratch", "src")


def call(port, cmd, timeout=420, **args):
    return ec.Client(port).raw(dict(cmd=cmd, **args), timeout=timeout)


def launch():
    env = dict(os.environ)
    env["ERRA_SYNTH_MATCH_QUICK"] = "0"
    proc = subprocess.Popen([EXE], creationflags=0x00000008 | 0x00000200, env=env)
    time.sleep(10)
    path = os.path.join(os.path.expandvars(r"%APPDATA%"), "ErraSynth",
                        "instances", "%d.json" % proc.pid)
    port = json.load(open(path))["port"]
    if call(port, "hello").get("pid") != proc.pid:
        proc.terminate()
        raise SystemExit("wrong instance")
    return proc, port


# ---------------------------------------------------------------- materials
def materials():
    """Same waveform at three lengths, made once and reused."""
    os.makedirs(GEN, exist_ok=True)
    made = {}

    def write(name, x):
        p = os.path.join(GEN, name + ".wav")
        sf.write(p, x.astype("float32"), 16000)
        made[name] = p

    for dur in (2, 3, 4):
        t = np.arange(16000 * dur) / 16000.0
        write("sine_%ds" % dur, 0.5 * np.sin(2 * np.pi * 220 * t))

    t = np.arange(16000 * 4) / 16000.0
    write("pluck4s", 0.7 * np.exp(-3.0 * t) * np.sin(2 * np.pi * 220 * t))
    write("pluck2s", 0.7 * np.exp(-3.0 * t[:32000]) * np.sin(2 * np.pi * 220 * t[:32000]))

    env = np.clip((t - 0.5) / 1.5, 0, 1)
    write("swell4s", 0.6 * env * np.sin(2 * np.pi * 220 * t))

    return made


def measure(port, path):
    r = call(port, "match", file=path, build=True, force=True, wait=60)
    m = r.get("match") or {}
    return {
        "error": (r.get("error") or "").strip(),
        "engineError": (m.get("engineError") or "").strip(),
        "attackMs": m.get("attackMs"),
        "decayMs": m.get("decayMs"),
        "sustain": m.get("sustain"),
        "extended": m.get("extendedSamples"),
        "trimmed": m.get("trimmedSamples"),
        "silent": m.get("silent"),
        "tableRms": m.get("tableRms"),
        "f0": m.get("f0"),
    }


def ok(row):
    return not row["error"] and not row["engineError"]


# ---------------------------------------------------------------- checks
def check_invariance(rows, names, label, lo, hi, spread):
    """Same source waveform, three lengths: sustain must land in one band."""
    sus = []
    notes = []

    for n in names:
        r = rows[n]
        if not ok(r):
            notes.append("%s failed: %s" % (n, r["engineError"] or r["error"]))
            continue
        sus.append(r["sustain"])

    if len(sus) != len(names):
        return False, "; ".join(notes) or "missing"

    mn, mx = min(sus), max(sus)
    bands = " ".join("%.5f" % v for v in sus)

    if not (lo <= mn and mx <= hi):
        return False, "%s: sustain %s outside [%.2f, %.2f]" % (label, bands, lo, hi)
    if mx - mn > spread:
        return False, "%s: sustain %s spread %.4f > %.3f" % (label, bands, mx - mn, spread)

    return True, "%s: %s (spread %.4f)" % (label, bands, mx - mn)


def main():
    raw = "--raw" in sys.argv
    gen = materials()

    cases = [
        ("sine_2s", gen["sine_2s"]),
        ("sine_3s", gen["sine_3s"]),
        ("sine_4s", gen["sine_4s"]),
        ("pluck_2s", gen["pluck2s"]),
        ("pluck_4s", gen["pluck4s"]),
        ("swell_4s", gen["swell4s"]),
    ]

    for name in ("pluck16_lead0160", "pluck16_lead0960", "pluck16_lead1600"):
        p = os.path.join(SRC, name + ".wav")
        if os.path.exists(p):
            cases.append((name.replace("pluck16_lead", "lead_"), p))

    proc, port = launch()
    rows = {}
    try:
        for name, path in cases:
            rows[name] = measure(port, path)
            print("measured", name, flush=True)
    finally:
        proc.terminate()

    print("\n%-14s %7s %8s %8s %9s %8s  %s" % (
        "case", "extend", "atkMs", "decMs", "sustain", "tblRms", "note"))
    print("-" * 84)
    for name, _ in cases:
        r = rows[name]
        def g(k, fmt):
            v = r.get(k)
            return "      -" if v is None else (fmt % v)
        print("%-14s %s %s %s %s %s  %s" % (
            name, g("extended", "%7d"), g("attackMs", "%8.2f"),
            g("decayMs", "%8.2f"), g("sustain", "%9.5f"),
            g("tableRms", "%8.4f"),
            (r["engineError"] or r["error"] or "")[:40]))

    results = []

    #  A steady tone is the clearest test of the coupling: it has no decay of its
    #  own, so any sustain below the band is the head reading the padding.
    results.append(check_invariance(
        rows, ["sine_2s", "sine_3s", "sine_4s"], "steady sine 2/3/4 s",
        lo=0.35, hi=0.70, spread=0.15))

    #  A decaying pluck must stay low at both lengths - the fix must not turn
    #  every short sample into a pad.
    pl = [rows["pluck_2s"], rows["pluck_4s"]]
    if all(ok(r) for r in pl):
        a, b = pl[0]["sustain"], pl[1]["sustain"]
        results.append((max(a, b) <= 0.05 and abs(a - b) <= 0.02,
                        "decaying pluck 2/4 s: %.5f / %.5f" % (a, b)))
    else:
        results.append((False, "decaying pluck: a run failed"))

    #  Room tone in front of the note used to be fatal - "no pitch to cut".
    for name in ("lead_0160", "lead_0960", "lead_1600", "swell_4s"):
        if name not in rows:
            continue
        r = rows[name]
        good = ok(r) and (r["tableRms"] or 0.0) > 0.01
        results.append((good, "%s: %s" % (
            name, "rms %.4f" % (r["tableRms"] or 0.0) if good
            else (r["engineError"] or r["error"] or "table is silent"))))

    print()
    failed = 0
    for good, note in results:
        print("%-4s %s" % ("PASS" if good else "FAIL", note))
        failed += 0 if good else 1

    print("\n%d/%d PASS" % (len(results) - failed, len(results)))
    return 0 if failed == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
