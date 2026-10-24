"""Which intervals can Basic Pitch actually resolve? (harmonic-collision probe)

Background: the multi-pitch literature says iterative harmonic cancellation is
mathematically fragile at the octave -- cancelling the low note's harmonics also
removes *every* harmonic of the octave-above note, so no second f0 can be found
afterwards.  Perfect fifths leave a residual and survive; octaves do not.
(Illinois thesis "High-resolution sinusoidal analysis...", Fig 2.7)

So instead of trusting a decoder, this probe reads the note posterior directly
and asks: for a known two-note interval, how much of the model's belief lands on
the two true pitches vs. on their harmonics (octave / twelfth / fifteenth) and on
the sub-harmonic (the "missing fundamental" trap)?

usage: probe_intervals.py [--onnx path]
"""
import os
import sys

import numpy as np
import onnxruntime as ort
import soundfile as sf

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from probe_notes import SR, WIN, HOP, midi_of, name_of, resample_linear, windows

ONNX = r"D:\synth-eval\refs\basicpitch\nmp.onnx"
OUT = r"D:\errasynth-ws\sample2midi\_ws\scratch\probe"


def synth_pair(path, m_a, m_b, kind="saw", dur=2.0, amp=0.22):
    """Two notes, simultaneous, with the same envelope. Root = m_a (lower).

    The saw is built additively and band-limited to Nyquist on purpose: a naive
    `2*((hz*t)%1)-1` at 22.05 kHz aliases hard, and the resulting fake partials
    derail the note posterior completely (measured: the strongest bin jumped to
    E6 instead of the true root).  That is a property of the *test signal*, not
    of the model, so it must not be allowed to masquerade as a model failure.
    """
    n = int(SR * dur)
    y = np.zeros(n, dtype=np.float32)
    t = np.arange(n) / SR
    for m in (m_a, m_b):
        hz = 440.0 * 2 ** ((m - 69) / 12.0)
        if kind == "sine":
            body = np.sin(2 * np.pi * hz * t)
        elif kind == "saw":
            nh = max(1, int((0.45 * SR) / hz))          # band-limited saw
            body = np.zeros(n)
            for k in range(1, nh + 1):
                body += np.sin(2 * np.pi * hz * k * t) / k
            body *= 2 / np.pi
        else:                                           # square: odd harmonics
            nh = max(1, int((0.45 * SR) / hz))
            body = np.zeros(n)
            for k in range(1, nh + 1, 2):
                body += np.sin(2 * np.pi * hz * k * t) / k
            body *= 4 / np.pi
        y += amp * body
    env = np.minimum(1.0, np.arange(n) / (0.008 * SR)) * np.exp(-np.arange(n) / (2.5 * SR))
    y *= env
    peak = float(np.abs(y).max())
    if peak > 0.85:                                     # never clip the probe
        y *= 0.85 / peak
    sf.write(path, np.clip(y, -1, 1), SR)
    return path


def note_of(sess, outs, tag=""):
    """Pick the note posterior out of the two 88-wide outputs.

    MEASURED, and it contradicts what earlier notes in this repo claimed:
    graph order is `:2`(88), `:1`(88), `:0`(264-long contour), but
    **`:1` is the note map and `:2` is the onset map** -- not the other way
    round.  Proof on a known C4+E4+G4 chord (one 2 s window):

        note=:2, onset=:1  ->  0 notes
        note=:1, onset=:2  ->  4 notes  C4 C5 E4 G4   (3 true + 1 octave)

    and the sustained/impulsive split agrees: fraction of bins above 0.3 is
    0.033 for `:1` vs 0.002 for `:2`, which is what a note map vs an onset map
    has to look like.  Do not trust the `:N` suffix or the list index; select by
    that sparsity ratio so a re-export cannot silently swap them back.
    """
    cands = [(v[0], n) for n, v in ((o.name, v) for o, v in zip(sess.get_outputs(), outs))
             if v.shape[-1] == 88]
    if len(cands) != 2:
        raise RuntimeError("expected two 88-wide maps, got %d" % len(cands))
    cands.sort(key=lambda t: (t[0] > 0.3).mean())
    note, note_name = cands[-1]           # the *less* sparse one is the note map
    return note


