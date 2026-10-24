"""Same .vital, same engine, two renders - does it sound the same?

The preset files being equal (check_alignment.py) only says the two sides agree
on *what to play*. Whether they play it the same is a second question, and it
is answered here: import each file into one engine, render the same note, and
compare spectra.

Why waveform correlation is reported but never used as a gate
-------------------------------------------------------------
The oscillator starts at a random phase, so importing a byte-identical copy of
the native file and rendering it gives a waveform correlation of **-0.39**
against itself. A metric whose own noise floor is negative cannot rank two
files. The gate is spectral, and the floor is measured in the same run by
rendering the reference twice.

    python render_compare.py <ref.vital> <ours.vital> [<ref2> <ours2> ...]

env:
    ERRA_RENDER_EXE    default D:\\errasynth\\ErraSynth.exe
    ERRA_RENDER_PORT   default 9833
    ERRA_RENDER_NOTE   default 60
    ERRA_RENDER_SECS   default 2.0
"""
import json
import os
import subprocess
import sys
import tempfile
import time

import numpy as np
import soundfile as sf

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import errasynth_client as ec


def call(port, cmd, timeout=60, **args):
    """One request, raw reply - the callers want the error text, not an exception."""
    return ec.Client(port).raw(dict(cmd=cmd, **args), timeout=timeout)


EXE  = os.environ.get("ERRA_RENDER_EXE", r"D:\errasynth\ErraSynth.exe")
PORT = int(os.environ.get("ERRA_RENDER_PORT", "9833"))
NOTE = float(os.environ.get("ERRA_RENDER_NOTE", "60"))
SECS = float(os.environ.get("ERRA_RENDER_SECS", "2.0"))
OUT  = os.environ.get("ERRA_RENDER_OUT",
                      os.path.join(tempfile.gettempdir(), "erra-render"))

WIN, HOP = 2048, 512


# ---------------------------------------------------------------- metrics
def _frames(x):
    k = 1 + (len(x) - WIN) // HOP
    if k <= 0:
        return None
    w = np.hanning(WIN)
    return np.stack([x[i * HOP:i * HOP + WIN] for i in range(k)]) * w


def _spec(a, b):
    """Return (flattened-magnitude corr, frame-averaged-magnitude corr).

    The first is what 4.5 in SYNTHEON_ALIGNMENT.md quoted; the second is less
    sensitive to a one-frame misalignment, so both are printed and they should
    agree to within a few 1e-4.
    """
    n = min(len(a), len(b))
    fa, fb = _frames(a[:n]), _frames(b[:n])
    if fa is None or fb is None:
        return float("nan"), float("nan")

    A = np.abs(np.fft.rfft(fa, axis=1))
    B = np.abs(np.fft.rfft(fb, axis=1))
    flat = float(np.corrcoef(A.ravel(), B.ravel())[0, 1])
    mean = float(np.corrcoef(A.mean(0), B.mean(0))[0, 1])
    return flat, mean


def _wave_corr(a, b):
    n = min(len(a), len(b))
    a, b = a[:n], b[:n]
    if a.std() < 1e-12 or b.std() < 1e-12:
        return float("nan")
    return float(np.corrcoef(a, b)[0, 1])


def _db(x):
    r = float(np.sqrt((x ** 2).mean()))
    return 20.0 * np.log10(max(r, 1e-12))


# ---------------------------------------------------------------- engine
def launch():
    proc = subprocess.Popen([EXE], creationflags=0x00000008 | 0x00000200,
                            env=dict(os.environ, ERRA_SYNTH_PORT=str(PORT)))
    path = os.path.join(os.path.expandvars(r"%APPDATA%"), "ErraSynth",
                        "instances", "%d.json" % proc.pid)
    for _ in range(40):
        time.sleep(1)
        if os.path.exists(path):
            try:
                port = json.load(open(path))["port"]
                if call(port, "hello").get("pid") == proc.pid:
                    return proc, port
            except Exception:
                pass
    proc.terminate()
    raise SystemExit("engine did not come up on port %d" % PORT)


def render(port, preset, tag):
    r = call(port, "import", timeout=120, path=preset)
    if not r.get("imported"):
        raise SystemExit("%s: import refused - %s" % (tag, json.dumps(r)[:300]))

    wav = os.path.join(OUT, tag + ".wav")
    for f in (wav,):
        if os.path.exists(f):
            os.remove(f)

    call(port, "analyze", timeout=180, seconds=SECS, note=NOTE,
              velocity=0.8, wav=wav)
    if not os.path.exists(wav):
        raise SystemExit("%s: no wav written" % tag)

    x, sr = sf.read(wav)
    if x.ndim > 1:
        x = x.mean(1)
    return x, sr


# ---------------------------------------------------------------- main
def main():
    args = sys.argv[1:]
    if len(args) < 2 or len(args) % 2:
        raise SystemExit(__doc__)

    os.makedirs(OUT, exist_ok=True)
    proc, port = launch()
    try:
        #  Floor first: the same file twice, so every later number has a
        #  ceiling to be read against.
        ref0, sr = render(port, args[0], "floor_a")
        ref1, _ = render(port, args[0], "floor_b")
        floor_flat, floor_mean = _spec(ref0, ref1)
        print("noise floor (same file, two renders)")
        print("    spectral corr  flat %.5f   frame-mean %.5f   waveform %+.4f"
              % (floor_flat, floor_mean, _wave_corr(ref0, ref1)))
        print()

        for i in range(0, len(args), 2):
            ref_p, our_p = args[i], args[i + 1]
            name = os.path.basename(our_p).replace(".vital", "")
            a, _ = render(port, ref_p, name + "_ref")
            b, _ = render(port, our_p, name + "_our")

            flat, mean = _spec(a, b)
            d_db = _db(b) - _db(a)
            wc = _wave_corr(a, b)

            verdict = "SAME" if (mean >= floor_mean - 0.001) else "DIFF"
            print("%-22s %s" % (name, verdict))
            print("    level  ref %.2f dBFS  ours %.2f dBFS  delta %+.2f dB"
                  % (_db(a), _db(b), d_db))
            print("    spectral corr  flat %.5f   frame-mean %.5f   (floor %.5f)"
                  % (flat, mean, floor_mean))
            print("    waveform corr  %+.4f   <- not a gate, random start phase" % wc)
    finally:
        proc.terminate()


if __name__ == "__main__":
    main()
