"""Is the loss in the model, or in our decoder?

`decode()` in probe_notes.py refuses a note unless the ONSET posterior reaches
0.5 somewhere at its head.  That is correct for played instruments (a pluck has
a real attack) and wrong for anything sustained: a looped wavetable, a pad, a
plain sine.  Measured note posteriors on those are 0.65-0.82 -- the model KNOWS
the pitch -- but the onset posterior is 0.09-0.22, so the decoder throws every
note away and reports "0 notes".

This probe separates the two: per-file note posterior vs onset posterior, and a
decoder that accepts an onsetless run, scored against the known f0 (220 Hz A3
for the whole synthetic set).

usage: probe_onsetless.py
"""
import os

import numpy as np
import onnxruntime as ort
import soundfile as sf

from probe_notes import (FPS, MIN_FRAMES, SR, decode, infer, name_of,
                         resample_linear)

ONNX = r"D:\synth-eval\refs\basicpitch\nmp.onnx"
SRC = r"D:\errasynth-ws\sample2preset\_ws\scratch\src"

#  our own material: every generated file is 220 Hz, the pluck/abstract ones
#  are not (they are separate gestures, listed so the report is honest).
TRUTH = {
    "sine": 57, "two": 57, "four": 57, "flat16": 57, "tilt16": 57,
    "h1h2": 57, "h1h3": 57, "h1h4": 57, "h1h6": 57, "h1h7": 57,
    "h1h8": 57, "h1h9": 57, "h1h10": 57, "h1h12": 57, "h1h16": 57,
    "pluck16": 57, "swell16": 57, "complex": 57,
}


def runs(col, thr):
    """[(start, end_exclusive)] of consecutive frames above thr."""
    out = []
    i, n = 0, len(col)
    while i < n:
        if col[i] > thr:
            j = i
            while j < n and col[j] > thr:
                j += 1
            out.append((i, j))
            i = j
        else:
            i += 1
    return out


def decode_onsetless(onset, note, frame_thr=0.3, onset_thr=0.5, min_frames=MIN_FRAMES):
    """Official-shaped decode, plus a fallback for runs with no attack."""
    events = []
    for b in range(note.shape[1]):
        col, on = note[:, b], onset[:, b]
        for a, z in runs(col, frame_thr):
            if z - a < min_frames:
                continue
            #  an onset anywhere near the head lets us trust the exact start
            head = on[max(0, a - 2):min(len(on), a + 3)]
            has_onset = head.size > 0 and head.max() >= onset_thr
            start = a
            if has_onset:
                start = max(0, a - 2) + int(np.argmax(head))
            vel = float(col[a:z].mean())
            events.append((start / FPS, (z - start) / FPS, b, vel, has_onset))
    events.sort(key=lambda e: e[0])
    return events


def main():
    sess = ort.InferenceSession(ONNX, providers=["CPUExecutionProvider"])
    inp = sess.get_inputs()[0].name

    print("=== onset posterior separates 'played' from 'sustained' ===")
    print("%-12s %8s %8s %8s   %-22s %s" % (
        "file", "note@f0", "onst@f0", "onst_max", "official decode", "onsetless decode"))
    tot_off, tot_new = 0, 0
    for name in sorted(TRUTH):
        p = os.path.join(SRC, name + ".wav")
        if not os.path.exists(p):
            continue
        y, sr = sf.read(p, dtype="float32")
        y = resample_linear(y if y.ndim == 1 else y.mean(1), sr, SR)
        O, N, C = infer(sess, inp, y)
        m = TRUTH[name]
        b = m - 21
        steady = slice(int(0.15 * FPS), min(int(1.5 * FPS), N.shape[0]))
        nmax = float(N[steady, b].max()) if steady.stop > steady.start else 0.0
        omax = float(O[steady, b].max()) if steady.stop > steady.start else 0.0
        omax_all = float(O[steady].max()) if steady.stop > steady.start else 0.0

        ev_off = decode(O, N)
        ev_new = decode_onsetless(O, N)
        got_off = {bb + 21 for _, _, bb, _ in ev_off}
        got_new = {bb + 21 for _, _, bb, _, _ in ev_new}
        hit_off = m in got_off
        hit_new = m in got_new
        tot_off += hit_off
        tot_new += hit_new
        mark = lambda hit, s: ("%d notes %s" % (len(s), "HIT" if hit else "miss"))
        print("%-12s %8.3f %8.3f %8.3f   %-22s %s" % (
            name, nmax, omax, omax_all,
            mark(hit_off, ev_off), mark(hit_new, ev_new)))

    n = len([k for k in TRUTH if os.path.exists(os.path.join(SRC, k + ".wav"))])
    print("\nf0 recovered: official %d/%d   onsetless %d/%d" % (tot_off, n, tot_new, n))

    print("\n=== false-positive cost of dropping the onset requirement ===")
    #  material that must stay silent: noise, and the abstract gesturess that
    #  have no stable f0.
    for name in ("noise", "abstract_spark", "abstract_cloud", "abstract_comb"):
        p = os.path.join(SRC, name + ".wav")
        if not os.path.exists(p):
            continue
        y, sr = sf.read(p, dtype="float32")
        y = resample_linear(y if y.ndim == 1 else y.mean(1), sr, SR)
        O, N, C = infer(sess, inp, y)
        a = decode(O, N)
        b = decode_onsetless(O, N)
        print("  %-16s official %2d %-18s | onsetless %2d %s" % (
            name, len(a), ",".join(name_of(m + 21) for _, _, m, _ in a[:4]),
            len(b), ",".join(name_of(m + 21) for _, _, m, _, _ in b[:6])))


if __name__ == "__main__":
    main()
