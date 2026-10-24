"""Which part of the *front end* (before the model) costs us accuracy?

The ONNX model is fixed at 226 KB and we are not replacing it, so the only free
wins left are on the input side.  Four questions, each measured against
synthetic ground truth at 44.1 kHz (our material's real rate) so that a wrong
answer here shows up as a number instead of an opinion:

  E1  resampling   44.1k -> 22.05k: naive linear interp vs a real anti-aliased
                   resampler.  Linear = 2-tap decimation, so everything above
                   11 kHz folds back into the band the CQT actually looks at.
  E2  HPSS         harmonic/percussive split before the model.  Percussive
                   clicks from plucked attacks are broadband and look like
                   "every pitch at once" to a CQT-based net.
  E3  input level  0 / -20 / -40 dBFS, and peak-normalised.  If level matters,
                   the UI has to say so instead of silently returning nothing.
  E4  stereo       mono-sum vs single channel.  Channel-average kills
                   out-of-phase material, which is common in wide pads.

Metrics: frame-level pitch-set F1 over the note posterior (88 bins), GT dilated
by +-4 frames (35 ms) to absorb the model's inherent CQT lead-in.

usage: probe_frontend.py [--onnx path]
"""
import os
import sys

import librosa
import numpy as np
import onnxruntime as ort
import scipy.signal as sps
import soundfile as sf

from probe_notes import SR, FPS, decode, infer, resample_linear, name_of

ONNX = r"D:\synth-eval\refs\basicpitch\nmp.onnx"
OUT = r"D:\errasynth-ws\sample2midi\_ws\scratch\probe"
SRC = r"D:\errasynth-ws\sample2preset\_ws\scratch\src"
FRAME_THR = 0.30
DILATE = 4


# ---------------------------------------------------------------- synthesis

def bandlimited(path, notes, sr=44100, dur=1.6, amp=0.25, roll=1.0, pluck=True):
    """notes: [(midi, start_s, len_s)] -> 44.1k wav with a real attack.

    Additive only, harmonics stop at 0.45*sr: a naive `2*((f*t)%1)-1` saw
    aliases at 44.1k and manufactures harmonics that are not in the signal,
    which then reads as "the model hallucinates octaves".  Cost me a round.
    """
    n = int(sr * dur)
    y = np.zeros(n, dtype=np.float64)
    for m, st, ln in notes:
        hz = 440.0 * 2 ** ((m - 69) / 12.0)
        a, b = int(st * sr), min(n, int((st + ln) * sr))
        t = np.arange(b - a) / sr
        nh = max(1, int((0.45 * sr) / hz))
        body = np.zeros(len(t))
        for k in range(1, nh + 1):
            body += np.sin(2 * np.pi * hz * k * t) / (k ** roll)
        if pluck:
            env = np.minimum(1.0, np.arange(len(t)) / (0.004 * sr))
            env *= np.exp(-np.arange(len(t)) / (1.1 * sr))
        else:
            env = np.minimum(1.0, np.arange(len(t)) / (0.03 * sr))
        y[a:b] += amp * body * env
    y *= 0.85 / max(0.85, np.abs(y).max())
    sf.write(path, y.astype(np.float32), sr)
    return path


CASES = []


