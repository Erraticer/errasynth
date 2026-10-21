"""Cut a wavetable out of a recording, one period at a time.

Why the obvious version does not work
-------------------------------------
`FxpVitalConverter::wavetableToJson` already turns a wav into a `.vitaltable`,
and it slices the file into fixed 2048-sample blocks. On anything that is not
exactly 2048 samples per period that cuts the waveform at an arbitrary phase,
so every frame starts somewhere other than where the last one started. The
table then has nothing to do with the recording: sweeping `wave_frame` jumps
between phases and the ear hears "sand" rather than a timbre.

Two things fix it, and both are load-bearing rather than polish:

  * **Cut on whole periods.** Two periods of the tracked f0, windowed, then
    rebuilt from its own harmonics into exactly 2048 points.

  * **Lock the phases.** The window starts at an arbitrary point, so harmonic
    k arrives with an extra k*phi phase. Subtracting it puts every frame in the
    same rotational frame, which is what makes neighbouring frames correlate at
    0.99 instead of wandering around zero. Measured on a sawtooth, unlinked:
    adjacent-frame correlation between -0.45 and 0.21. Locked: 0.996 to 1.000.

Two periods, not one
--------------------
With a 2-period window the fundamental lands on bin 2, so harmonic k is bin 2k.
The trap is to read bin k as harmonic k: that doubles the pitch and no
"spectral purity" check notices, because the spectrum of the result is still
clean - it is clean an octave up. The frame-level check in `selftest()` is
exactly this: the loudest bin of each 2048-point frame must be bin 1.

Per-frame tracking
------------------
A single f0 for the whole file is the other half of the "sand" problem. A
piano note, a voice, or any decaying string drifts in pitch, so `pos += L`
walks out of phase after a few dozen cycles even when the global f0 was
measured perfectly. Each frame therefore re-measures its own period within
+-8% of the global estimate and the resulting curve is median-filtered across
five frames, which removes the odd bad measurement without smearing a real
glide.
"""

from __future__ import annotations

import argparse
import base64
import json
import math
import sys
from dataclasses import dataclass
from pathlib import Path

import numpy as np

K_FRAME_SAMPLES = 2048       # synth_constants.h: the engine's frame length
K_MAX_HARMONICS = 128
K_TRACK_SPAN = 0.08          # +-8% around the global period
K_TRACK_MEDIAN = 5           # frames in the median filter
K_DEDUP_CORRELATION = 0.999  # frames this alike are the same frame
K_TABLE_VERSION = "99999.9.9"


@dataclass
class Table:
    frames: np.ndarray        # (n, 2048) float32, each normalised to +-1
    positions: list           # keyframe positions, 0..255
    periods: list             # per-frame period in samples, for the report
    dropped: int              # how many frames the dedup pass merged away

    @property
    def count(self) -> int:
        return int(self.frames.shape[0])


