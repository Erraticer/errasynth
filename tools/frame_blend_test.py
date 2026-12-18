"""Check the optional per-oscillator frame interpolation in disposable probes."""
from pathlib import Path
import subprocess
import sys
import tempfile

import errasynth_client as es
from harmonic_cutoff_test import read_left, component


def check(c, rate, folder):
    names = [f"osc_{i}_frame_blend" for i in (1, 2, 3)]
    assert c.hello()["capabilities"]["frameBlend"]
    assert c.get_many(names) == dict.fromkeys(names, 0)
    assert all(names[i] in row["controls"] for i, row in enumerate(c.oscillator_status()))

    def render():
        result = c.call(cmd="analyzeIsolated", seconds=1, wavDir=folder,
                        grid=dict(notes=[69], velocitiesMidi=[100]))
        x = read_left(result["renders"][0]["wav"], rate)
        return component(x, 440, rate), component(x, 880, rate)

    for i, name in enumerate(names, 1):
        p = f"osc_{i}_"
        values = {f"osc_{n}_on": int(n == i) for n in (1, 2, 3)}
        values.update({p+"wave_frame": .25, p+"random_phase": 0,
                       p+"unison_voices": 1, p+"spectral_morph_type": 0})
        c.set_many(values, strict=True)
        c.generate_harmonics(i, [1])
        c.wave_frame(i, 1, "set", revision=c.wave_frame(i, 0)["revision"],
                     insert=True, partials=[dict(bin=1, amplitude=0),
                                            dict(bin=2, amplitude=1, phaseDeg=0)])
        a, b = render()
        assert a > .01 and b < .001*a, (i, a, b)
        c.set_many({name: 1}, strict=True)
        assert c.get_many(names) == {k: int(k == name) for k in names}
        for pos in (.25, .5, .75, 1, 256):
            c.set(p+"wave_frame", pos)
            u, v = render()
            t = min(pos, 1)
            assert abs(u/a-(1-t)) < .001 and abs(v/a-t) < .001, (i, pos, u, v, a)
        c.set_many({p+"wave_frame": .25, p+"spectral_morph_type": 9,
                    p+"spectral_morph_amount": .35}, strict=True)
        on = render()
        c.set(name, 0)
        off = render()
        assert max(off) > .001 and max(abs(x-y) for x,y in zip(on,off)) < 1e-5, (on,off)
        print("PASS", rate, name, "fractional positions, held tail and spectral fallback")

    state = dict(zip(names, [1, 0, 1]))
    c.set_many(state, strict=True)
    path = str(Path(folder) / "blend.errasynth")
    c.save_preset(path, snapshot=True)
    c.set_many(dict.fromkeys(names, 0), strict=True)
    c.import_preset(path)
    assert c.get_many(names) == state


if __name__ == "__main__":
    proc = subprocess.Popen([sys.argv[1], "--pair"], stdout=subprocess.PIPE, text=True)
    try:
        label, a, b = proc.stdout.readline().split()
        assert label == "PAIR"
        for port, rate in ((a, 48000), (b, 44100)):
            with es.Client(int(port)) as client, tempfile.TemporaryDirectory() as folder:
                assert client.hello()["pid"] == proc.pid
                check(client, rate, folder)
    finally:
        proc.terminate()
        proc.wait(timeout=10)
