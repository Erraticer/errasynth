"""Check the last wavetable position through disposable probes and real renders."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import time

import errasynth_client as es
import errasynth_mcp as mcp
from harmonic_cutoff_test import component, read_left


def refused(fn, code=None):
    try:
        fn()
    except es.ErraSynthError as exc:
        assert code is None or exc.code == code, exc
        return
    raise AssertionError("unexpected acceptance")


def check(c, rate, folder):
    def frame(pos, op="get", **opts):
        return json.loads(mcp.tool_wave_frame(dict(instance=f"port:{c.port}", oscillator=1,
                                                  position=pos, op=op, **opts)))

    assert c.hello()["capabilities"]["waveFrameEndpoint"]
    c.generate_harmonics(1, [1], [1], frames=2)
    start = frame(256)
    assert start["positions"] == [0, 255] and not start["isKeyframe"]
    assert start["renderedFrames"] == c.oscillator_status()[0]["frames"] == 256
    for bad in (-1, 257, True, 255.5):
        refused(lambda: frame(bad), "BAD_ARGUMENT")
        refused(lambda: c.call(cmd="library", action="wavetable_frame", slot=0, position=bad))
    rev = start["revision"]
    edits = dict(revision=rev, insert=True, partials=[dict(bin=1, amplitude=0),
                                                     dict(bin=2, amplitude=1)])
    preview = frame(256, "preview", **edits)
    assert not preview["applied"] and frame(256) == start
    time.sleep(.35)
    written = frame(256, "set", **edits)
    end = frame(256)
    assert end["positions"] == [0, 255, 256] and end["isKeyframe"]
    assert written["applied"] and written["revision"] == end["revision"] != rev
    assert end["spectrum"] == preview["spectrum"]
    assert written["renderedFrames"] == end["renderedFrames"] == c.oscillator_status()[0]["frames"] == 257
    refused(lambda: frame(256, "set", revision=rev, morph="hold"))
    refused(lambda: frame(256, "set", revision=end["revision"], insert=True))
    time.sleep(.35)
    assert c.undo()["changed"] and frame(256) == start
    assert c.undo("redo")["changed"] and frame(256) == end
    path = str(Path(folder) / f"end-{rate}.errasynth")
    c.save_preset(path, snapshot=True)
    c.generate_harmonics(1, [1])
    assert frame(256)["positions"] == [0]
    c.import_preset(path)
    assert frame(256) == end
    for pos in (255, 256):
        c.set_many({"osc_1_wave_frame": pos, "osc_1_unison_voices": 1,
                    "osc_1_random_phase": 0}, strict=True)
        batch = c.call(cmd="analyzeIsolated", seconds=1, wavDir=folder,
                       grid=dict(notes=[69], velocitiesMidi=[100]))
        x = read_left(batch["renders"][0]["wav"], rate)
        a, b = component(x, 440, rate), component(x, 880, rate)
        print(rate, pos, "440/880 Hz", a, b)
        assert max(a, b) > .01 and (a > 100*b if pos == 255 else b > 100*a)


def run(binary):
    proc = subprocess.Popen([binary, "--pair"], stdout=subprocess.PIPE, text=True)
    try:
        name, first, second = proc.stdout.readline().split()
        assert name == "PAIR"
        with tempfile.TemporaryDirectory() as folder:
            for port, rate in ((first, 48000), (second, 44100)):
                with es.Client(int(port)) as c:
                    assert c.hello()["pid"] == proc.pid
                    check(c, rate, folder)
    finally:
        proc.terminate()
        proc.wait(timeout=10)


if __name__ == "__main__":
    run(sys.argv[1])
    print("PASS endpoint preview, insert, revision, undo/redo, snapshot and playback")