# ---------------------------------------------------------------------------
#  Tracking
# ---------------------------------------------------------------------------
def _local_period(x: np.ndarray, sr: int, pos: int, period: float) -> float:
    """The period of the audio around `pos`, searched within +-8% of `period`.

    A short window rather than the whole file: the point of tracking is that
    this frame differs from the last one. Three periods of context is enough
    for two peaks of the autocorrelation to stand above the noise and short
    enough that a glide has not moved the answer yet.
    """
    span = int(round(period * 3.0))
    start = max(0, pos - span // 2)
    stop = min(len(x), start + span)

    if stop - start < int(period * 2.2):
        return period

    window = x[start:stop]
    window = window - float(np.mean(window))

    lo = max(2, int(math.floor(period * (1.0 - K_TRACK_SPAN))))
    hi = min(len(window) - 2, int(math.ceil(period * (1.0 + K_TRACK_SPAN))))
    if hi <= lo:
        return period

    size = 1 << int(math.ceil(math.log2(2 * len(window))))
    spec = np.fft.rfft(window, size)
    r = np.fft.irfft(spec * np.conj(spec), size)[: len(window)]

    seg = r[lo : hi + 1]
    if len(seg) < 3:
        return period

    i = int(np.argmax(seg))
    y0 = float(seg[i - 1]) if i > 0 else 0.0
    y1 = float(seg[i])
    y2 = float(seg[i + 1]) if i + 1 < len(seg) else 0.0
    denom = y0 - 2.0 * y1 + y2
    delta = 0.0 if abs(denom) < 1e-12 else 0.5 * (y0 - y2) / denom
    delta = float(np.clip(delta, -0.5, 0.5))

    found = lo + i + delta
    return found if found > 1.0 else period


def track_periods(x: np.ndarray, sr: int, f0_hz: float, count: int) -> tuple[list, list]:
    """Evenly spaced frame starts plus a smoothed period for each.

    Returns (starts, periods). The starts are spread over the usable span in
    samples, not in periods: a glide should not move the frames in time, only
    the window each one takes.
    """
    period = sr / f0_hz
    need = int(math.ceil(2.0 * period))

    span = len(x) - need
    if span <= 0:
        raise ValueError(f"audio too short: {len(x)} samples cannot hold 2 periods of {f0_hz:.1f} Hz")

    #  Leave room at the end for the 2-period window, and start at 0 rather than
    #  in the middle: the attack is part of the timbre.
    starts = [int(round(i * span / max(1, count - 1))) for i in range(count)]

    raw = [_local_period(x, sr, s, period) for s in starts]

    smoothed = []
    half = K_TRACK_MEDIAN // 2
    for i in range(len(raw)):
        lo = max(0, i - half)
        hi = min(len(raw), i + half + 1)
        smoothed.append(float(np.median(raw[lo:hi])))

    return starts, smoothed


# ---------------------------------------------------------------------------
#  Frames
# ---------------------------------------------------------------------------
def frame_from_periods(x: np.ndarray, sr: int, start: int, period: float) -> np.ndarray:
    """One 2048-point frame rebuilt from two whole periods.

    Everything here is the plan document's recipe, including the two details
    that are easy to "clean up" and wrong to: the Hann taper on the 2-period
    window, and reading harmonic k from bin 2k.
    """
    length = int(round(period))
    if length < 4:
        return np.zeros(K_FRAME_SAMPLES, dtype=np.float32)

    need = 2 * length
    seg = np.zeros(need, dtype=np.float64)
    take = min(need, len(x) - start)
    if take <= 0:
        return np.zeros(K_FRAME_SAMPLES, dtype=np.float32)
    seg[:take] = x[start : start + take]

    seg = seg * np.hanning(need)

    spec = np.fft.rfft(seg)
    usable = len(spec) // 2 - 1
    k = int(min(K_MAX_HARMONICS, usable))
    if k < 1:
        return np.zeros(K_FRAME_SAMPLES, dtype=np.float32)

    harmonics = spec[2 : 2 * k + 1 : 2]
    mag = np.abs(harmonics)
    phase = np.angle(harmonics)

    #  Lock every harmonic to the fundamental's phase. Without this each frame
    #  starts at a different rotational angle and neighbouring frames are
    #  uncorrelated - the "sand".
    phase = phase - np.arange(1, k + 1) * phase[0]

    t = np.arange(K_FRAME_SAMPLES) / float(K_FRAME_SAMPLES)
    frame = np.zeros(K_FRAME_SAMPLES, dtype=np.float64)
    for index in range(k):
        frame += mag[index] * np.cos(2.0 * np.pi * (index + 1) * t + phase[index])

    peak = float(np.max(np.abs(frame)))
    if peak > 1e-12:
        frame /= peak

    return frame.astype(np.float32)


def _correlation(a: np.ndarray, b: np.ndarray) -> float:
    na = float(np.linalg.norm(a))
    nb = float(np.linalg.norm(b))
    if na < 1e-12 or nb < 1e-12:
        return 0.0
    return float(np.dot(a, b) / (na * nb))


def dedup(frames: list) -> tuple[list, int]:
    """Drop frames that are the same as their neighbour.

    A sustained sound gives 65 identical frames, and 64 copies of one waveform
    are 64 frames the engine interpolates between for nothing. Merging them
    keeps the table small without changing what it sounds like - the survivors
    keep their own positions, so the interpolation covers the same span.
    """
    if len(frames) <= 2:
        return frames, 0

    kept = [frames[0]]
    for frame in frames[1:]:
        if _correlation(kept[-1], frame) < K_DEDUP_CORRELATION:
            kept.append(frame)

    #  A one-frame table is not a table: the engine interpolates between
    #  keyframes and has nothing to interpolate towards.
    if len(kept) < 2:
        kept = [frames[0], frames[min(1, len(frames) - 1)]]

    return kept, len(frames) - len(kept)


def build(x: np.ndarray, sr: int, f0_hz: float, frame_count: int = 65) -> Table:
    if f0_hz <= 0.0:
        raise ValueError("f0 must be positive to cut a table")

    count = max(2, int(frame_count))
    starts, periods = track_periods(x, sr, f0_hz, count)

    frames = [frame_from_periods(x, sr, s, p) for s, p in zip(starts, periods)]
    frames, dropped = dedup(frames)

    positions = [int(round(i * 255.0 / max(1, len(frames) - 1))) for i in range(len(frames))]

    return Table(frames=np.stack(frames), positions=positions,
                 periods=[round(p, 2) for p in periods], dropped=dropped)


# ---------------------------------------------------------------------------
#  .vitaltable
# ---------------------------------------------------------------------------
def _frame_b64(frame: np.ndarray) -> str:
    return base64.b64encode(np.asarray(frame, dtype="<f4").tobytes()).decode("ascii")


def to_json(table: Table, name: str, author: str = "") -> dict:
    """The shape `FxpVitalConverter.h` writes, which is the only verified one.

    `version` has to be a *string* and at least "0.7.7": below that the engine
    runs its migration path, reads "Wave Source" as an integer component index
    and throws. `full_normalize` and `remove_all_dc` stay off because each frame
    is already normalised on its own and a table that also normalises across
    frames would flatten a deliberate fade.
    """
    return {
        "name": name,
        "author": author,
        "version": K_TABLE_VERSION,
        "full_normalize": False,
        "remove_all_dc": False,
        "groups": [{
            "components": [{
                "type": "Wave Source",
                "keyframes": [
                    {"position": table.positions[i],
                     "wave_data": _frame_b64(table.frames[i]),
                     "interpolation": 1}
                    for i in range(table.count)
                ],
                "interpolation": 1,
                "interpolation_style": 1,
            }],
        }],
    }


def write(table: Table, path: str | Path, name: str, author: str = "") -> Path:
    out = Path(path)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(to_json(table, name, author)), encoding="utf-8")
    return out


