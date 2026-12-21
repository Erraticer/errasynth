"""Windows Pedalboard VST3 host vs Bridge. No pacing between a write and its render."""
import concurrent.futures
import ctypes
import ctypes.wintypes as wt
import json
import os
from pathlib import Path
import sys
import tempfile
import time
import numpy as np
from pedalboard import load_plugin
import errasynth_client as es


def run(plugin, rounds=20):
    with tempfile.TemporaryDirectory() as tmp, concurrent.futures.ThreadPoolExecutor(1) as pool:
        for key in ("AI_SESSION", "SYNTH_SETTINGS", "SYNTH_CONTENT", "SYNTH_SERUM",
                    "SYNTH_SERUM2", "SYNTH_VITAL"):
            path = Path(tmp, key)
            path.mkdir()
            os.environ["ERRA_" + key + "_DIR"] = str(path)
        os.environ["ERRA_TEST_PRIVATE_CARDS"] = tmp
        os.environ["ERRA_SYNTH_PORT"] = "41721"
        fx = load_plugin(plugin)
        fx(np.zeros((2, 2048), np.float32), 48000, buffer_size=256, reset=True)
        pid = os.getpid()
        files = [Path(root, f"{pid}.json") for root in [tmp, *es.instance_dirs()]]
        card = json.loads(next(f for f in files if f.exists()).read_text("utf-8-sig"))
        assert card["pid"] == pid and 41721 <= card["port"] < 41746
        c = es.Client(card["port"], card["token"])
        info = c.hello()
        assert info["pid"] == pid and c.expected_instance_id and info["pluginKind"] == "effect"
        host = fx.parameters["bypass"]
        def write(mode, value):
            if mode == "host":
                host.raw_value = value
                return
            if mode == "agent":
                task = pool.submit(c.set, "bypass", value)
            else:
                task = pool.submit(c.set_many, {"bypass": value}, strict=mode == "strict")
            msg = wt.MSG()
            u = ctypes.windll.user32
            while not task.done():
                while u.PeekMessageW(ctypes.byref(msg), None, 0, 0, 1):
                    u.TranslateMessage(ctypes.byref(msg))
                    u.DispatchMessageW(ctypes.byref(msg))
                concurrent.futures.wait([task], timeout=.001)
            result = task.result()
            if mode == "agent":
                assert result == value
            else:
                assert result["bypass"] == value, result
        bad = 0
        for mode in ("host", "agent", "batch", "strict"):
            counts = dict(oldHostAtReturn=0, wrongWet=0, wrongDry=0, audioMismatch=0)
            duration = []
            for n in range(rounds):
                wet = np.full((2, 1027), .11 + .001*n, dtype="f")
                data = np.random.default_rng(n).uniform(-.8, .8, (2, 2051)).astype("f")
                block = (63, 127, 1, 256, 513)[n % 5]
                start = time.perf_counter()
                write(mode, 0.)
                duration.append(time.perf_counter()-start)
                counts["oldHostAtReturn"] += int(host.raw_value != 0.)
                fx(wet, 48000, buffer_size=block, reset=False)
                counts["wrongWet"] += int(c.get("bypass") != 0.)
                start = time.perf_counter()
                write(mode, 1.)
                duration.append(time.perf_counter()-start)
                counts["oldHostAtReturn"] += int(host.raw_value != 1.)
                out = fx(data, 48000, buffer_size=block, reset=False)
                counts["wrongDry"] += int(c.get("bypass") != 1.)
                counts["audioMismatch"] += int(not np.array_equal(out, np.concatenate((wet[:, -2:], data[:, :-2]), axis=1)))
            print(mode, rounds, counts, "medianWriteMs", round(np.median(duration)*1000, 2), flush=True)
            bad += sum(counts.values())
        # A subsequent host edit wins, including across another Agent request.
        for value in (0., 1.):
            write("agent", value)
            write("host", 1. - value)
            fx(data, 48000, buffer_size=127, reset=False)
            assert c.get("bypass") == 1. - value == host.raw_value
            write("strict", value)
            fx(data, 48000, buffer_size=127, reset=False)
            assert c.get("bypass") == value == host.raw_value
        print("PASS host override and next strict edit")
        pinned = c.expected_instance_id
        c.expected_instance_id = "0" * 32
        try:
            write("agent", 0.)
        except es.ErraSynthError as exc:
            assert exc.code == "STALE_INSTANCE", exc
        else:
            raise AssertionError("stale write accepted")
        finally:
            c.expected_instance_id = pinned
        assert c.get("bypass") == host.raw_value == 1.
        print("PASS stale write refused")
        del host, fx
        return bad


if __name__ == "__main__":
    sys.exit(bool(run(sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else 20)))
