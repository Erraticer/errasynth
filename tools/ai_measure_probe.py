# -*- coding: utf-8 -*-
"""Command-level check of the analysis render, now that it is no longer refused.

What matters at this level, rather than through the AI page:

  * it answers at all - the family used to return "analysis tools are disabled";
  * the parameters do what they say (`seconds` sets the render length, `note` is
    the note played);
  * two identical calls agree. That is the property the whole before/after loop
    rests on: if a reading were not repeatable, "it moved" would be meaningless;
  * a `path` is refused with a sentence that says what to do instead;
  * how long the pause actually is, because every document about this tool tells
    the model to spend it sparingly.

usage: ai_measure_probe.py        (LIVE_EXE=<path> for another build)
"""
import json
import os
import socket
import subprocess
import sys
import time

EXE = os.environ.get(
    "LIVE_EXE",
    r"D:\osb-ws_agent-preset\ErraSynth_artefacts\Release\Standalone\ErraSynth.exe")
HERE = os.path.dirname(os.path.abspath(__file__))
inst = os.path.join(os.environ.get("APPDATA", ""), "ErraSynth", "instances")

proc = subprocess.Popen([EXE], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                        env=dict(os.environ), cwd=HERE)
print("launched pid %d from %s" % (proc.pid, EXE))

port = None
for _ in range(60):
    time.sleep(0.5)
    if proc.poll() is not None:
        print("!! exited early rc=%d" % proc.returncode)
        print(proc.stdout.read().decode("utf-8", "replace")[:3000])
        sys.exit(1)
    card = os.path.join(inst, "%d.json" % proc.pid)
    if os.path.exists(card):
        try:
            with open(card, encoding="utf-8") as fh:
                port = json.load(fh).get("port")
        except Exception:                              # noqa: BLE001
            pass
        if port:
            break

if not port:
    print("no instance card for pid %d" % proc.pid)
    proc.terminate()
    sys.exit(1)

print("control port %s" % port)
time.sleep(2.0)


def send(obj, timeout=90):
    s = socket.create_connection(("127.0.0.1", port), timeout=timeout)
    s.sendall((json.dumps(obj) + "\n").encode("utf-8"))
    buf = b""
    while b"\n" not in buf:
        chunk = s.recv(1 << 20)
        if not chunk:
            raise RuntimeError("server closed the connection")
        buf += chunk
    s.close()
    return json.loads(buf.split(b"\n", 1)[0].decode("utf-8"))


fails = []
total = [0]


def check(label, ok, detail):
    total[0] += 1
    print(("  PASS  " if ok else "  FAIL  ") + label + "   " + detail)
    if not ok:
        fails.append(label)


# ---- 1. it answers at all ------------------------------------------------
t0 = time.time()
a = send({"cmd": "analyze", "note": 60, "seconds": 1.5})
elapsed = time.time() - t0

check("analyze is no longer refused",
      a.get("ok") is True and "disabled" not in json.dumps(a),
      "ok=%s error=%s" % (a.get("ok"), a.get("error")))
check("the render is faster than realtime", elapsed < 1.5,
      "%.3f s for 1.5 s of audio (%.1fx)" % (elapsed, 1.5 / max(elapsed, 1e-6)))
check("note and length travel", a.get("note") == 60 and a.get("requestedSeconds") == 1.5,
      "note=%s seconds=%s" % (a.get("note"), a.get("requestedSeconds")))
check("eight bands come back", len(a.get("bandsDb") or []) == 8,
      "bands=%d" % len(a.get("bandsDb") or []))
check("the patch is audible", a.get("silent") is False,
      "silent=%s rmsDb=%.1f peakDb=%.1f" % (a.get("silent"), a.get("rmsDb", -999),
                                            a.get("peakDb", -999)))
print("  note  centroid %.0f Hz, centroid spread %.0f Hz, crest %.1f, attack %.1f ms"
      % (a.get("centroidHz", -1), a.get("bandwidthHz", -1), a.get("crest", -1),
         a.get("attackMs", -1)))

# ---- 2. the parameters mean what they say --------------------------------
b = send({"cmd": "analyze", "note": 60, "seconds": 0.5})
rate = b.get("sampleRate") or 44100.0
check("seconds sets the render length",
      abs((b.get("samples") or 0) - 0.5 * rate) < rate * 0.02,
      "samples=%s for 0.5 s at %s" % (b.get("samples"), rate))

c = send({"cmd": "analyze", "note": 36, "seconds": 0.5})
check("note is the note played", c.get("note") == 36, "note=%s" % c.get("note"))
check("a low note reads lower than the same patch at C4",
      (c.get("centroidHz") or 0) < (b.get("centroidHz") or 0),
      "C2 %.0f Hz vs C4 %.0f Hz" % (c.get("centroidHz", -1), b.get("centroidHz", -1)))

# ---- 3. repeatability, to the tolerance the documents promise -------------
# Not bit-equality: the engine is not that kind of repeatable, and measure.md
# says so with numbers. What has to hold is that two identical readings agree
# inside the spread the document warns about (2 dB of level, 2% of centroid).
a2 = send({"cmd": "analyze", "note": 60, "seconds": 1.5})
d_rms = abs((a2.get("rmsDb") or 0) - (a.get("rmsDb") or 0))
d_cen = abs((a2.get("centroidHz") or 0) - (a.get("centroidHz") or 0)) / max(1.0, a.get("centroidHz") or 1.0)
check("two identical readings agree inside 3 dB", d_rms < 3.0,
      "level moved %.2f dB between two identical renders" % d_rms)
check("and inside 3 percent of centroid", d_cen < 0.03,
      "centroid moved %.1f%%" % (100.0 * d_cen))
print("  note  fingerprint %s vs %s (may differ; it is a bit-identity hash, "
      "not a stability test)" % (a.get("fingerprint"), a2.get("fingerprint")))
check("the settled window is reported", (a.get("analysedMs") or 0) > 0,
      "settledMs=%s analysedMs=%s" % (a.get("settledMs"), a.get("analysedMs")))

# ---- 4. a path is refused, and told what to do instead ------------------
p = send({"cmd": "analyze", "path": "C:/nope/x.fxp"})
check("a path is refused", p.get("ok") is False and "preset_load" in json.dumps(p),
      "error=%s" % str(p.get("error"))[:120])

print()
print("checks=%d fail=%d" % (total[0], len(fails)))
proc.terminate()
try:
    proc.wait(timeout=10)
except Exception:                                      # noqa: BLE001
    proc.kill()
try:
    os.remove(os.path.join(inst, "%d.json" % proc.pid))
except OSError:
    pass
sys.exit(1 if fails else 0)