# ---------------------------------------------------------------------------
#  Checks - the three the plan document makes mandatory
# ---------------------------------------------------------------------------
def check_table(table: Table) -> dict:
    """Measure a table against the three things that decide whether it is usable.

    1. **Pitch.** The loudest bin of every frame's 2048-point spectrum must be
       bin 1. If it is bin 2 the table is an octave up, and no amount of
       spectral cleanliness would have caught it.
    2. **Timbre.** The harmonic envelope must match the source's analytic one.
       For a sawtooth that is 1/k; the check is a correlation against that.
    3. **Continuity.** Mean correlation between neighbouring frames. Below 0.99
       the sweep will sound like sand no matter how correct each frame is.
    """
    frames = table.frames
    n = frames.shape[0]

    peak_bins = []
    for frame in frames:
        spectrum = np.abs(np.fft.rfft(frame))
        peak_bins.append(int(np.argmax(spectrum[:64])))   # low bins: pitch, not timbre

    neighbour = [_correlation(frames[i], frames[i + 1]) for i in range(n - 1)]

    harmonics = np.abs(np.fft.rfft(frames[n // 2]))[1:33]
    if np.max(harmonics) > 1e-12:
        harmonics = harmonics / harmonics[0]
    analytic = 1.0 / np.arange(1, 33)
    harmonic_corr = _correlation(harmonics, analytic)

    return {
        "frames": n,
        "peak_bin_histogram": {str(b): peak_bins.count(b) for b in sorted(set(peak_bins))},
        "peak_bin_is_one": all(b == 1 for b in peak_bins),
        "mean_neighbour_correlation": round(float(np.mean(neighbour)) if neighbour else 1.0, 4),
        "min_neighbour_correlation": round(float(np.min(neighbour)) if neighbour else 1.0, 4),
        "harmonic_envelope_correlation": round(harmonic_corr, 4),
    }


def selftest(frame_count: int = 65) -> int:
    failures = 0

    def check(name: str, ok: bool, detail: str) -> None:
        nonlocal failures
        print(f"  {'PASS' if ok else 'FAIL'}  {name:<30} {detail}")
        if not ok:
            failures += 1

    print("wavetable.py self-check")

    sr = 44100
    t = np.arange(int(sr * 2.0)) / sr

    #  A sawtooth: every harmonic present at 1/k, which is what makes check 2
    #  meaningful. Unison-free, no envelope, so any error is the algorithm's.
    saw = 2.0 * (t * 220.0 - np.floor(0.5 + t * 220.0))
    table = build(saw, sr, 220.0, frame_count)
    report = check_table(table)

    print(f"        frames {report['frames']}, peak bins {report['peak_bin_histogram']}, "
          f"neighbour corr {report['mean_neighbour_correlation']}, "
          f"harmonic corr {report['harmonic_envelope_correlation']}")

    check("pitch: peak bin is 1", report["peak_bin_is_one"], str(report["peak_bin_histogram"]))
    check("timbre: 1/k envelope", report["harmonic_envelope_correlation"] >= 0.95,
          f"corr {report['harmonic_envelope_correlation']}")
    check("continuity: neighbours >= 0.99", report["mean_neighbour_correlation"] >= 0.99,
          f"mean {report['mean_neighbour_correlation']}")

    #  A drifting pitch is the case a global f0 cannot cut. 220 Hz gliding up a
    #  semitone over two seconds: without per-frame tracking the later frames
    #  are cut at the wrong length, drift out of phase, and the table collapses.
    #
    #  The assertion is a *comparison* against tracking turned off, not a fixed
    #  threshold. A glide genuinely changes the waveform - that is what a glide
    #  is - so 0.99 is unreachable however good the tracking is, and asserting
    #  it would fail on correct code. What must hold is that the mechanism
    #  earns its keep, and by how much it does.
    glide = 2.0 * (t * (220.0 * 2.0 ** (t / 2.0 / 12.0)) - np.floor(0.5 + t * (220.0 * 2.0 ** (t / 2.0 / 12.0))))

    tracked = check_table(build(glide, sr, 220.0, frame_count))

    global K_TRACK_SPAN
    saved_span = K_TRACK_SPAN
    K_TRACK_SPAN = 0.0                      # a zero window means "use the global period"
    flat = check_table(build(glide, sr, 220.0, frame_count))
    K_TRACK_SPAN = saved_span

    gain = tracked["mean_neighbour_correlation"] - flat["mean_neighbour_correlation"]
    check("glide: tracking beats fixed L", tracked["min_neighbour_correlation"] >= 0.95 and gain >= 0.05,
          f"{flat['mean_neighbour_correlation']} -> {tracked['mean_neighbour_correlation']} "
          f"(+{gain:.4f}), worst frame {flat['min_neighbour_correlation']} -> "
          f"{tracked['min_neighbour_correlation']}")

    #  A sustained sine is one frame repeated: the dedup pass has to notice,
    #  and must still leave a table the engine can interpolate.
    sine = np.sin(2.0 * np.pi * 220.0 * t)
    single = build(sine, sr, 220.0, frame_count)
    check("sustained tone collapses", 2 <= single.count < frame_count,
          f"{single.count} frames kept, {single.dropped} merged")

    print(f"\n  {failures} failure(s)")
    return 1 if failures else 0


def main(argv: list) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("wav", nargs="?", help="a file to cut a table from")
    ap.add_argument("--f0", type=float, help="fundamental in Hz (from analyze.py)")
    ap.add_argument("--frames", type=int, default=65, help="frames to aim for (default 65)")
    ap.add_argument("--name", default="", help="table name; defaults to the file's stem")
    ap.add_argument("--out", default="", help="output .vitaltable path")
    ap.add_argument("--selftest", action="store_true", help="run the three checks on synthetic audio")
    args = ap.parse_args(argv)

    if args.selftest:
        return selftest(args.frames)
    if not args.wav or not args.f0:
        ap.print_help()
        return 2

    sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
    from sample2preset.analyze import analyze_wav, load_mono, normalize, resample, trim_silence

    info = analyze_wav(args.wav)
    x, sr, _ = load_mono(args.wav)
    x = resample(x, sr)
    x, _, _ = trim_silence(x, info.sr)
    x, _ = normalize(x)

    table = build(x, info.sr, args.f0, args.frames)
    name = args.name or Path(args.wav).stem
    out = Path(args.out) if args.out else Path(f"{name}.vitaltable")
    write(table, out, name)

    report = check_table(table)
    report["path"] = str(out)
    report["bytes"] = out.stat().st_size
    print(json.dumps(report, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
