"""Basic Pitch on our own material: does it actually produce the right notes?

Three inputs, three questions:
  1. a synthetic 3-note melody   -> are the pitches right?
  2. a synthetic 3-note chord    -> does it hear all three (polyphony)?
  3. one of our real recordings  -> how many notes, at what pitches?

Not a port of basic_pitch's note_creation.py - a deliberately simple run-length
decoder, enough to answer "is the model usable on this material". The real port
comes in P1.

usage: probe_notes.py [--onnx path] [--out dir]
"""
import os
import sys

import numpy as np
import onnxruntime as ort
import soundfile as sf

ONNX = r"D:\synth-eval\refs\basicpitch\nmp.onnx"
SR = 22050
WIN = 43844                 # 22050*2 - 256
HOP = 172                   # frames per window
FPS = SR / 256.0            # 86.13
MIN_FRAMES = int(round(0.1277 * FPS))   # 11


def midi_of(hz):
    return int(round(69 + 12 * np.log2(hz / 440.0)))


def name_of(m):
    names = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]
    return "%s%d" % (names[m % 12], m // 12 - 1)


def write_tone(path, notes, dur=4.0, kind="saw"):
    """notes: list of (midi, start_s, len_s)"""
    n = int(SR * dur)
    y = np.zeros(n, dtype=np.float32)
    for m, st, ln in notes:
        hz = 440.0 * 2 ** ((m - 69) / 12.0)
        a, b = int(st * SR), min(n, int((st + ln) * SR))
        t = np.arange(b - a) / SR
        if kind == "saw":
            body = 2 * ((hz * t) % 1.0) - 1
            # tame the aliasing a little so the probe is not testing alias
            body = 0.6 * body + 0.4 * np.sin(2 * np.pi * hz * t)
        else:
            body = np.sin(2 * np.pi * hz * t)
        env = np.minimum(1.0, np.arange(len(t)) / (0.005 * SR))
        env *= np.exp(-np.arange(len(t)) / (0.6 * SR))
        y[a:b] += 0.25 * body * env
    sf.write(path, np.clip(y, -1, 1), SR)
    return path


def resample_linear(x, src, dst):
    if src == dst:
        return x.astype(np.float32)
    n = int(round(len(x) * dst / src))
    xi = np.linspace(0, len(x) - 1, n)
    return np.interp(xi, np.arange(len(x)), x).astype(np.float32)


def windows(y):
    """Pad to whole windows, split with 30-frame overlap, return also frame count."""
    ov = int(30 * 256)
    hop = WIN - ov
    if len(y) < WIN:
        y = np.pad(y, (0, WIN - len(y)))
    starts = list(range(0, max(1, len(y) - WIN + 1), hop))
    if starts[-1] + WIN < len(y):
        starts.append(len(y) - WIN)
    return [(y[s:s + WIN].reshape(WIN, 1), s) for s in starts], ov, hop


def infer(sess, inp, y):
    """Returns (onset, note, contour) as concatenated frame arrays."""
    chunks, ov, hop = windows(y)
    outs = [[], [], []]
    drop = ov // 256          # 30 frames of overlap
    for i, (w, s) in enumerate(chunks):
        got = sess.run(None, {inp: np.expand_dims(w, 0)})
        for k in range(3):
            f = got[k][0]
            if i > 0:
                f = f[drop // 2:] if False else f
            outs[k].append(f)
    O, N, C = [np.concatenate(o, axis=0) for o in outs]
    #  The simple version: drop the last `drop` frames of every window except
    #  the final one. Good enough for counting notes; P1 does proper unwrapping.
    keep = []
    for i, (_, s) in enumerate(chunks):
        n = HOP - (drop if i < len(chunks) - 1 else 0)
        keep.append((i * HOP, min(i * HOP + max(n, 0), O.shape[0])))
    idx = np.concatenate([np.arange(a, b) for a, b in keep if b > a])
    return O[idx], N[idx], C[idx]


def decode(onset, note, frame_thr=0.3, onset_thr=0.5, min_frames=MIN_FRAMES):
    events = []
    for b in range(note.shape[1]):
        col = note[:, b]
        on = onset[:, b]
        i = 0
        while i < len(col):
            if col[i] > frame_thr:
                j = i
                while j < len(col) and col[j] > frame_thr:
                    j += 1
                if j - i >= min_frames:
                    head = on[max(0, i - 2):min(len(on), i + 3)]
                    if head.size and head.max() >= onset_thr:
                        vel = float(col[i:j].mean())
                        events.append((i / FPS, (j - i) / FPS, b, vel))
                i = j
            else:
                i += 1
    events.sort(key=lambda e: e[0])
    return events


def report(tag, events, expect=None):
    print("--- %s: %d notes" % (tag, len(events)))
    for st, ln, b, vel in events[:24]:
        m = b + 21                      # A0 = 21
        print("    %6.3fs  len %5.3fs  %-4s (bin %2d)  vel %.2f" % (st, ln, name_of(m), b, vel))
    if expect is not None:
        got = set(b + 21 for _, _, b, _ in events)
        exp = set(expect)
        print("    expect %s" % sorted(name_of(m) for m in exp))
        print("    got    %s" % sorted(name_of(m) for m in got))
        print("    hit %d/%d  extra %d" % (len(got & exp), len(exp), len(got - exp)))


def main():
    onnx_path = ONNX
    if "--onnx" in sys.argv:
        onnx_path = sys.argv[sys.argv.index("--onnx") + 1]
    out = r"D:\errasynth-ws\sample2midi\_ws\scratch\probe"
    os.makedirs(out, exist_ok=True)

    sess = ort.InferenceSession(onnx_path, providers=["CPUExecutionProvider"])
    inp = sess.get_inputs()[0].name
    print("input", inp, "outputs", [o.name for o in sess.get_outputs()])

    #  1. melody: C4 E4 G4 C5, 0.5 s apart
    mel = [(60, 0.10, 0.40), (64, 0.55, 0.40), (67, 1.00, 0.40), (72, 1.45, 0.60)]
    p1 = write_tone(os.path.join(out, "melody.wav"), mel)
    #  2. chord: C4 + E4 + G4 together, 1.5 s
    ch = [(60, 0.10, 1.40), (64, 0.10, 1.40), (67, 0.10, 1.40)]
    p2 = write_tone(os.path.join(out, "chord.wav"), ch)

    for tag, path, exp in (("melody", p1, [60, 64, 67, 72]), ("chord", p2, [60, 64, 67])):
        y, sr = sf.read(path, dtype="float32")
        y = resample_linear(y if y.ndim == 1 else y.mean(1), sr, SR)
        O, N, C = infer(sess, inp, y)
        print("\n%s: frames %d   onset mean %.4f  note mean %.4f  contour mean %.4f"
              % (tag, O.shape[0], O.mean(), N.mean(), C.mean()))
        #  identify which 88-bin output is which: onset is sparser
        report(tag + " [out0=onset(:2) out1=note(:1)]", decode(O if O.shape[1] == 88 else N,
                                                             N if N.shape[1] == 88 else O), exp)

    #  3. real material
    real = r"D:\errasynth-ws\sample2preset\_ws\scratch\src\pluck16_lead0960.wav"
    if os.path.exists(real):
        y, sr = sf.read(real, dtype="float32")
        y = resample_linear(y if y.ndim == 1 else y.mean(1), sr, SR)
        O, N, C = infer(sess, inp, y)
        print("\nreal pluck16_lead0960: %d samples @ %d -> %d frames" % (len(y), SR, O.shape[0]))
        #  `decode(onset, note)` -- and the mapping below is the CORRECT one:
        #  graph order is [:2 (88), :1 (88), :0 (264)] so got[0]=:2=ONSET and
        #  got[1]=:1=NOTE.  An earlier version of this comment claimed the
        #  opposite ("`:2` is the note posterior"); that was wrong, it propagated
        #  into _notes/docs/TRANSCRIBE_PLAN.md, and it cost a full round of misreading
        #  the score as "the model produces harmonic junk".  Measured proof:
        #  note=:1 -> C4 C5 E4 G4 on a known C4+E4+G4 chord; note=:2 -> nothing.
        report("real", decode(O, N))


if __name__ == "__main__":
    main()
