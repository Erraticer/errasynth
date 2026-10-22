"""Harmonic amplitudes on a steady-state segment, without period extraction.

The old ruler took one period of 48000/220 = 218.18 samples and FFT'd it.
That is a non-integer period, so every reading carried an unknown amount of
leakage and the numbers moved between runs. This one evaluates the DFT at the
exact harmonic frequencies over a long Hann-windowed segment instead: the
window's sidelobes 220 bins away from h1 are ~ -100 dB, so what is left is the
signal and nothing else.

Self-check is built in: `python harm.py --check`.
"""
import sys
import numpy as np


def read_wav_mono(path):
    """Read a mono (or first-channel) float or int wav. No scipy needed."""
    import struct

    raw = open(path, 'rb').read()
    i, ch, sr, bits, tag, data = 12, 1, 48000, 32, 3, None
    while i < len(raw) - 8:
        cid, size = raw[i:i + 4], struct.unpack('<I', raw[i + 4:i + 8])[0]
        body = raw[i + 8:i + 8 + size]
        if cid == b'fmt ':
            tag, ch, sr, _, _, bits = struct.unpack('<HHIIHH', body[:16])
        elif cid == b'data':
            data = body
        i += 8 + size + (size & 1)

    if bits == 32 and tag == 3:
        a = np.frombuffer(data, dtype='<f4').astype(np.float64)
    elif bits == 16:
        a = np.frombuffer(data, dtype='<i2').astype(np.float64) / 32768.0
    elif bits == 32 and tag == 1:
        a = np.frombuffer(data, dtype='<i4').astype(np.float64) / 2147483648.0
    elif bits == 24:
        b = np.frombuffer(data, dtype=np.uint8).reshape(-1, 3).astype(np.int32)
        v = b[:, 0] | (b[:, 1] << 8) | (b[:, 2] << 16)
        v = np.where(v >= 0x800000, v - 0x1000000, v)
        a = v.astype(np.float64) / 8388608.0
    else:
        raise SystemExit('unsupported wav: tag %d / %d bits' % (tag, bits))

    if ch > 1:
        a = a[:len(a) // ch * ch].reshape(-1, ch).mean(axis=1)
    return a, float(sr)


def harmonics(x, sr, f0, t0=0.40, dur=1.00, count=24):
    """|DFT| at f0, 2*f0, ... over x[t0 : t0+dur], Hann windowed.

    Returns (levels_db_relative_to_h1, abs_amplitudes).
    The Hann window costs a factor of 2 in amplitude, applied equally to every
    harmonic, so the relative reading is unaffected.
    """
    a = int(round(t0 * sr))
    n = int(round(dur * sr))
    if a < 0 or a + n > len(x):
        raise SystemExit('segment out of range: need %.2fs of audio, have %.2fs'
                         % (t0 + dur, len(x) / sr))
    seg = x[a:a + n].copy()
    seg -= seg.mean()

    w = np.hanning(n)
    t = np.arange(n) / sr
    amps = np.empty(count + 1)
    amps[0] = 0.0
    for k in range(1, count + 1):
        c = np.cos(2.0 * np.pi * k * f0 * t)
        s = np.sin(2.0 * np.pi * k * f0 * t)
        re = np.dot(seg * w, c)
        im = np.dot(seg * w, s)
        amps[k] = 2.0 * np.hypot(re, im) / (w.sum() / 2.0)
    rel = 20.0 * np.log10(np.maximum(amps[1:], 1e-30) / max(amps[1], 1e-30))
    return rel, amps[1:]


def report(path, f0=220.0, count=16, t0=0.40, dur=1.00):
    x, sr = read_wav_mono(path)
    rel, amps = harmonics(x, sr, f0, t0, dur, count)
    print('%-28s f0=%g  h1=%8.5f  crest(seg)=%.2f'
          % (path.split('/')[-1], f0, amps[0],
             np.abs(x[int(t0 * sr):int((t0 + dur) * sr)]).max()
             / np.sqrt((x[int(t0 * sr):int((t0 + dur) * sr)] ** 2).mean())))
    print('   ' + ' '.join('h%d:%+.1f' % (k + 1, rel[k]) for k in range(count)))
    return rel


def check():
    """A clean sine has no harmonics; a known two-tone has a known ratio."""
    sr = 48000.0
    n = int(2.5 * sr)
    t = np.arange(n) / sr
    for f0 in (220.0, 219.995, 220.005):
        x = 0.05 * np.sin(2 * np.pi * f0 * t)
        rel, _ = harmonics(x, sr, 220.0, 0.4, 1.0, 8)
        print('sine f0=%-8.3f  h2..h8: %s' % (f0, ' '.join('%+.0f' % v for v in rel[1:])))
    #  h1 + h8 equal by construction: the reading must be 0.0 for both
    x = 0.25 * (np.sin(2 * np.pi * 220 * t) + np.sin(2 * np.pi * 1760 * t))
    rel, _ = harmonics(x, sr, 220.0, 0.4, 1.0, 16)
    print('h1+h8 equal     h2..h8: %s' % (' '.join('%+.1f' % v for v in rel[1:])))
    #  a deliberate -10 dB/oct tilt, to prove the ruler reports tilt at all
    x = sum((10 ** (-10 * np.log2(k) / 20)) * np.sin(2 * np.pi * 220 * k * t)
            for k in range(1, 17))
    x = 0.2 * x / np.abs(x).max()
    rel, _ = harmonics(x, sr, 220.0, 0.4, 1.0, 16)
    print('synthetic -10dB/oct h2..h8: %s' % (' '.join('%+.1f' % v for v in rel[1:8])))


if __name__ == '__main__':
    if len(sys.argv) > 1 and sys.argv[1] == '--check':
        check()
    elif len(sys.argv) > 1:
        f0 = float(sys.argv[2]) if len(sys.argv) > 2 else 220.0
        cnt = int(sys.argv[3]) if len(sys.argv) > 3 else 16
        report(sys.argv[1], f0, cnt)
    else:
        print(__doc__)
