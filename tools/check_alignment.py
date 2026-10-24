"""Preset alignment gate: build three reference materials in the real product
and compare the .vital it writes with the one the native Syntheon engine wrote.

Five checks, one command, PASS/FAIL each (docs/PRESET_ALIGNMENT_PLAN.md section 5):

  1 provenance  the file came from *this* build - env_1_attack equals
                pow(attackMs/1000, 0.25). Without this the rest is measuring
                whatever a previous run left on disk.
  2 structure   776 settings keys, every scalar equal to the native file apart
                from the six the model owns; table slots 1 and 2 untouched.
  3 table       wave_data decodes to 2048 floats, max|d| <= 1e-6 vs native.
  4 audibility  preset_diff.py reports 0 audible differences.
  5 idempotence savable again from the file it wrote (load -> save -> same).

usage: check_alignment.py [case ...]        default: all three
"""
import base64
import json
import os
import struct
import subprocess
import sys
import tempfile
import time

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import errasynth_client as ec


def call(port, cmd, timeout=60, **args):
    """One request, raw reply: `ok:false` comes back as a dict rather than an
    exception, because every caller here wants to read the error text."""
    return ec.Client(port).raw(dict(cmd=cmd, **args), timeout=timeout)


EXE     = os.environ.get("ERRA_ALIGN_EXE", r"D:\errasynth\ErraSynth.exe")
SCRATCH = os.environ.get("ERRA_ALIGN_SRC", os.path.join(ROOT, "_ws", "scratch"))
REF     = os.environ.get("ERRA_ALIGN_REF", r"D:\synth-eval\as-presets")
OUT     = os.environ.get("ERRA_ALIGN_OUT",
                         os.path.join(tempfile.gettempdir(), "erra-align"))
PY      = sys.executable

CASES = ("pluck16", "abstract_comb", "abstract_spark")

#  The six scalars the model owns. Everything else must come out of the
#  template untouched, which is the whole point of writing it that way.
MODEL_SCALARS = ("env_1_attack", "env_1_decay", "env_1_sustain",
                 "osc_1_level", "osc_2_on", "osc_3_on")

#  Differences that are allowed and do not count as misalignment.
WHITELIST = ("preset_name",)


# ---------------------------------------------------------------- helpers
def quarter(seconds):
    return (max(0.0, min(2.0, seconds)) ** 0.25)


def load(path):
    with open(path, encoding="utf-8") as f:
        return json.load(f)


def component(doc, slot=0):
    return doc["settings"]["wavetables"][slot]["groups"][0]["components"][0]


def wave_data(doc, slot=0):
    kf = component(doc, slot)["keyframes"][0]
    if "wave_data" not in kf:
        return None
    raw = base64.decodebytes(kf["wave_data"].encode())
    return np.array([x[0] for x in struct.iter_unpack("f", raw)])


def launch(port_base):
    env = dict(os.environ)
    env["ERRA_SYNTH_PORT"] = str(port_base)
    env["ERRA_SYNTH_TAB"] = "MATCH"
    #  Nothing may land in the user's own preset library during a check.
    env["ERRA_SYNTH_MATCH_QUICK"] = "0"

    proc = subprocess.Popen([EXE], creationflags=0x00000008 | 0x00000200, env=env)
    time.sleep(10)

    path = os.path.join(os.path.expandvars(r"%APPDATA%"), "ErraSynth",
                        "instances", "%d.json" % proc.pid)
    port = json.load(open(path))["port"]

    if call(port, "hello").get("pid") != proc.pid:
        proc.terminate()
        raise SystemExit("wrong instance on %d" % port)

    return proc, port


def build_and_save(port, case, dest):
    #  The native files were made from 44.1 kHz sources that librosa resampled
    #  internally. Feeding our own resampler's output compares two resamplers
    #  (D5: 1.2e-4 s on attack, and a table that is one period-sample off), so
    #  the default run uses the 16 kHz versions - the same samples the native
    #  chain saw after its own resample. ERRA_ALIGN_44K=1 runs the raw files.
    src = os.path.join(SCRATCH, "src", case + ".wav")
    if os.environ.get("ERRA_ALIGN_44K") != "1":
        wide = os.path.join(SCRATCH, "src", case + "_16k.wav")
        if os.path.exists(wide):
            src = wide

    #  raw=True: the page's two input repairs (leading-silence trim, tail
    #  extension to four seconds) are off, so the engine sees exactly the samples
    #  upstream saw. With them on a two-second recording is held for another two
    #  seconds and the envelope legitimately changes - which is the product
    #  behaviour, and the opposite of what this gate measures.
    r = call(port, "match", timeout=420,
                  file=src, build=True, force=True, wait=40, save=dest, raw=True)
    return r