def build_cases():
    """(tag, notes, timbre-args) -- pitches spread over three octaves."""
    tbl = [
        ("single A3",       [(57, 0.05, 1.30)], dict(roll=1.0)),
        ("single C5",       [(72, 0.05, 1.30)], dict(roll=1.0)),
        ("single E2",       [(40, 0.05, 1.30)], dict(roll=1.0)),
        ("minor 2nd C4+Db4", [(60, 0.05, 1.30), (61, 0.05, 1.30)], dict(roll=1.0)),
        ("maj 3rd C4+E4",   [(60, 0.05, 1.30), (64, 0.05, 1.30)], dict(roll=1.0)),
        ("fifth C4+G4",     [(60, 0.05, 1.30), (67, 0.05, 1.30)], dict(roll=1.0)),
        ("octave C4+C5",    [(60, 0.05, 1.30), (72, 0.05, 1.30)], dict(roll=1.0)),
        ("triad C4E4G4",    [(60, 0.05, 1.30), (64, 0.05, 1.30), (67, 0.05, 1.30)], dict(roll=1.0)),
        ("triad dark 1/k2", [(60, 0.05, 1.30), (64, 0.05, 1.30), (67, 0.05, 1.30)], dict(roll=2.0)),
        ("triad sine",      [(60, 0.05, 1.30), (64, 0.05, 1.30), (67, 0.05, 1.30)], dict(roll=4.0)),
        ("tetrad C4E4G4B4", [(60, 0.05, 1.30), (64, 0.05, 1.30), (67, 0.05, 1.30), (71, 0.05, 1.30)], dict(roll=1.0)),
        ("spread C3G3C4",   [(48, 0.05, 1.30), (55, 0.05, 1.30), (60, 0.05, 1.30)], dict(roll=1.0)),
        ("melody 4 notes",  [(60, 0.05, 0.28), (64, 0.36, 0.28), (67, 0.67, 0.28), (72, 0.98, 0.35)],
         dict(roll=1.0)),
        ("pad soft attack", [(60, 0.02, 1.30), (64, 0.02, 1.30), (67, 0.02, 1.30)],
         dict(roll=1.5, pluck=False)),
    ]
    os.makedirs(OUT, exist_ok=True)
    for i, (tag, notes, kw) in enumerate(tbl):
        p = bandlimited(os.path.join(OUT, "fe_%02d.wav" % i), notes, **kw)
        CASES.append((tag, p, notes, kw))


# ---------------------------------------------------------------- front end

def to_mono(y):
    if y.ndim == 1:
        return y.astype(np.float32)
    return y.mean(axis=1).astype(np.float32)


