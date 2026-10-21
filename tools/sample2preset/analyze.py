"""The numbers a recording has to give up before it can become a patch.

Why this is hand-rolled
-----------------------
numpy + scipy only. `librosa` / `torch` / `aubio` would each buy one function
and cost a dependency the user has to have installed, and every one of them
carries its own idea of what "pitch" and "spectral centroid" mean - which is
exactly the trap this module exists to avoid: the numbers here are compared
against `ErraSynth`'s own `analyze` command, so they have to be the *same*
numbers, not better ones.

The C++ side is the reference and is reproduced term for term:

    band edges   8 log bands, 40 Hz .. Nyquist        PluginProcessor.cpp:2752
    spectrum     Hann window (2*pi*i/(N-1)), N = 2048  PluginProcessor.cpp:2925
    window pick  the loudest 2048 samples, stride N/4  PluginProcessor.cpp:2907
    band level   10*log10(band_power / total_power)    PluginProcessor.cpp:2971
    centroid     sum(bin_hz * power) / total_power     PluginProcessor.cpp:2947
    attack       first 1 ms hop at >= 50% of the       PluginProcessor.cpp:2891
                 loudest 1 ms hop
    settled      everything after min(n/4, 250 ms)     PluginProcessor.cpp:2801

Two things are deliberately *not* the same as the C++ side, because the C++
side measures a rendered patch and this one measures a file:

  * f0 and periodicity have no C++ counterpart - `analyze` never needs them,
    the preset builder does. They follow the autcorrelation rule in the plan
    document, including the "first peak, not global peak" fix that stops a
    220 Hz sawtooth from reading as 110 Hz.
  * the source is resampled to 44100 and trimmed, because a sample pack is
    whatever the pack says it is and a preset is not.
"""

from __future__ import annotations

import argparse
import json
import math
import sys
from dataclasses import asdict, dataclass, field

import numpy as np
from scipy.io import wavfile
from scipy.signal import resample_poly

# ---- constants that mirror the C++ side -----------------------------------
SR = 44100                 # resample target, matches the engine's usual rate
K_FFT_SIZE = 2048          # kAnalysisFftSize
K_BANDS = 8                # kAnalysisBands
K_BAND_LOW = 40.0
K_SETTLE_S = 0.25          # the first 250 ms are skipped by every statistic
K_SETTLE_FRACTION = 0.25

# ---- constants that are this module's own ---------------------------------
K_F0_MIN = 40.0
K_F0_MAX = 2000.0
K_TRIM_DB = -50.0          # the silence gate
K_TRIM_MARGIN_S = 0.05
K_PEAK_TARGET = 10.0 ** (-1.0 / 20.0)   # -1 dBFS
K_PERIODIC_L1 = 0.45       # at or above: a wavetable can be cut from it
K_PERIODIC_WEAK = 0.30     # between weak and L1: L1, but reported as unsure
K_ENV_HOP_S = 0.020
K_FIRST_PEAK_RATIO = 0.90  # of the global autocorrelation peak


@dataclass
class Analysis:
    """Everything a preset builder needs from one file, and nothing else."""

    path: str = ""
    source_sr: int = 0
    source_channels: int = 0
    source_seconds: float = 0.0

    sr: int = SR
    samples: int = 0
    trimmed_seconds: float = 0.0
    trim_start_s: float = 0.0
    normalized_gain_db: float = 0.0
    dc_mean: float = 0.0

    f0_hz: float = 0.0
    periodicity: float = 0.0
    midi_note: int = -1

    attack_ms: float = 0.0          # C++ definition: 50% of the loudest 1 ms
    attack_10_90_ms: float = 0.0    # shape only, not compared with analyze
    decay_db_per_s: float = 0.0
    sustain_ratio: float = 0.0
    release_ms: float = 0.0

    rms_db: float = -200.0          # from the settled region, like analyze
    rms_db_full: float = -200.0     # the whole trimmed file
    peak_db: float = -200.0         # settled, so it pairs with rms_db
    peak_db_full: float = -200.0    # the whole trimmed file
    crest_db: float = 0.0           # peak_db - rms_db, both settled

    centroid_hz: float = 0.0
    bands_db: list = field(default_factory=lambda: [-200.0] * K_BANDS)

    def branch(self) -> str:
        """Which way the builder should go, spelled as one word."""
        if self.periodicity >= K_PERIODIC_L1:
            return "L1"
        if self.periodicity >= K_PERIODIC_WEAK:
            return "L1-weak"
        return "L0"

    def as_dict(self) -> dict:
        d = asdict(self)
        d["branch"] = self.branch()
        return d


