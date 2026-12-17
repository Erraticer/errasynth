"""Large stereo sample, real user rack and a 256-frame morph in a disposable probe."""
import sys
import math
import tempfile
import time
from pathlib import Path
import subprocess
import errasynth_client as es


def run(binary):
    proc = subprocess.Popen([binary, "--complex"], stdout=subprocess.PIPE, text=True)
    try:
        port = int(proc.stdout.readline().split()[-1])
        c = es.Client(port)
        assert c.hello()["pid"] == proc.pid
        def measure(label, reuse=True):
            start = time.perf_counter()
            r = c.analyze(seconds=1, isolated=True)
            print(label, round(r["captureMs"], 3), "ms locked", round(1000*(time.perf_counter()-start), 2),
                  "ms total", "sample reuse", r["sampleReused"], r["fullRms"], flush=True)
            assert not r["includesUserRack"] and r["fullPeak"] > 0
            assert r["sampleReused"] == reuse and r["excludedUserModules"] == 1, r
            return r
        measure("cold", False)
        measure("warm")
        c.generate_harmonics(1, [1, .3], [.1, .5, .25, .2], 256)
        measure("morph")
        measure("repeat")
        c.set("osc_1_wave_frame", 180)
        before = measure("parameter")
        c.generate_harmonics(1, [.25, .5], [.8, .2], 256)
        after = measure("replace")
        assert abs(20 * math.log10(before["fullRms"] / after["fullRms"])) > 1
        reference = c.analyze(seconds=1)
        assert abs(20 * math.log10(reference["fullRms"] / after["fullRms"])) < 1
        with tempfile.TemporaryDirectory() as tmp:
            path = str(Path(tmp) / "reload.errasynth")
            c.save_preset(path, snapshot=True)
            c.import_preset(path)
            measure("reload", False)
            measure("post-reload")
        print("PASS rack exclusion, same-size table replacement and sample invalidation")
    finally:
        proc.terminate()
        proc.wait()


if __name__ == "__main__":
    run(sys.argv[1])
