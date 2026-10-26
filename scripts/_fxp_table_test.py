"""Does a saved Serum .fxp now name a table Serum can actually find?

    python scripts/_fxp_table_test.py

The .fxp has no room for audio: it stores a *path* per oscillator, relative to
Serum Presets/Tables (FxpImporter.h has the read side).  The engine's table was
a generator description with no file behind it, so the exporter used to write
the bare table name, Tables/ holds no .wav at its root, and Serum opened every
export on its default table.

What this checks, end to end:
  1. load a real Serum-library table into osc A
  2. save .fxp through the control port
  3. the ref slot reads "ErraSynth/<name>.wav"
  4. <Serum Presets>/Tables/ErraSynth/<name>.wav exists, 256 frames of 2048
  5. its frames match the table that went in (correlation against the source)
"""
import os
import struct
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
TOOLS = os.environ.get("ERRA_TOOLS") or os.path.join(REPO, "tools")
sys.path.insert(0, HERE)
sys.path.insert(0, TOOLS)

import errasynth_client as osx          # noqa: E402
from erra_procs import kill_instances_of   # noqa: E402

EXE = os.environ.get("ERRA_EXE") or \
    r"D:/osb-ws_preset/ErraSynth_artefacts/Release/Standalone/ErraSynth.exe"
FXP = os.path.join(HERE, "_table_save.fxp")
SERUM_TABLE = "Tables/Digital/Harmonic Morph.wav"


def read_wav_frames(path, frame_size=2048):
    """Minimal RIFF reader: python's wave module refuses format 3 (float32)."""
    import array
    b = open(path, "rb").read()
    if b[:4] != b"RIFF" or b[8:12] != b"WAVE":
        raise SystemExit(f"not a RIFF/WAVE file: {path}")
    i, fmt, data = 12, None, None
    while i + 8 <= len(b):
        cid = b[i:i + 4]
        size = struct.unpack("<I", b[i + 4:i + 8])[0]
        body = b[i + 8:i + 8 + size]
        if cid == b"fmt ":
            fmt = struct.unpack("<HHIIHH", body[:16])
        elif cid == b"data":
            data = body
        i += 8 + size + (size & 1)
    if fmt is None or data is None:
        raise SystemExit("wav has no fmt/data chunk")
    tag, ch, rate, _avg, _align, bits = fmt
    if tag == 3 and bits == 32:
        vals = array.array("f")
        vals.frombytes(data)
        kind = "f32"
    elif tag == 1 and bits == 16:
        vals = array.array("h")
        vals.frombytes(data)
        kind = "s16"
    else:
        raise SystemExit(f"unsupported wav: tag={tag} bits={bits}")
    mono = vals[0::ch] if ch > 1 else vals
    frames = len(mono) // frame_size
    return {"channels": ch, "bits": bits, "rate": rate, "fmt": kind,
            "frames": frames, "data": mono}


def corr(a, b, n=2048):
    x = a[:n]
    y = b[:n]
    mx = sum(x) / n
    my = sum(y) / n
    num = sum((x[i] - mx) * (y[i] - my) for i in range(n))
    dx = sum((v - mx) ** 2 for v in x) ** 0.5
    dy = sum((v - my) ** 2 for v in y) ** 0.5
    return num / (dx * dy) if dx and dy else 0.0


def main():
    if not os.path.exists(EXE):
        print("FAIL: no binary at", EXE)
        return 1

    kill_instances_of(EXE)
    time.sleep(1.0)
    proc = subprocess.Popen([EXE], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    c = None
    for _ in range(60):
        try:
            c = osx.connect(pid=proc.pid)
            break
        except osx.NotFound:
            time.sleep(0.5)
    if c is None:
        print("FAIL: no control server")
        return 1
    print("connected:", c.hello().get("controls"), "controls")

    # ---- 1. a table from the Serum library, into osc A --------------------
    lib = c.call(cmd="library", library="serum", action="wavetable_load",
                 path=SERUM_TABLE, slot=0)
    print("load:", lib.get("loaded"), lib.get("name"), "|", lib.get("error", ""))
    if not lib.get("loaded"):
        print("FAIL: could not load the source table")
        return 1
    table_name = lib["name"]
    serum_root = c.call(cmd="library", library="serum", action="list").get("root", "")

    # ---- 2. save -----------------------------------------------------------
    if os.path.exists(FXP):
        os.remove(FXP)
    r = c.save_preset(FXP)
    print("save:", r.get("message"))
    if not r.get("saved") or not os.path.exists(FXP):
        print("FAIL: save")
        return 1

    # ---- 3. the reference slot --------------------------------------------
    blob = open(FXP, "rb").read()
    import zlib
    d = zlib.decompressobj()
    chunk = d.decompress(blob[0x3C:])

    def slot(off):
        s = chunk[off:off + 512].split(b"\x00")[0]
        return s.decode("ascii", "replace")

    ref_a, ref_b = slot(0x3C08), slot(0x3E08)
    print(f"ref A = {ref_a!r}")
    print(f"ref B = {ref_b!r}")
    want = f"/ErraSynth/{table_name}.wav"
    ref_ok = ref_a == want
    print("ref A relative to Tables/:", "OK" if ref_ok else f"BAD (want {want!r})")

    # ---- 4. the file it names ---------------------------------------------
    wav_path = os.path.join(serum_root, "Tables", "ErraSynth", f"{table_name}.wav")
    exists = os.path.exists(wav_path)
    print("wav:", wav_path, "exists" if exists else "MISSING")
    if not exists:
        print("RESULT: FAIL")
        return 1

    got = read_wav_frames(wav_path)
    print(f"  {got['fmt']} {got['channels']}ch {got['rate']:.0f}Hz "
          f"{got['frames']} frames x 2048")
    frames_ok = got["frames"] == 256 and got["channels"] == 1
    print("  frames:", "OK" if frames_ok else "BAD (want 256)")

    # Serum calls a file a wavetable because of the clm chunk, not the samples:
    # 211 of the 216 tables installed here have it, JUCE's own wav writer never
    # emits it.  Its presence also pins `data` to 0x80, as in those files.
    head = open(wav_path, "rb").read(0x100)
    clm_ok = head[0x0C:0x10] == b"JUNK" and head[0x48:0x4C] == b"clm " \
             and b"wavetable" in head[0x50:0x80] and head[0x80:0x84] == b"data"
    print("  clm chunk:",
          "OK" if clm_ok else f"BAD (JUNK@{head[0x0C:0x10]!r} "
                              f"chunk3@{head[0x48:0x4C]!r} data@{head[0x80:0x84]!r})")

    # ---- 5. content: does it still look like the table that went in? ------
    src = read_wav_frames(os.path.join(serum_root, SERUM_TABLE))
    print(f"source: {src['frames']} frames")
    pairs = [(0, 0), (src["frames"] // 2, 128), (src["frames"] - 1, 255)]
    worst = 1.0
    for si, di in pairs:
        r_ = corr(src["data"][si * 2048:], got["data"][di * 2048:])
        worst = min(worst, r_)
        print(f"  frame src[{si}] vs out[{di}]: r={r_:.4f}")
    content_ok = worst > 0.9
    print("content:", "OK" if content_ok else "BAD")

    ok = ref_ok and frames_ok and clm_ok and content_ok
    print("RESULT:", "PASS" if ok else "FAIL")
    try:
        c.call(cmd="quit")
    except Exception:
        pass
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
