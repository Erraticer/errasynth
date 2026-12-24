"""Serum 1 WTPos regression. Run with ErraAgentProbe.exe and a local noise WAV.

Use a private table made of one silent frame and one frame from the supplied
noise file. Read back controls only. No factory FXPs, rendering or user writes.
"""
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import wave
import zlib

from agent_draft import profile_env
from errasynth_client import Client


def check(client, root):
    def load(label, expected, *, table="silent.wav", pos=0.75, osc=0, extra=None):
        # The first parameter block contains levels, WTPos and source enables.
        data = bytearray(33872)
        params = {0: .7, 1 + 13 * osc: .75, 11 + 13 * osc: pos, 212 + osc: 1}
        params.update(extra or {})
        for index, value in params.items():
            struct.pack_into("<f", data, 0x3460 + index * 4, value)
        ref = ("/Test/" + table).encode()
        start = 0x3C08 + 512 * osc
        data[start:start + len(ref)] = ref
        payload = zlib.compress(data)
        header = struct.pack(">4sI4sI4sII28sI", b"CcnK", 52 + len(payload), b"FPCh",
                             1, b"XfsX", 1, 1, label.encode(), len(payload))
        path = root / (label + ".fxp")
        path.write_bytes(header + payload)
        result = client.import_preset(str(path))
        assert result["imported"], result
        frame = client.get(f"osc_{osc + 1}_wave_frame")
        assert abs(frame - expected) < 1e-5, (label, frame, expected)

    load("silentA", 255)
    load("silentB", 255, osc=1)
    load("start", 0, pos=0)
    load("stillFirst", .1, pos=.1)
    load("normal", .75, table="normal.wav")
    load("noTarget", .75, table="empty.wav")
    load("unresolved", .75, table="absent.wav")
    load("otherVoice", .75, extra={213: 1, 14: .5})
    load("noise", .75, extra={214: 1})
    load("sub", .75, extra={215: 1})
    load("muted", .75, extra={1: 0})
    print("PASS WTPos A/B, silent and active frames, missing references, source gates")


def main(exe, noise):
    with wave.open(str(noise), "rb") as src:
        frame = src.readframes(2048)
        assert len(frame) == 2048 * src.getsampwidth() * src.getnchannels()
        assert src.getsampwidth() in (2, 3, 4)
        fmt = src.getparams()
    blank = bytes(len(frame))
    with tempfile.TemporaryDirectory(prefix="ErraPosition-") as folder:
        root = Path(folder)
        library = root / "Library"
        tables = library / "Tables/Test"
        tables.mkdir(parents=True)
        for name, data in [("silent", blank + frame), ("normal", frame + frame), ("empty", blank * 2)]:
            with wave.open(str(tables / (name + ".wav")), "wb") as out:
                out.setparams(fmt)
                out.writeframes(data)
        env = profile_env(root)
        env.pop("ERRA_DRAFT_PROFILE", None)
        env["ERRA_SYNTH_SERUM_DIR"] = str(library)
        p = subprocess.Popen([Path(exe).resolve(), "--workflow"], cwd=root, env=env,
                             stdout=subprocess.PIPE, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        try:
            port = int(p.stdout.readline().split()[-1])
            card = root / f"AppData/Roaming/ErraSynth/instances/{p.pid}.json"
            client = Client(port, token=json.loads(card.read_bytes())["token"])
            if client.hello()["pid"] != p.pid:
                raise RuntimeError("Wrong probe")
            check(client, root)
        finally:
            if p.poll() is None:
                p.terminate()
            p.wait(timeout=10)


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
