"""Check the optional per-oscillator frame interpolation in disposable probes."""
import json
from pathlib import Path
from unittest.mock import patch
import subprocess
import sys
import tempfile
import time

import errasynth_client as es
import errasynth_mcp as mcp
from harmonic_cutoff_test import read_left, component


def check(c, rate, folder):
    names = [f"osc_{i}_frame_blend" for i in (1, 2, 3)]
    assert c.hello()["capabilities"]["frameBlend"]
    assert c.get_many(names) == dict.fromkeys(names, 0)
    assert all(names[i] in row["controls"] for i, row in enumerate(c.oscillator_status()))

    def selection(prefix, mode, position, tail=False):
        reply = c.readout(prefix+"wave_frame")
        frame = reply["sourceFrame"]
        assert "sourceFrameUnavailable" not in reply
        assert frame["mode"] == mode and abs(frame["position"] - position) < 1e-5, reply
        assert frame["heldTail"] is tail, reply
        assert frame["frames"] >= 1 and reply["raw"] == c.get(prefix+"wave_frame"), reply
        return frame["frames"]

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
        generated = c.generate_harmonics(i, [1])
        assert generated["keyframes"] == generated["renderedFrames"] == selection(p, "single", 0, True) == 1
        edit = c.wave_frame(i, 1, "set", revision=c.wave_frame(i, 0)["revision"],
                     insert=True, partials=[dict(bin=1, amplitude=0),
                                            dict(bin=2, amplitude=1, phaseDeg=0)])
        frames = selection(p, "stepped", 0)
        assert edit["renderedFrames"] == c.wave_frame(i, 1)["renderedFrames"] == frames == 2
        a, b = render()
        assert a > .01 and b < .001*a, (i, a, b)
        c.set_many({name: 1}, strict=True)
        assert c.get_many(names) == {k: int(k == name) for k in names}
        for pos in (.25, .5, .75, 1, 256):
            c.set(p+"wave_frame", pos)
            selection(p, "blend", min(pos, frames-1), pos > frames-1)
            u, v = render()
            t = min(pos, 1)
            assert abs(u/a-(1-t)) < .001 and abs(v/a-t) < .001, (i, pos, u, v, a)
        c.set_many({p+"wave_frame": .25, p+"spectral_morph_type": 9,
                    p+"spectral_morph_amount": .35}, strict=True)
        selection(p, "spectral", 0)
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


def check_motion(live, sibling, folder):
    """The pair probe renders the first instance while the second stays idle."""
    name = "osc_1_wave_frame"
    live.set_many({name: 1.25, "osc_1_on": 1, "osc_1_frame_blend": 1,
                   "osc_1_spectral_morph_type": 0}, strict=True)
    live.mod_connect("lfo_1", name, amount=.4, bipolar=False)
    live.mod_connect("lfo_1", "osc_2_wave_frame", amount=.2, bipolar=False)

    def scan(last):
        observed = []
        deadline = time.monotonic() + 2
        while time.monotonic() < deadline:
            reply = live.readout(name)
            frame = reply["sourceFrame"]
            value = reply["driven"]
            assert abs(reply["raw"] - 1.25) < 1e-5, reply
            assert frame["frames"] == last + 1 and frame["mode"] == ("blend" if last else "single"), reply
            assert frame["heldTail"] == (value > last), reply
            assert abs(frame["position"] - min(last, max(value, 0))) < 1e-5, reply
            observed.append(value)
            if len(observed) >= 8 and max(observed) - min(observed) > 5:
                if last == 0 or min(observed) < last < max(observed):
                    return
            time.sleep(.012)
        raise AssertionError((last, min(observed), max(observed)))

    live.generate_harmonics(1, [1])
    live.note_on(61)
    scan(0)
    live.wave_frame(1, 48, "set", revision=live.wave_frame(1, 0)["revision"], insert=True,
                    partials=[dict(bin=2, amplitude=.7)])
    scan(48)

    def observe(ms):
        with patch.object(mcp, "get_client", return_value=live):
            reply = json.loads(mcp.tool_readout({"name": name, "windowMs": ms}))
        assert reply["sourceFrame"]["frames"] == 49
        window = reply["frameWindow"]
        assert window["rawRange"] == [1.25, 1.25] and "incomplete" not in window, reply
        return window

    active = observe(1500)
    assert active["drivenRange"][0] < 48 < active["drivenRange"][1], active
    assert active["positionRange"][1] == 48 and 0 < active["heldTailSamples"] < active["frameSamples"], active
    live.mod_set("lfo_1", name, bypass=True)
    try:
        time.sleep(.15)
        bypassed = observe(250)
        assert bypassed["positionRange"] == [1.25, 1.25] and bypassed["heldTailSamples"] == 0, bypassed
        assert any(r["destination"] == "osc_2_wave_frame" and not r["bypass"] for r in live.mod_list())
    finally:
        live.mod_set("lfo_1", name, bypass=False)
    scan(48)
    print("PASS observed short-table tail, bypass and resumed motion")
    table = live.oscillator_status()[0]
    routes = live.mod_list()
    assert len([r for r in routes if r["source"] == "lfo_1"]) == 2
    path = str(Path(folder) / "motion.errasynth")
    live.save_preset(path, snapshot=True)
    live.generate_harmonics(1, [1])
    scan(0)
    sibling.import_preset(path)
    assert sibling.oscillator_status()[0] == table and sibling.mod_list() == routes
    assert sibling.readout(name)["sourceFrame"]["position"] == 1.25
    assert live.readout(name)["sourceFrame"]["frames"] == 1
    live.import_preset(path)
    live.note_on(61)
    scan(48)
    assert live.oscillator_status()[0] == table and live.mod_list() == routes
    live.all_notes_off()
    print("PASS shared LFO, live table resize, tail crossing, snapshot and idle sibling")


if __name__ == "__main__":
    proc = subprocess.Popen([sys.argv[1], "--pair"], stdout=subprocess.PIPE, text=True)
    try:
        label, a, b = proc.stdout.readline().split()
        assert label == "PAIR"
        for port, rate in ((a, 48000), (b, 44100)):
            with es.Client(int(port)) as client, tempfile.TemporaryDirectory() as folder:
                assert client.hello()["pid"] == proc.pid
                check(client, rate, folder)
        with es.Client(int(a)) as live, es.Client(int(b)) as sibling, tempfile.TemporaryDirectory() as folder:
            assert live.hello()["pid"] == sibling.hello()["pid"] == proc.pid
            check_motion(live, sibling, folder)
    finally:
        proc.terminate()
        proc.wait(timeout=10)
