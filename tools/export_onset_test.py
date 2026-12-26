"""Windows JUCE probe. Use a disposable profile and the specified loopback range only."""
import argparse
import ctypes
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import wave
from contextlib import contextmanager

import numpy as np
import errasynth_client as es

opts = dict(note=60, velocity=.64, seconds=1.35)
attack = dict(A=.14949999749660492, B=.5885661840438843)


def isolate():
    if os.name != "nt":
        raise RuntimeError("This probe requires the Windows profile isolation check")
    if os.getenv("ERRA_ONSET_CHILD") != str(Path.cwd()):
        # The default Windows TEMP lives under AppData. The Bridge rightly
        # refuses preset and WAV exports there, even with a private profile.
        with tempfile.TemporaryDirectory(prefix="ErraOnset-", dir=Path.cwd()) as root:
            d = Path(root)
            env = {k: v for k, v in os.environ.items() if not k.startswith(("ERRA_", "ERRASYNTH_"))}
            for key, sub in dict(USERPROFILE=".", HOME=".", APPDATA="AppData/Roaming",
                                 LOCALAPPDATA="AppData/Local", TEMP="tmp", TMP="tmp",
                                 ERRA_SYNTH_SETTINGS_DIR="settings", ERRA_SYNTH_CONTENT_DIR="content",
                                 ERRA_AI_SESSION_DIR="ai", ERRA_SYNTH_VITAL_DIR="vital",
                                 ERRA_SYNTH_SERUM_DIR="serum", ERRA_SYNTH_SERUM2_DIR="serum2").items():
                (d / sub).mkdir(parents=True, exist_ok=True)
                env[key] = str(d / sub)
            env.update(ERRA_ONSET_CHILD=str(d), ERRA_SYNTH_PORT="42710", ERRA_SYNTH_SPLASH="0",
                       ERRA_SYNTH_UPDATE_URL=str(d / "offline.json"), HOMEDRIVE=d.drive, HOMEPATH=str(d)[2:])
            cmd = [sys.executable, "-B", "-u", __file__, str(args.exe.resolve())]
            if args.output:
                cmd += ["--output", str(args.output.resolve())]
            raise SystemExit(subprocess.run(cmd, cwd=d, env=env).returncode)
    for n, key in [(26, "APPDATA"), (28, "LOCALAPPDATA")]:
        path = ctypes.create_unicode_buffer(1024)
        assert ctypes.windll.shell32.SHGetSpecialFolderPathW(None, path, n, False)
        assert Path(path.value) == Path(os.environ[key]) and Path.cwd() in Path(path.value).parents


@contextmanager
def launch():
    p = subprocess.Popen([args.exe], creationflags=subprocess.CREATE_NO_WINDOW)
    try:
        for _ in range(500):
            assert p.poll() is None
            for f in Path(es.instance_dirs()[0]).glob(f"{p.pid}*.json"):
                try:
                    card = json.loads(f.read_text(encoding="utf-8-sig"))
                except (OSError, ValueError):
                    continue
                if card["pid"] != p.pid:
                    continue
                assert 42710 <= card["port"] <= 42719
                with es.Client(card["port"], card["token"]) as c:
                    assert c.hello()["pid"] == p.pid and c.expected_instance_id
                    yield c
                    return
            time.sleep(.02)
        raise TimeoutError("No private instance")
    finally:
        p.terminate()
        p.wait(10)


def audio(path):
    with wave.open(str(path), "rb") as f:
        assert f.getparams()[:4] == (2, 3, 48000, 64800)
        b = np.frombuffer(f.readframes(64800), np.uint8).reshape(-1, 2, 3)
        return (b @ np.array([1, 256, 65536], np.int32) << 8 >> 8) / 8388608.


def run(mode, seq):
    with launch() as c:
        c.set("osc_1_random_phase", 0)
        if mode == "long":
            c.set("env_1_release", 2.)  # 16 s, beyond a naive 3 s release drain
        assert c.get("osc_1_random_phase") == 0
        for i, letter in enumerate(seq):
            if not i or letter != seq[i-1]:
                c.set("env_1_attack", attack[letter])
            assert abs(c.get("env_1_attack") - attack[letter]) < 1e-6
            path = root / f"{mode}-{seq}-{i}.wav"
            if mode in ("export", "long"):
                c.export(str(path), str(path.with_suffix(".errasynth")), **opts)
                r = json.loads(path.with_suffix(".match.json").read_text())
            elif mode == "analyze":
                r = c.call(cmd="analyze", wav=str(path), **opts)
            elif mode == "bridge":
                req = dict(opts, wav=str(path), preset=str(path.with_suffix(".errasynth")))
                cmd = [sys.executable, "-B", str(Path(__file__).with_name("errasynth_mcp.py")),
                       "--session", str(c.port), c.expected_instance_id, "export_result", "--stdin"]
                out = subprocess.run(cmd, input=json.dumps(req), capture_output=True, text=True, timeout=30)
                assert out.returncode == 0 and json.loads(out.stdout)["ok"], out.stdout
                r = json.loads(path.with_suffix(".match.json").read_text())
            elif mode == "audition":
                r = c.call(cmd="analyzeIsolated", slot=0, candidates=[dict(harmonics=[1])],
                           wavDir=str(root), **opts)["renders"][0]
                raw = Path(r["wav"]).read_bytes()
                off = raw.index(b"data") + 8
                assert len(raw)-off == 64800*8 and b"fmt " in raw
                assert raw[raw.index(b"fmt ")+8] == 3  # JUCE float32
                yield letter, r, np.frombuffer(raw[off:], "<f4").reshape(-1, 2)
                continue
            else:
                r = c.analyze(isolated=True, **opts)
            assert r["sampleRate"] == 48000 and r["fullPeak"] > .05
            yield letter, r, audio(path) if path.exists() else None


def check():
    failures = []
    first = {}
    for mode in ("export", "analyze", "isolated", "long", "bridge", "audition"):
        sequences = ("ABA", "BAB") if mode in ("long", "bridge", "audition") else ("A", "B", "AAA", "BBB", "ABA", "BAB")
        for seq in sequences:
            for i, (key, r, x) in enumerate(run(mode, seq)):
                base, y = first.setdefault(key, (r, x))
                diff = abs(r["attackMs"] - base["attackMs"])
                assert first["A"][0]["attackMs"] < 10
                row = dict(mode=mode, sequence=seq, index=i, attackMs=r["attackMs"],
                           peak=r["fullPeak"], reused=r.get("engineReused"))
                ok = diff <= 2 and (key != "B" or r["attackMs"] > 50)
                ok &= abs(base["fullPeak"] - r["fullPeak"]) < 1e-4
                if x is not None:
                    for part, sl in [("start", slice(0, 12000)), ("rest", slice(12000, None)),
                                     ("tail", slice(-2400, None))]:
                        delta = x[sl] - y[sl]
                        row[part] = [float(np.max(abs(delta))), float(np.mean(delta**2)**.5)]
                    ok &= max(row[p][0] for p in ("start", "rest", "tail")) < 1e-4
                row["ok"] = bool(ok)
                print(json.dumps(row))
                if not ok:
                    failures.append((mode, seq, i))
    assert not failures, failures


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("exe", type=Path)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    isolate()
    root = args.output or Path.cwd() / "results"
    root.mkdir(parents=True)
    check()