def resample(y, src, dst, how):
    if src == dst:
        return y.astype(np.float32)
    if how == "linear":
        return resample_linear(y, src, dst)
    if how == "poly":
        g = np.gcd(int(dst), int(src))
        return sps.resample_poly(y, dst // g, src // g).astype(np.float32)
    if how == "soxr":
        return librosa.resample(y, orig_sr=src, target_sr=dst, res_type="soxr_hq").astype(np.float32)
    raise ValueError(how)


def hpss(y, sr=SR):
    h, _ = librosa.effects.hpss(y, margin=(1.0, 4.0))
    return h.astype(np.float32)


# ---------------------------------------------------------------- metric

def gt_map(notes, nfr):
    G = np.zeros((nfr, 88), bool)
    for m, st, ln in notes:
        a = int(st * FPS)
        b = int((st + ln) * FPS)
        G[max(0, a - DILATE):min(nfr, b + DILATE), m - 21] = True
    return G


def frame_f1(pred_map, G):
    n = min(len(pred_map), len(G))
    P = pred_map[:n] > FRAME_THR
    G = G[:n]
    tp = int((P & G).sum())
    fp = int((P & ~G).sum())
    fn = int((~P & G).sum())
    prec = tp / max(1, tp + fp)
    rec = tp / max(1, tp + fn)
    f1 = 2 * prec * rec / max(1e-9, prec + rec)
    return prec, rec, f1, (tp, fp, fn)


def run(sess, inp, path, how="soxr", do_hpss=False, gain_db=0.0, peak_norm=False,
        stereo=None):
    y, sr = sf.read(path, dtype="float32")
    y = to_mono(y) if stereo is None else stereo(y)
    y = resample(y, sr, SR, how)
    if do_hpss:
        y = hpss(y)
    if peak_norm:
        if np.abs(y).max() > 0:
            y = y * (0.89 / np.abs(y).max())
    elif gain_db:
        y = y * (10.0 ** (gain_db / 20.0))
    O, N, C = infer(sess, inp, y)
    return N, O, C          # note = :1, onset = :2


def main():
    onnx_path = ONNX
    if "--onnx" in sys.argv:
        onnx_path = sys.argv[sys.argv.index("--onnx") + 1]
    build_cases()
    sess = ort.InferenceSession(onnx_path, providers=["CPUExecutionProvider"])
    inp = sess.get_inputs()[0].name
    print("model", onnx_path, "\ncases", len(CASES), " sr", SR, " fps %.2f" % FPS)

    variants = [
        ("linear          ", dict(how="linear")),
        ("poly            ", dict(how="poly")),
        ("soxr_hq         ", dict(how="soxr")),
        ("poly + hpss     ", dict(how="poly", do_hpss=True)),
        ("soxr + hpss     ", dict(how="soxr", do_hpss=True)),
    ]

    print("\n=== E1/E2  resampler and HPSS (frame-level pitch-set F1) ===")
    print("%-18s %7s %7s %7s   %s" % ("variant", "prec", "rec", "F1", "per-case F1"))
    base = None
    for tag, kw in variants:
        ps, rs, f1s, per = [], [], [], []
        for ctag, p, notes, _ in CASES:
            N, O, C = run(sess, inp, p, **kw)
            pr, rc, f1, _ = frame_f1(N, gt_map(notes, N.shape[0]))
            ps.append(pr); rs.append(rc); f1s.append(f1)
            per.append((ctag, f1))
        print("%-18s %7.3f %7.3f %7.3f   %s" % (
            tag, np.mean(ps), np.mean(rs), np.mean(f1s),
            " ".join("%.2f" % f for _, f in per)))
        if base is None:
            base = per
    print("  (case order: %s)" % " | ".join(t for t, _ in base))

    print("\n=== E3  input level (soxr_hq) ===")
    print("%-18s %7s %7s %7s   %s" % ("gain", "prec", "rec", "F1", "worst cases"))
    for tag, kw in [
        ("0 dBFS          ", dict(how="soxr")),
        ("peak normalised ", dict(how="soxr", peak_norm=True)),
        ("-12 dB          ", dict(how="soxr", gain_db=-12)),
        ("-20 dB          ", dict(how="soxr", gain_db=-20)),
        ("-30 dB          ", dict(how="soxr", gain_db=-30)),
        ("-40 dB          ", dict(how="soxr", gain_db=-40)),
    ]:
        ps, rs, f1s, per = [], [], [], []
        for ctag, p, notes, _ in CASES:
            N, O, C = run(sess, inp, p, **kw)
            pr, rc, f1, _ = frame_f1(N, gt_map(notes, N.shape[0]))
            ps.append(pr); rs.append(rc); f1s.append(f1); per.append((ctag, f1))
        worst = sorted(per, key=lambda t: t[1])[:3]
        print("%-18s %7.3f %7.3f %7.3f   %s" % (
            tag, np.mean(ps), np.mean(rs), np.mean(f1s),
            "  ".join("%s %.2f" % (t, f) for t, f in worst)))

    print("\n=== E4  stereo handling (real material is mono; this is the user's case) ===")
    st_case = os.path.join(OUT, "fe_stereo.wav")
    y, sr = sf.read(os.path.join(OUT, "fe_07.wav"), dtype="float32")
    L = y
    R = y.copy()          # identical: mono-sum == single channel, sanity row
    sf.write(st_case, np.stack([L, R], 1), sr)
    p = st_case
    combos = [
        ("mono-sum (in phase)", lambda a: a.mean(axis=1)),
        ("left channel only  ", lambda a: a[:, 0]),
    ]
    for tag, fn in combos:
        N, O, C = run(sess, inp, p, how="soxr", stereo=fn)
        ev = decode(O, N)
        print("  %-20s %2d notes  %s" % (
            tag, len(ev), sorted({name_of(b + 21) for _, _, b, _ in ev})))
    #  out-of-phase: the classic mono-sum-kills-it case
    sf.write(os.path.join(OUT, "fe_stereo_oop.wav"), np.stack([L, -L], 1), sr)
    for tag, fn in [("mono-sum (OUT of phase)", lambda a: a.mean(axis=1)),
                    ("left channel only     ", lambda a: a[:, 0])]:
        N, O, C = run(sess, inp, os.path.join(OUT, "fe_stereo_oop.wav"), how="soxr", stereo=fn)
        ev = decode(O, N)
        print("  %-23s %2d notes  rms %.4f  %s" % (
            tag, len(ev), float(np.sqrt((N ** 2).mean())),
            sorted({name_of(b + 21) for _, _, b, _ in ev})))

    print("\n=== real material: does the front end change the ANSWER? ===")
    real = sorted(f for f in os.listdir(SRC) if f.endswith(".wav") and "16k" not in f)
    print("%-26s %-22s %-22s %-22s" % ("file", "linear", "poly", "soxr"))
    for f in real:
        row = []
        for how in ("linear", "poly", "soxr"):
            N, O, C = run(sess, inp, os.path.join(SRC, f), how=how)
            ev = decode(O, N)
            pcs = sorted({name_of(b + 21) for _, _, b, _ in ev})
            row.append("%d: %s" % (len(ev), ",".join(pcs)) if pcs else "0: -")
        print("%-26s %-22s %-22s %-22s" % (f[:26], row[0][:22], row[1][:22], row[2][:22]))


if __name__ == "__main__":
    main()