def infer_note_map(sess, inp, y):
    chunks, ov, hop = windows(y)
    drop = ov // 256
    maps = []
    for i, (w, s) in enumerate(chunks):
        got = sess.run(None, {inp: np.expand_dims(w, 0)})
        maps.append(note_of(sess, got))
    N = np.concatenate(maps, axis=0)
    keep = []
    for i in range(len(chunks)):
        n = HOP - (drop if i < len(chunks) - 1 else 0)
        keep.append((i * HOP, min(i * HOP + max(n, 0), N.shape[0])))
    idx = np.concatenate([np.arange(a, b) for a, b in keep if b > a])
    return N[idx]


def profile(N, t0=0.35, t1=1.5):
    """Average the note posterior over a steady segment -> 88 values.

    Mean, NOT max.  Max-pooling promotes single-frame broadband clicks at the
    attack into "notes": with max the strongest bin came out as E6 on every
    three-note chord, which reads exactly like a broken model and sent me down a
    false trail (suspecting timbre/aliasing) for one round.  The decoder requires
    ~11 consecutive frames above threshold, so the statistic that stands in for
    "is this bin believed, sustained" has to be a mean.
    """
    a = int(t0 * SR / 256)
    b = min(int(t1 * SR / 256), N.shape[0])
    if b <= a:
        a, b = 0, N.shape[0]
    return N[a:b].mean(axis=0)


def top_bins(p, gt, k=8):
    order = np.argsort(p)[::-1]
    rows = []
    for b in order[:k]:
        m = int(b) + 21
        rows.append((m, float(p[b]), "GT" if m in gt else ""))
    return rows


INTERVALS = [
    ("octave      ", 12),
    ("perfect 5th ", 7),
    ("major 3rd   ", 4),
    ("perfect 4th ", 5),
    ("major 6th   ", 9),
    ("minor 3rd   ", 3),
    ("minor 2nd   ", 1),
]


def main():
    global ONNX
    if "--onnx" in sys.argv:
        ONNX = sys.argv[sys.argv.index("--onnx") + 1]
    os.makedirs(OUT, exist_ok=True)

    sess = ort.InferenceSession(ONNX, providers=["CPUExecutionProvider"])
    inp = sess.get_inputs()[0].name

    for kind in ("sine", "saw"):
        print("\n================ %s pair (root C4=60) ================" % kind)
        for label, semi in INTERVALS:
            m_a, m_b = 60, 60 + semi
            gt = {m_a, m_b}
            path = os.path.join(OUT, "pair_%s_%d.wav" % (kind, semi))
            synth_pair(path, m_a, m_b, kind=kind)
            y, sr = sf.read(path, dtype="float32")
            N = infer_note_map(sess, inp, y)
            p = profile(N)
            rows = top_bins(p, gt)
            hit = sorted(r[0] for r in rows[:len(gt) + 2] if r[2] == "GT")
            print("\n%-14s GT %-14s   -- top bins:"
                  % (label, "%s+%s" % (name_of(m_a), name_of(m_b))))
            for m, v, tag in rows:
                rel = m - m_a
                print("     %-4s  %.3f  %-3s %s" % (name_of(m), v, tag,
                      "(%+d semitones from root)" % rel if not tag else ""))
            #  Decision: do the two true pitches occupy the top-2 distinct slots?
            top1 = rows[0]
            print("     -> strongest %s | GT in top2: %s"
                  % (name_of(top1[0]),
                     sum(1 for r in rows[:2] if r[2] == "GT")))


if __name__ == "__main__":
    main()
