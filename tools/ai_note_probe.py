"""Does an AI turn let go of the notes it pressed?

    python tools/ai_note_probe.py          (LIVE_EXE=<path> for another build)

The model is a stand-in (STUB_MODE=hold) that presses one chord and then answers
without releasing it. That is the shape a user reports as "it sometimes plays one
note, sometimes it plays forever": a `note_on` whose `note_off` never comes stays
down in the engine's keyboard state, which belongs to the processor and outlives
the page that pressed it.

Two things are read back over the control port, which is the only place the
answer is visible from outside the editor:

  * `note release` reports 0 right after the turn ends - the turn's guard already
    let go of the three notes. On a build without that guard it reports 3, and
    the chord is still sounding.
  * pressing three notes by hand and releasing them reports 3 and then 0 - so the
    first check cannot pass merely because the registry never worked.

The session goes to a throwaway store (ERRA_AI_SESSION_DIR), not the user's own.

Phase 2 runs the same build a second time with SETTINGS > AI MAY AUDITION off,
pointed at a throwaway settings file (ERRA_SYNTH_SETTINGS_DIR) so the user's own
preferences are never written. It answers the other half of the same question:
the four note tools are absent from the request, `measure` is still offered, and
a call that arrives anyway - the stub asks for a chord regardless, standing in
for a turn that was already in flight - is refused in words instead of played.

usage: ai_note_probe.py        (STUB_PORT=<port> to avoid a clash)
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import errasynth_client as osx                    # noqa: E402  (path set above)

PY = sys.executable
RELEASE = r"ErraSynth_artefacts\Release\Standalone\ErraSynth.exe"
CANDIDATES = [os.path.join(t, RELEASE) for t in (r"C:\osb", r"D:\osb-ws_agent-preset")]
EXE = os.environ.get("LIVE_EXE") or next(
    (c for c in CANDIDATES if os.path.exists(c)), CANDIDATES[0])
PORT = int(os.environ.get("STUB_PORT", "8193"))
LOG = os.path.join(tempfile.gettempdir(), "errasynth_ai_note_probe.jsonl")

try:
    os.remove(LOG)
except OSError:
    pass

stub = subprocess.Popen([PY, os.path.join(HERE, "ai_measure_stub.py"), str(PORT)],
                        stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                        env=dict(os.environ, STUB_LOG=LOG, STUB_MODE="hold"))
time.sleep(1.0)

env = dict(os.environ)
env["ERRA_SYNTH_TAB"] = "AI"
env["ERRA_SYNTH_AI_ENDPOINT"] = "http://127.0.0.1:%d/plan" % PORT
env["ERRA_SYNTH_AI_SEND"] = "hold a chord"
env["ERRA_AI_SESSION_DIR"] = tempfile.mkdtemp(prefix="errasynth_ai_note_sessions_")

print("exe: %s" % EXE)
ed = subprocess.Popen([EXE], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                      env=env, cwd=HERE)
print("editor pid %d, stub pid %d, stub port %d" % (ed.pid, stub.pid, PORT))


def requests():
    if not os.path.exists(LOG):
        return []
    with open(LOG, encoding="utf-8") as fh:
        return [line for line in fh if line.strip()]


# Wait for both halves: the control port is up (the card names it), and the turn
# has been asked twice - the second request is the model's answer, so the turn is
# over bar the guard.
port = 0
card = os.path.join(osx.instance_dir(), "%d.json" % ed.pid)
deadline = time.time() + 240
while time.time() < deadline:
    time.sleep(1.0)
    if port == 0 and os.path.exists(card):
        try:
            with open(card, encoding="utf-8") as fh:
                port = int(json.load(fh)["port"])
        except Exception:                         # noqa: BLE001
            port = 0
    if port and len(requests()) >= 2:
        break

# The turn is done when the model answered; the release runs on the way out of
# the worker, so give the guard its moment before reading the registry.
time.sleep(2.5)


def note(request):
    return osx._talk(port, request, timeout=10.0)


fails = []
total = [0]


def check(label, ok, detail):
    total[0] += 1
    print(("  PASS  " if ok else "  FAIL  ") + label + "   " + detail)
    if not ok:
        fails.append(label)


lines = requests()
print("requests logged: %d, control port %s" % (len(lines), port or "?"))

if len(lines) < 2 or port == 0:
    for p in (ed, stub):
        p.terminate()
    print("!! the turn never completed (exe up=%s, requests=%d)" % (port != 0, len(lines)))
    sys.exit(1)

# ---- what the model's chord tool actually answered -------------------------
last = json.loads(lines[-1])
names = {}
for m in last.get("messages", []):
    for c in (m.get("tool_calls") or []):
        names[c.get("id")] = c.get("function", {}).get("name")

replies = {}
for m in last.get("messages", []):
    if m.get("role") == "tool":
        replies[names.get(m.get("tool_call_id"), "?")] = m.get("content", "")

chord_reply = replies.get("note_chord", "")
try:
    chord = json.loads(chord_reply)
except Exception:                                 # noqa: BLE001
    chord = {"_raw": chord_reply[:200]}

check("note_chord went through", chord.get("notes") == [60, 64, 67],
      "reply=%s" % json.dumps(chord)[:160])

# ---- the fix -------------------------------------------------------------
after_turn = note({"cmd": "note", "action": "release"})
check("the turn's chord is already released when it ends",
      after_turn.get("released") == 0,
      "release reported %s (%s held)" % (after_turn.get("released"),
                                         after_turn.get("released")))

# ---- and the registry is not simply dead --------------------------------
pressed = note({"cmd": "note", "action": "chord",
                "notes": [60, 64, 67], "velocity": 0.5})
released = note({"cmd": "note", "action": "release"})
again = note({"cmd": "note", "action": "release"})

check("a chord pressed over the control port is remembered",
      released.get("released") == 3,
      "pressed=%s released=%s" % (json.dumps(pressed.get("notes")), released.get("released")))
check("a second release has nothing left to let go",
      again.get("released") == 0, "released=%s" % again.get("released"))

# ---- phase 2: the switch is off -----------------------------------------
#
# SETTINGS > AI MAY AUDITION. Two things have to be true, and they are different
# mechanisms: the four tools are not in the request at all (so a real model never
# asks), and a call that arrives anyway - a turn that was in flight when the
# switch was flipped - is refused instead of played. The stub asks for a chord
# regardless, which is exactly the second case.
mark = len(requests())
for p in (ed,):
    p.terminate()
    try:
        p.wait(timeout=10)
    except Exception:                             # noqa: BLE001
        p.kill()

settings_dir = tempfile.mkdtemp(prefix="errasynth_ai_note_settings_")
with open(os.path.join(settings_dir, "settings.json"), "w", encoding="utf-8") as fh:
    json.dump({"aiAudition": False}, fh)

env2 = dict(env)
env2["ERRA_SYNTH_SETTINGS_DIR"] = settings_dir
# A session of its own: phase 1's history is full of tool replies, and the stub
# answers "done" to any request that already has one - so a shared session would
# make the second run ask for nothing and prove nothing.
phase2_sessions = tempfile.mkdtemp(prefix="errasynth_ai_note_sessions2_")
env2["ERRA_AI_SESSION_DIR"] = phase2_sessions
ed2 = subprocess.Popen([EXE], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       env=env2, cwd=HERE)
print("switch-off run: editor pid %d, settings dir %s" % (ed2.pid, settings_dir))

port2 = 0
card2 = os.path.join(osx.instance_dir(), "%d.json" % ed2.pid)
deadline = time.time() + 240
while time.time() < deadline:
    time.sleep(1.0)
    if port2 == 0 and os.path.exists(card2):
        try:
            with open(card2, encoding="utf-8") as fh:
                port2 = int(json.load(fh)["port"])
        except Exception:                     # noqa: BLE001
            port2 = 0
    if port2 and len(requests()) >= mark + 2:
        break

time.sleep(2.5)
fresh = requests()[mark:]

if len(fresh) < 2 or port2 == 0:
    check("a turn runs with audition switched off", False,
          "port=%s requests=%d" % (port2 or "?", max(0, len(fresh))))
else:
    first = json.loads(fresh[0])
    offered = [t.get("function", {}).get("name") for t in first.get("tools", [])]
    check("the note tools are not offered to the model at all",
          not [n for n in offered if n in ("note_on", "note_off", "note_chord", "sound_off")],
          "offered=%d names, note-ish=%s" % (len(offered),
                                             [n for n in offered if n and n.startswith("note")]))
    check("measure is still offered - it plays nothing",
          "measure" in offered, "measure in offered=%s" % ("measure" in offered))

    last2 = json.loads(fresh[-1])
    names2 = {}
    for m in last2.get("messages", []):
        for c in (m.get("tool_calls") or []):
            names2[c.get("id")] = c.get("function", {}).get("name")
    reply2 = ""
    for m in last2.get("messages", []):
        if m.get("role") == "tool" and names2.get(m.get("tool_call_id")) == "note_chord":
            reply2 = m.get("content", "")

    check("a call that arrives anyway is refused, not played",
          "error" in reply2 and "switched off" in reply2,
          "reply=%s" % reply2[:160].replace("\n", " "))

    after2 = osx._talk(port2, {"cmd": "note", "action": "release"}, timeout=10.0)
    check("and nothing is left holding a note", after2.get("released") == 0,
          "release reported %s" % after2.get("released"))

    try:
        os.remove(card2)
    except OSError:
        pass

for p in (ed2, stub):
    p.terminate()
    try:
        p.wait(timeout=10)
    except Exception:                             # noqa: BLE001
        p.kill()

try:
    os.remove(card)
except OSError:
    pass
shutil.rmtree(env["ERRA_AI_SESSION_DIR"], ignore_errors=True)
shutil.rmtree(phase2_sessions, ignore_errors=True)
shutil.rmtree(settings_dir, ignore_errors=True)

print()
print("checks=%d fail=%d" % (total[0], len(fails)))
sys.exit(1 if fails else 0)