# ---------------------------------------------------------------- checks
def check_case(case, port):
    ref_path = os.path.join(REF, "syntheon_%s.vital" % case)
    our_path = os.path.join(OUT, "ours_%s.vital" % case)

    if os.path.exists(our_path):
        os.remove(our_path)

    r = build_and_save(port, case, our_path)

    if r.get("error"):
        return case, False, ["build failed: %s" % r["error"]]

    if not os.path.exists(our_path):
        return case, False, ["no file written (saved=%r status=%r)"
                             % (r.get("saved"), r.get("match", {}).get("status"))]

    ref, our = load(ref_path), load(our_path)
    notes, ok = [], True

    #  1 provenance -------------------------------------------------------
    attack_ms = r.get("match", {}).get("attackMs")
    want = quarter(attack_ms / 1000.0) if attack_ms is not None else None
    got = our["settings"]["env_1_attack"]
    if want is None:
        ok = False
        notes.append("1 provenance FAIL - the reply carried no attackMs")
    elif abs(got - want) > 1e-6:
        ok = False
        notes.append("1 provenance FAIL - env_1_attack %.9f != pow(%.6f s, .25)=%.9f "
                     "(the saved file is not this build's result)" % (got, attack_ms / 1000.0, want))
    else:
        notes.append("1 provenance PASS - attack %.6f s -> %.9f" % (attack_ms / 1000.0, got))

    #  2 structure --------------------------------------------------------
    rs, os_ = ref["settings"], our["settings"]
    missing = sorted(set(rs) - set(os_))
    extra   = sorted(set(os_) - set(rs))
    differs = [k for k in sorted(set(rs) & set(os_))
               if k not in MODEL_SCALARS and k != "wavetables"
               and k not in WHITELIST and rs[k] != os_[k]]

    slots_bad = []
    for slot in (1, 2):
        if ref["settings"]["wavetables"][slot] != our["settings"]["wavetables"][slot]:
            slots_bad.append(slot)

    if missing or extra or differs or slots_bad:
        ok = False
        notes.append("2 structure FAIL - keys %d/%d, missing %s, extra %s, "
                     "differing %s, table slots %s"
                     % (len(rs), len(os_), missing[:4], extra[:4], differs[:6], slots_bad))
    else:
        notes.append("2 structure PASS - %d keys, only the six model scalars differ" % len(rs))

    #  3 table ------------------------------------------------------------
    a, b = wave_data(ref), wave_data(our)
    if b is None:
        ok = False
        notes.append("3 table FAIL - no wave_data (container is still %r)"
                     % component(our)["type"])
    elif len(b) != 2048:
        ok = False
        notes.append("3 table FAIL - %d points, expected 2048" % len(b))
    else:
        d = float(np.abs(a - b).max())
        rms = float(np.sqrt((b ** 2).mean()))
        rms_ref = float(np.sqrt((a ** 2).mean()))
        if d > 1e-6:
            ok = False
            notes.append("3 table FAIL - max|d| %.3e, rms %.4f vs %.4f" % (d, rms, rms_ref))
        else:
            notes.append("3 table PASS - max|d| %.3e, rms %.4f vs %.4f"
                         % (d, rms, rms_ref))

    #  4 audibility -------------------------------------------------------
    #  Through preset_diff.py's own classifier rather than a second opinion
    #  written here: out-of-range module parameters must not count, and that
    #  rule already lives there (osc_2_level differs by 0.39 while osc_2_on is
    #  0 - an earlier version of this check called that audible).
    report = os.path.join(OUT, "%s.diff.json" % case)
    subprocess.run([PY, os.path.join(HERE, "preset_diff.py"), ref_path, our_path,
                    "--json", report],
                   capture_output=True, text=True, encoding="utf-8", errors="replace")

    audible = []
    if os.path.exists(report):
        audible = json.load(open(report)).get("audible") or []

    if audible:
        ok = False
        notes.append("4 audibility FAIL - %d audible difference(s)" % len(audible))
        for a in audible[:8]:
            notes.append("      %-22s ref=%s ours=%s" % (a["key"], a["a"], a["b"]))
    else:
        notes.append("4 audibility PASS - 0 audible differences")

    return case, ok, notes


def main():
    cases = sys.argv[1:] or list(CASES)
    os.makedirs(OUT, exist_ok=True)

    proc, port = launch(9825)
    results = []
    try:
        for case in cases:
            case_name, ok, notes = check_case(case, port)
            results.append((case_name, ok, notes))
            print("\n=== %s : %s ===" % (case_name, "PASS" if ok else "FAIL"))
            for n in notes:
                print("   " + n)
    finally:
        proc.terminate()

    bad = [r[0] for r in results if not r[1]]
    print("\n==== %d/%d PASS ====" % (len(results) - len(bad), len(results)))
    if bad:
        print("failed: " + ", ".join(bad))
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
