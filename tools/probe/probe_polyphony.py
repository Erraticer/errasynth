"""How far does Basic Pitch's polyphony actually go, and can a cheap DSP test
separate true notes from harmonic ghosts?

Two questions, one script:

  1. Stack 1..5 simultaneous notes (C major, close voicing).  Measure recall and
     how many extras appear.  This is the real "chord / strum" case, not the
     2-note pairs of probe_intervals.py.

  2. For every candidate the model proposes, compute a *harmonic exclusivity*
     score straight from the STFT: of the spectral energy sitting on that
     candidate's own harmonic series, how much lands on harmonics that no other
     candidate also claims?  A real note owns odd harmonics nothing else
     explains; a ghost is a subset of a lower note's series and owns almost
     nothing.  If this separates the two groups, it is a ~100-line, model-free
     post-filter -- no new weights, no new licence.

usage: probe_polyphony.py [--onnx path]
"""
import os
import sys

import numpy as np
import onnxruntime as ort
import soundfile as sf

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from probe_notes import SR, name_of
from probe_intervals import infer_note_map, synth_pair, OUT


def hz_of(m):
    return 440.0 * 2 ** ((m - 69) / 12.0)


def midi_of(hz):
    return int(round(69 + 12 * np.log2(max(hz, 1e-9) / 440.0)))


def stack(path, notes, kind="saw", dur=2.0, amp=0.16):
    """Band-limited additive chord (no aliasing: see probe_intervals.py)."""
    n = int(SR * dur)
    y = np.zeros(n)
    t = np.arange(n) / SR
    for m in notes:
        hz = hz_of(m)
        nh = max(1, int((0.45 * SR) / hz))
        body = np.zeros(n)
        if kind == "sine":
            body = np.sin(2 * np.pi * hz * t)
        else:
            for k in range(1, nh + 1):
                body += np.sin(2 * np.pi * hz * k * t) / k
            body *= 2 / np.pi
        y += amp * body
    env = np.minimum(1.0, np.arange(n) / (0.01 * SR))
    y *= env
    peak = np.abs(y).max()
    if peak > 0.8:
        y *= 0.8 / peak
    sf.write(path, np.clip(y, -1, 1), SR)
    return path


def candidates(N, t0=0.4, t1=1.6, thr=0.25):
    """Mean-pool the note posterior, keep local maxima above thr."""
    a, b = int(t0 * SR / 256), min(int(t1 * SR / 256), N.shape[0])
    if b <= a:
        a, b = 0, N.shape[0]
    p = N[a:b].mean(axis=0)
    out = []
    for i in range(1, len(p) - 1):
        if p[i] >= thr and p[i] >= p[i - 1] and p[i] >= p[i + 1]:
            out.append((i + 21, float(p[i])))
    return out, p


def harmonic_exclusivity(y, cands, n_harm=12, tol_cents=40):
    """Energy on each candidate's own harmonics, split into exclusive / shared.

    A harmonic counts as *shared* if some other candidate's series also lands
    within `tol_cents` of it.  Returns {midi: (exclusive_ratio, total_energy)}.
    """
    a, b = int(0.5 * SR), int(1.5 * SR)
    seg = y[a:min(b, len(y))]
    if len(seg) < 4096:
        return {}
    nfft = 1 << 15
    S = np.abs(np.fft.rfft(seg * np.hanning(len(seg)), nfft)) ** 2
    freqs = np.fft.rfftfreq(nfft, 1.0 / SR)

    def energy_at(f):
        lo = f * 2 ** (-tol_cents / 1200.0)
        hi = f * 2 ** (tol_cents / 1200.0)
        m = (freqs >= lo) & (freqs <= hi)
        return float(S[m].max()) if m.any() else 0.0

    series = {}
    for m, _ in cands:
        f0 = hz_of(m)
        series[m] = [k * f0 for k in range(1, n_harm + 1) if k * f0 < 0.45 * SR]

    out = {}
    for m in series:
        tot = exc = 0.0
        for f in series[m]:
            e = energy_at(f)
            tot += e
            shared = False
            for other in series:
                if other == m:
                    continue
                for g in series[other]:
                    if abs(1200 * np.log2(f / g)) < tol_cents:
                        shared = True
                        break
                if shared:
                    break
            if not shared:
                exc += e
        out[m] = (exc / tot if tot > 0 else 0.0, tot)
    return out


CASES = [
    ("1 note  ", [60]),
    ("2 notes ", [60, 64]),
    ("3 notes ", [60, 64, 67]),
    ("4 notes ", [60, 64, 67, 71]),
    ("5 notes ", [60, 64, 67, 71, 74]),
    ("3 wide  ", [48, 55, 64]),          # wide voicing: fewer collisions
]


def main():
    onnx = r"D:\synth-eval\refs\basicpitch\nmp.onnx"
    if "--onnx" in sys.argv:
        onnx = sys.argv[sys.argv.index("--onnx") + 1]
    os.makedirs(OUT, exist_ok=True)
    sess = ort.InferenceSession(onnx, providers=["CPUExecutionProvider"])
    inp = sess.get_inputs()[0].name

    print("polyphony sweep, saw timbre, 2 s, mean-pooled note posterior")
    print("cand threshold 0.25; recall = |top-k (=len(GT)) that are GT| / |GT|\n")
    for label, notes in CASES:
        path = os.path.join(OUT, "poly_%d.wav" % len(notes))
        stack(path, notes)
        y, _ = sf.read(path, dtype="float32")
        N = infer_note_map(sess, inp, y)
        cands, p = candidates(N)
        rank = sorted(cands, key=lambda t: -t[1])
        gt = set(notes)
        topk = [m for m, _ in rank[:len(gt)]]
        recall = len(set(topk) & gt) / len(gt)
        extra = [m for m, _ in rank if m not in gt]
        print("%s GT %-24s found %-30s recall %.2f  extras %s"
              % (label, " ".join(name_of(m) for m in notes),
                 " ".join(name_of(m) for m, _ in rank) or "-", recall,
                 " ".join(name_of(m) for m in extra) or "-"))
        if extra:
            rel = []
            for m in extra:
                k = min(abs(m - g) for g in gt)
                rel.append("+%d" % k if m > min(gt) else "%d" % (m - min(gt)))
            print("      extra-vs-nearest-GT semitones: %s" % " ".join(rel))
        hx = harmonic_exclusivity(y, rank)
        if hx:
            gts = [(hx[m][0], "GT") for m in hx if m in gt]
            exs = [(hx[m][0], "ex") for m in hx if m not in gt]
            print("      exclusivity  GT: %s" % " ".join("%.2f" % v for v, _ in sorted(gts)))
            if exs:
                print("                   ex: %s" % " ".join("%.2f" % v for v, _ in sorted(exs)))
        print()


if __name__ == "__main__":
    main()