# ---------------------------------------------------------------------------
#  I/O
# ---------------------------------------------------------------------------
def load_mono(path: str) -> tuple[np.ndarray, int, int]:
    """Read any wav the format manager can open, as float64 mono at its own rate.

    scipy's reader returns the file's own dtype, so an int16 file arrives as
    int16 and a float file as float32. Both are scaled to -1..1 here rather
    than downstream, because every measurement below assumes that range.
    """
    sr, data = wavfile.read(path)

    if data.dtype == np.uint8:
        x = (data.astype(np.float64) - 128.0) / 128.0
    elif np.issubdtype(data.dtype, np.integer):
        x = data.astype(np.float64) / float(np.iinfo(data.dtype).max)
    else:
        x = data.astype(np.float64)

    channels = 1 if x.ndim == 1 else int(x.shape[1])
    mono = x if x.ndim == 1 else x.mean(axis=1)
    return np.ascontiguousarray(mono), int(sr), channels


def resample(x: np.ndarray, sr: int, target: int = SR) -> np.ndarray:
    if sr == target:
        return x
    g = math.gcd(int(sr), int(target))
    return resample_poly(x, target // g, int(sr) // g)


# ---------------------------------------------------------------------------
#  Trim and level
# ---------------------------------------------------------------------------
def trim_silence(x: np.ndarray, sr: int,
                 floor_db: float = K_TRIM_DB) -> tuple[np.ndarray, int, int]:
    """Cut head and tail silence, keeping `K_TRIM_MARGIN_S` of it on each end.

    A window gate rather than a sample gate: one sample above the threshold in
    a noisy take is not the start of the sound, and picking it would leave the
    whole tail in place.

    Returns (trimmed, trim_start, onset). `onset` is where the sound actually
    begins *inside* the returned array - the margin kept on the front is there
    so a table cut does not start mid-attack, and it must not leak into the
    attack reading. Measured before it was separated: a 330 Hz hit behind
    300 ms of silence reported 50.88 ms of attack, which is exactly the margin
    and not the attack at all.
    """
    if len(x) == 0:
        return x, 0, 0

    hop = max(1, int(round(sr * 0.010)))
    frames = len(x) // hop
    if frames < 2:
        return x, 0, 0

    rms = np.sqrt(np.mean(x[: frames * hop].reshape(frames, hop) ** 2, axis=1))
    gate = 10.0 ** (floor_db / 20.0)
    above = np.nonzero(rms >= gate)[0]

    if len(above) == 0:
        return x, 0, 0

    first = int(above[0]) * hop
    margin = int(sr * K_TRIM_MARGIN_S)
    start = max(0, first - margin)
    end = min(len(x), (int(above[-1]) + 1) * hop + margin)
    return x[start:end], start, first - start


def normalize(x: np.ndarray) -> tuple[np.ndarray, float]:
    peak = float(np.max(np.abs(x))) if len(x) else 0.0
    if peak <= 1e-9:
        return x, 0.0
    gain = K_PEAK_TARGET / peak
    return x * gain, 20.0 * math.log10(gain)


# ---------------------------------------------------------------------------
#  f0
# ---------------------------------------------------------------------------
def _autocorrelation(x: np.ndarray) -> np.ndarray:
    """Normalised autocorrelation, computed through the FFT.

    `np.correlate` is O(n^2): on 88k samples (2 s at 44100) it takes tens of
    seconds, which is the difference between a tool and a hang.
    """
    n = len(x)
    if n < 4:
        return np.zeros(n)

    size = 1 << int(math.ceil(math.log2(2 * n)))
    spec = np.fft.rfft(x, size)
    r = np.fft.irfft(spec * np.conj(spec), size)[:n]

    if r[0] <= 0.0:
        return np.zeros(n)
    return r / r[0]


def estimate_f0(x: np.ndarray, sr: int) -> tuple[float, float]:
    """Return (f0_hz, periodicity).

    The trap this exists to dodge, measured before it was written down: a
    periodic signal has an autocorrelation peak at *every* multiple of its
    period, and the peak at 2x lag is often the taller one. Taking argmax read
    a 220 Hz sawtooth as 110 Hz - a 50% error, one octave down, and the whole
    wavetable then comes out an octave flat. So: find the global peak, then
    scan from the shortest lag upwards and take the *first* local maximum that
    reaches 0.9 of it.
    """
    r = _autocorrelation(x)
    if len(r) < 8:
        return 0.0, 0.0

    lo = max(2, int(math.floor(sr / K_F0_MAX)))
    hi = min(len(r) - 2, int(math.ceil(sr / K_F0_MIN)))
    if hi <= lo + 2:
        return 0.0, 0.0

    seg = r[lo : hi + 1]
    best = float(np.max(seg))
    if best <= 1e-6:
        return 0.0, 0.0

    threshold = K_FIRST_PEAK_RATIO * best
    for i in range(1, len(seg) - 1):
        if seg[i] >= threshold and seg[i] >= seg[i - 1] and seg[i] >= seg[i + 1]:
            return _refine(seg, i, lo, sr)

    return _refine(seg, int(np.argmax(seg)), lo, sr)


def _refine(seg: np.ndarray, i: int, lo: int, sr: int) -> tuple[float, float]:
    """Parabolic interpolation across the peak, so lag is not quantised to a sample.

    At 220 Hz one lag step is 0.5% of the period, which is already the error
    budget the acceptance line asks for - without this the check would pass or
    fail on rounding.
    """
    y0 = float(seg[i - 1]) if i > 0 else 0.0
    y1 = float(seg[i])
    y2 = float(seg[i + 1]) if i + 1 < len(seg) else 0.0

    denom = y0 - 2.0 * y1 + y2
    delta = 0.0 if abs(denom) < 1e-12 else 0.5 * (y0 - y2) / denom
    delta = float(np.clip(delta, -0.5, 0.5))

    lag = lo + i + delta
    if lag <= 0.0:
        return 0.0, 0.0
    return sr / lag, float(np.clip(y1, 0.0, 1.0))


def nearest_midi(f0_hz: float) -> int:
    """The note whose pitch is closest to `f0_hz`, so a patch can be played at
    its own root rather than at whatever C3 happens to mean."""
    if f0_hz <= 0.0:
        return -1
    return int(np.clip(round(69.0 + 12.0 * math.log2(f0_hz / 440.0)), 0, 127))


# ---------------------------------------------------------------------------
#  Envelope
# ---------------------------------------------------------------------------
def envelope_stats(x: np.ndarray, sr: int) -> dict:
    """Attack / decay / sustain / release, measured the way C++ measures attack.

    `attack_ms` is the comparable number: first 1 ms hop that reaches half the
    loudest 1 ms hop, exactly what `analyze` reports for a rendered patch. The
    10%-to-90% figure is reported beside it because it describes the *shape*,
    and a shape is what a user hears when they say the attack is "too slow" -
    but it is never the value the report compares.
    """
    hop = max(1, int(round(sr * 0.001)))
    frames = len(x) // hop
    out = {"attack_ms": 0.0, "attack_10_90_ms": 0.0,
           "decay_db_per_s": 0.0, "sustain_ratio": 0.0, "release_ms": 0.0}

    if frames < 4:
        return out

    env = np.sqrt(np.mean(x[: frames * hop].reshape(frames, hop) ** 2, axis=1))
    loudest = float(np.max(env))
    if loudest <= 1e-9:
        return out

    above_half = np.nonzero(env >= loudest * 0.5)[0]
    out["attack_ms"] = float(above_half[0]) * hop / sr * 1000.0

    lo10 = np.nonzero(env >= loudest * 0.10)[0]
    if len(lo10):
        i10 = int(lo10[0])
        above90 = np.nonzero(env[i10:] >= loudest * 0.90)[0]
        if len(above90):
            out["attack_10_90_ms"] = float(above90[0]) * hop / sr * 1000.0

    # Sustain and decay off the 20 ms envelope, which is the scale a decay
    # actually lives on - on 1 ms hops an exponential tail is pure noise.
    ehop = max(1, int(round(sr * K_ENV_HOP_S)))
    eframes = len(x) // ehop
    if eframes >= 4:
        eenv = np.sqrt(np.mean(x[: eframes * ehop].reshape(eframes, ehop) ** 2, axis=1))
        peak_i = int(np.argmax(eenv))
        peak_v = float(eenv[peak_i])

        if peak_v > 1e-9:
            #  Decay: how fast it falls to a tenth of its peak, in dB per second.
            #  Measured to -20 dB rather than fitted, because a two-point
            #  definition is what a user means by "how long is the tail" and it
            #  stays finite on material that never fully decays - a pad simply
            #  reports a small number instead of a fit that diverges.
            above10 = np.nonzero(eenv[peak_i:] >= peak_v * 0.10)[0]
            span = int(above10[-1]) if len(above10) else 0
            if span > 0:
                out["decay_db_per_s"] = 20.0 / (span * K_ENV_HOP_S)

            tail = eenv[max(0, int(eframes * 0.8)) :]
            if len(tail):
                out["sustain_ratio"] = float(np.clip(np.median(tail) / peak_v, 0.0, 1.0))

            #  Release: from the last moment the envelope is above 10% of the
            #  sustain level to the end of the file.
            floor = max(float(np.median(tail)) if len(tail) else 0.0, 1e-9) * 0.10
            last_above = np.nonzero(eenv >= floor)[0]
            if len(last_above):
                out["release_ms"] = float(eframes - 1 - int(last_above[-1])) * K_ENV_HOP_S * 1000.0

    return out


# ---------------------------------------------------------------------------
#  Spectrum - reproduced from PluginProcessor.cpp
# ---------------------------------------------------------------------------
def band_edges(sr: int) -> list:
    """8 log-spaced edges from 40 Hz to Nyquist. Same formula as C++:2757."""
    low = K_BAND_LOW
    high = max(low * 2.0, sr * 0.5)
    return [low * (high / low) ** (i / K_BANDS) for i in range(K_BANDS + 1)]


def spectrum(x: np.ndarray, sr: int) -> tuple[float, list]:
    """(centroid_hz, bands_db) measured on the loudest 2048-sample window.

    Loudest rather than whole-file: a whole-file average mixes the attack into
    the tail and reports a brightness that belongs to neither, and the C++ side
    has already made this choice for every rendered patch. Comparing the two
    therefore only works if the same window is picked on both sides.
    """
    n = len(x)
    size = min(K_FFT_SIZE, n)
    if size < 32:
        return 0.0, [-200.0] * K_BANDS

    settle = int(min(n // 4, round(sr * K_SETTLE_FRACTION)))
    first = settle if settle + size <= n else 0
    stride = max(1, size // 4)

    best, best_energy = 0, -1.0
    for start in range(first, n - size + 1, stride):
        window = x[start : start + size]
        energy = float(np.dot(window, window))
        if energy > best_energy:
            best_energy, best = energy, start

    # Hann with /(N-1), which is what the C++ window uses - the difference from
    # the usual /N is a fraction of a percent of the window and still shifts a
    # band edge measurement enough to matter when the goal is a 3 dB agreement.
    taper = 0.5 - 0.5 * np.cos(2.0 * np.pi * np.arange(size) / max(1, size - 1))
    frame = x[best : best + size] * taper

    power = np.abs(np.fft.rfft(frame)) ** 2
    bins = size // 2 + 1
    power = power[:bins]
    total = float(np.sum(power))

    centroid = 0.0
    if total > 1e-12:
        bin_hz = sr / float(size)
        centroid = float(np.sum(np.arange(bins) * bin_hz * power) / total)

    edges = band_edges(sr)
    hz = np.arange(bins) * (sr / float(size))
    bands = []
    for i in range(K_BANDS):
        lo, hi = edges[i], edges[i + 1]
        inside = (hz >= lo) & ((hz <= hi) if i == K_BANDS - 1 else (hz < hi))
        band = float(np.sum(power[inside]))
        bands.append(10.0 * math.log10(max(band, 1e-12) / total) if total > 1e-12 else -200.0)

    return centroid, bands


# ---------------------------------------------------------------------------
#  The one entry point
# ---------------------------------------------------------------------------
def analyze_wav(path: str) -> Analysis:
    x, sr_in, channels = load_mono(path)
    seconds_in = len(x) / float(sr_in) if sr_in else 0.0

    x = resample(x, sr_in)
    x, trim_start, onset = trim_silence(x, SR)
    x, gain_db = normalize(x)

    settled = int(min(len(x) // 4, round(SR * K_SETTLE_FRACTION)))
    tail = x[settled:] if len(x) > settled else x
    rms = float(np.sqrt(np.mean(tail ** 2))) if len(tail) else 0.0
    rms_full = float(np.sqrt(np.mean(x ** 2))) if len(x) else 0.0
    #  Settled peak, matching the C++ analyser and the `analyze` command, which
    #  both report level over the same window as rms. The whole-file peak is kept
    #  as its own field: for a decaying hit the two differ by several dB, and a
    #  crest factor computed from mismatched windows is not a crest factor.
    peak = float(np.max(np.abs(tail))) if len(tail) else 0.0
    peak_full = float(np.max(np.abs(x))) if len(x) else 0.0

    def db(v: float) -> float:
        return 20.0 * math.log10(v) if v > 1e-9 else -200.0

    f0, periodicity = estimate_f0(x, SR)
    centroid, bands = spectrum(x, SR)
    #  Attack is measured from the sound, not from the margin kept in front of it.
    env = envelope_stats(x[onset:] if onset < len(x) else x, SR)

    return Analysis(
        path=str(path),
        source_sr=sr_in,
        source_channels=channels,
        source_seconds=round(seconds_in, 4),
        samples=int(len(x)),
        trimmed_seconds=round(len(x) / float(SR), 4),
        trim_start_s=round(trim_start / float(SR), 4),
        normalized_gain_db=round(gain_db, 3),
        dc_mean=round(float(np.mean(x)) if len(x) else 0.0, 6),
        f0_hz=round(f0, 3),
        periodicity=round(periodicity, 4),
        midi_note=nearest_midi(f0),
        attack_ms=round(env["attack_ms"], 2),
        attack_10_90_ms=round(env["attack_10_90_ms"], 2),
        decay_db_per_s=round(env["decay_db_per_s"], 2),
        sustain_ratio=round(env["sustain_ratio"], 3),
        release_ms=round(env["release_ms"], 1),
        rms_db=round(db(rms), 2),
        rms_db_full=round(db(rms_full), 2),
        peak_db=round(db(peak), 2),
        peak_db_full=round(db(peak_full), 2),
        crest_db=round(db(peak) - db(rms), 2),
        centroid_hz=round(centroid, 1),
        bands_db=[round(b, 2) for b in bands],
    )


# ---------------------------------------------------------------------------
#  Self-check - the four signals the plan document names
# ---------------------------------------------------------------------------
def _tone(freq: float, seconds: float = 2.0, kind: str = "sine") -> np.ndarray:
    t = np.arange(int(SR * seconds)) / SR
    if kind == "sine":
        return np.sin(2.0 * np.pi * freq * t)
    if kind == "saw":
        return 2.0 * (t * freq - np.floor(0.5 + t * freq))
    if kind == "square":
        return np.sign(np.sin(2.0 * np.pi * freq * t))
    raise ValueError(kind)


def selftest() -> int:
    failures = 0

    def check(name: str, ok: bool, detail: str) -> None:
        nonlocal failures
        print(f"  {'PASS' if ok else 'FAIL'}  {name:<28} {detail}")
        if not ok:
            failures += 1

    print("analyze.py self-check")

    #  The one the plan document calls the regression: 220 Hz must not read 110.
    for freq in (55.0, 110.0, 220.0, 440.0):
        x = _tone(freq, kind="saw")
        f0, periodicity = estimate_f0(x, SR)
        err = abs(f0 - freq) / freq * 100.0
        check(f"saw {freq:.0f} Hz", err <= 1.0 and periodicity > 0.5,
              f"read {f0:.2f} Hz ({err:.2f}% off), periodicity {periodicity:.3f}")

    x = _tone(440.0, kind="sine")
    f0, _ = estimate_f0(x, SR)
    check("sine 440 Hz", abs(f0 - 440.0) / 440.0 <= 0.005, f"read {f0:.2f} Hz")

    #  Noise cannot be periodic, and this is what sends it down the L0 branch.
    rng = np.random.default_rng(7)
    noise = rng.normal(0.0, 0.3, SR * 2)
    _, periodicity = estimate_f0(noise, SR)
    check("white noise is not periodic", periodicity < 0.30, f"periodicity {periodicity:.3f}")

    #  An exponential decay: attack must be fast and the envelope must decay.
    t = np.arange(int(SR * 1.5)) / SR
    hit = np.sin(2.0 * np.pi * 220.0 * t) * np.exp(-t * 4.0)
    env = envelope_stats(hit, SR)
    check("decaying hit", env["attack_ms"] < 30.0 and env["decay_db_per_s"] > 0.0,
          f"attack {env['attack_ms']:.1f} ms, decay {env['decay_db_per_s']:.1f} dB/s")

    #  The band edges must be the C++ ones, or the two descriptors never meet.
    edges = band_edges(SR)
    check("band edges", abs(edges[0] - 40.0) < 1e-9 and abs(edges[-1] - SR / 2) < 1.0,
          f"{edges[0]:.1f} .. {edges[-1]:.1f} Hz")

    #  A sine at 440 must put its energy in one band and nowhere else.
    centroid, bands = spectrum(_tone(440.0, kind="sine"), SR)
    loudest = int(np.argmax(bands))
    check("sine lands in one band", abs(centroid - 440.0) < 60.0 and bands[loudest] > -6.0,
          f"centroid {centroid:.0f} Hz, band {loudest + 1} at {bands[loudest]:.1f} dB")

    print(f"\n  {failures} failure(s)")
    return 1 if failures else 0


def main(argv: list) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("wav", nargs="?", help="a file to measure")
    ap.add_argument("--selftest", action="store_true", help="measure four synthetic signals")
    args = ap.parse_args(argv)

    if args.selftest:
        return selftest()
    if not args.wav:
        ap.print_help()
        return 2

    print(json.dumps(analyze_wav(args.wav).as_dict(), indent=2, ensure_ascii=False))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
