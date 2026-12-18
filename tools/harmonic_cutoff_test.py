"""Regression for the passthrough FFT cutoff. Only launches disposable probes.

Run python tools/harmonic_cutoff_test.py PATH_TO_ErraAgentProbe [--output FILE].
Use --standard-only to compare older probes without --pair-high.
"""
import argparse
import array
import cmath
import json
import math
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

import errasynth_client as es


def read_left(path, rate):
    data = Path(path).read_bytes()
    assert data[:4] == b"RIFF" and data[8:12] == b"WAVE"
    offset = 12
    chunks = {}
    while offset + 8 <= len(data):
        name, length = struct.unpack_from("<4sI", data, offset)
        offset += 8
        chunks[name] = data[offset:offset + length]
        offset += length + length % 2
    fmt, channels, actual, _, _, bits = struct.unpack_from("<HHIIHH", chunks[b"fmt "])
    assert (fmt, channels, actual, bits) == (3, 2, rate, 32)
    samples = array.array("f", chunks[b"data"])
    if sys.byteorder != "little":
        samples.byteswap()
    assert len(samples) == 2 * rate and all(map(math.isfinite, samples))
    return samples[rate::2]


def component(samples, hz, rate):
    # The second half-second contains an integer number of cycles for
    # all test frequencies. No fractional-bin interpolation is needed.
    step = cmath.exp(-2j * math.pi * hz / rate)
    value = 0j
    for sample in samples:
        value = value * step + sample
    return abs(value) * 2 / len(samples)


def measure(client, rate, folder, factor):
    pitch = 3520  # MIDI 105
    # SynthOscillator::getPhaseIncAdjustment keeps the oscillator cutoff
    # in the 44.1/48 kHz family even when the host rate doubles.
    reference_rate = rate // 2 if rate >= 88200 else rate
    cutoff = reference_rate // (2 * pitch)
    rejected = cutoff + 1
    # At double host rates the rejected partial is directly observable.
    stop_hz = min(rejected * pitch, rate - rejected * pitch)
    client.set_many({"oversampling": int(math.log2(factor)), "osc_1_random_phase": 0,
                     "osc_1_unison_voices": 1, "osc_1_distortion_type": 0}, strict=True)
    # An allowed partial immediately below Nyquist at 1x must survive.
    # Also include a low partial inside the decimator passband at every rate.
    spectrum = [0.0] * rejected
    spectrum[0], spectrum[1], spectrum[cutoff - 1], spectrum[-1] = 1, .25, .125, .125
    client.generate_harmonics(1, spectrum)
    batch = client.call(cmd="analyzeIsolated", seconds=1, wavDir=folder,
                        grid=dict(notes=[105], velocitiesMidi=[100]))
    assert batch["sampleRate"] == rate and batch["warmupDiscarded"]
    x = read_left(batch["renders"][0]["wav"], rate)
    base = component(x, pitch, rate)
    assert base > .01

    def db(hz):
        return 20 * math.log10(max(component(x, hz, rate) / base, 1e-12))

    return dict(rate=rate, factor=factor, cutoff=cutoff, stopHz=stop_hz,
                stopDb=db(stop_hz), lastLegalDb=db(cutoff * pitch), secondDb=db(2 * pitch))


def run(binary, standard):
    rows = []
    pairs = [("--pair", (48000, 44100))]
    if not standard:
        pairs.append(("--pair-high", (96000, 88200)))
    for option, rates in pairs:
        proc = subprocess.Popen([binary, option], stdout=subprocess.PIPE, text=True)
        try:
            parts = proc.stdout.readline().split()
            assert len(parts) == 3 and parts[0] == "PAIR", "Use an updated ErraAgentProbe"
            with tempfile.TemporaryDirectory() as folder:
                for port, rate in zip(parts[1:], rates):
                    with es.Client(int(port)) as client:
                        assert client.hello()["pid"] == proc.pid
                        for factor in (1, 2, 4, 8):
                            row = measure(client, rate, folder, factor)
                            rows.append(row)
                            print(rate, factor, "stop / last legal / second dBc",
                                  *(round(row[k], 2) for k in ("stopDb", "lastLegalDb", "secondDb")))
        finally:
            proc.terminate()
            proc.wait(timeout=10)
    return rows


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("probe")
    parser.add_argument("--standard-only", action="store_true")
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    rows = run(args.probe, args.standard_only)
    if args.output:
        args.output.write_text(json.dumps(rows, indent=2), encoding="utf-8")
    for row in rows:
        assert abs(row["secondDb"] - 20 * math.log10(.25)) < .5, row
        assert abs(row["lastLegalDb"] - 20 * math.log10(.125)) < .5, row
        assert row["stopDb"] < -80, row
    print("PASS oscillator spectral cutoff and in-band partials")

