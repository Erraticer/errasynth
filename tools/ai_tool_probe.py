"""One end-to-end round of measure -> change -> measure, read from the tool replies.

    python tools/ai_tool_probe.py          (LIVE_EXE=<path> for another build)

A stand-in model takes a reading, opens and closes Filter 1, and takes another.
What is asserted is what the editor actually sent back as tool messages, so a
tool that was never wired shows up here as an unknown-tool error, and one that
answers with noise shows up as a reading that did not move.

The stand-in also checks the tools array the way a provider does, because a stub
that answers anything answers a malformed schema too - which is exactly how a
`"required": {}` shipped and refused every reply with a 400.

usage: ai_tool_probe.py        (STUB_PORT=<port> to avoid a clash)

The session it produces goes to a throwaway store (ERRA_AI_SESSION_DIR), not to
the user's own folder - a probe is not a conversation anybody wants to resume.
"""
import json
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

from validate_agent_docs import AGENT_DIR, parse_doc

HERE = os.path.dirname(os.path.abspath(__file__))
PY = sys.executable
# C:\osb is main's build tree, so it is the one worth defaulting to; the branch
# tree is a fallback only because a branch may be built while main is not. A
# hardcoded branch path dies the moment that branch is merged.
RELEASE = r"ErraSynth_artefacts\Release\Standalone\ErraSynth.exe"
CANDIDATES = [os.path.join(t, RELEASE) for t in (r"C:\osb", r"D:\osb-ws_agent-preset")]
EXE = os.environ.get("LIVE_EXE") or next(
    (c for c in CANDIDATES if os.path.exists(c)), CANDIDATES[0])
PORT = int(os.environ.get("STUB_PORT", "8191"))
# Outside the repo: a probe run should not leave a log the next `git status` has
# to explain.
LOG = os.path.join(tempfile.gettempdir(), "errasynth_ai_tool_probe.jsonl")
inst = os.path.join(os.environ.get("APPDATA", ""), "ErraSynth", "instances")

try:
    os.remove(LOG)
except OSError:
    pass

stub = subprocess.Popen([PY, os.path.join(HERE, "ai_measure_stub.py"), str(PORT)],
                        stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                        env=dict(os.environ, STUB_LOG=LOG, STUB_MODE="curves"))
time.sleep(1.0)

env = dict(os.environ)
env["ERRA_SYNTH_TAB"] = "AI"
env["ERRA_SYNTH_AI_ENDPOINT"] = "http://127.0.0.1:%d/plan" % PORT
env["ERRA_SYNTH_AI_SEND"] = "measure, change, measure"
env["ERRA_SYNTH_AI_NOTES"] = os.path.join(tempfile.gettempdir(), "errasynth_ai_probe_notes.md")

# This probe is about tools, not about sessions, but every round it runs is a
# real conversation and it gets written to the real store. Left alone it puts
# the scripted turn ("measure, change, measure") into the user's own folder and
# points last.json at it, so the next time they open the AI page that is what
# they see. Give it a throwaway store.
env["ERRA_AI_SESSION_DIR"] = tempfile.mkdtemp(prefix="errasynth_ai_tool_sessions_")

print("exe: %s" % EXE)
print("store: %s" % env["ERRA_AI_SESSION_DIR"])
ed = subprocess.Popen([EXE], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                      env=env, cwd=HERE)
print("editor pid %d, stub pid %d, stub port %d" % (ed.pid, stub.pid, PORT))

lines = []
deadline = time.time() + 180
while time.time() < deadline:
    time.sleep(1.0)
    if not os.path.exists(LOG):
        continue
    with open(LOG, encoding="utf-8") as fh:
        lines = [l for l in fh if l.strip()]
    if any("__schema_problem__" in l for l in lines):
        break
    if any('"role": "tool"' in l or '"role":"tool"' in l for l in lines):
        time.sleep(2.0)
        with open(LOG, encoding="utf-8") as fh:
            lines = [l for l in fh if l.strip()]
        break

for p in (ed, stub):
    p.terminate()
    try:
        p.wait(timeout=10)
    except Exception:                             # noqa: BLE001
        p.kill()

try:
    os.remove(os.path.join(inst, "%d.json" % ed.pid))
except OSError:
    pass

print("requests logged: %d" % len(lines))
if not lines:
    print("!! the stub was never called")
    sys.exit(1)

# The tools array is rejected by a provider before it answers anything, so it
# never reaches a tool message. Checked separately and printed in full, because
# this is the failure the user sees as "the request was refused (400)".
schema_bad = [l for l in lines if "__schema_problem__" in l]
if schema_bad:
    print("FAIL the tools array a provider would reject: %s"
          % json.loads(schema_bad[0])["__schema_problem__"])
    sys.exit(1)

last = json.loads(lines[-1])
names = {}
for m in last.get("messages", []):
    for c in (m.get("tool_calls") or []):
        names[c.get("id")] = c.get("function", {}).get("name")

rows = []
for m in last.get("messages", []):
    if m.get("role") != "tool":
        continue
    rows.append((names.get(m.get("tool_call_id"), "?"), m.get("content", "")))

fails = []
total = [0]


def check(label, ok, detail):
    total[0] += 1
    print(("  PASS  " if ok else "  FAIL  ") + label + "   " + detail)
    if not ok:
        fails.append(label)


def parse(content):
    try:
        return json.loads(content)
    except Exception:                             # noqa: BLE001
        return {"_raw": content[:300]}


measures = [(n, parse(c)) for n, c in rows if n == "measure"]
writes = [(n, parse(c)) for n, c in rows if n == "set_many"]
unknown = [c for n, c in rows if n in ("measure", "set_many") and '"error"' in c
           and "unknown tool" in c]

check("no tool came back as unknown", not unknown,
      "errors: %s" % (unknown[:1] or "none"))

first = json.loads(lines[0])
schemas = {t["function"]["name"]: t["function"]["parameters"]["properties"]
           for t in first.get("tools", [])}

# Exercise the exact text the provider receives. A newer document on disk
# does not guarantee it was embedded or selected by the running editor.
def expected_body(rel):
    path = Path(os.environ.get("ERRA_SYNTH_AGENT_DIR") or AGENT_DIR) / rel
    return parse_doc(rel, path.read_text(encoding="utf-8-sig"))["body"].strip()


system = next((m["content"] for m in first["messages"] if m["role"] == "system"), "")
check("internal measure supports linked patchTrial", len(measures) == 5
      and "patchTrial" in schemas.get("measure", {}) and "offerPatch" in schemas["measure"]
      and measures[4][1].get("review", {}).get("state") == "pending"
      and measures[4][1].get("patchTrial", {}).get("applied") is False
      and measures[4][1]["patchTrial"]["parameters"][0]["value"] == 52
      and measures[4][1]["patchTrial"]["routes"][0]["amount"] == .1
      and "comparison" in measures[4][1], str(measures[-1][1])[:240] if measures else "")
check("internal measure supports isolated routeTrial", len(measures) == 5
      and measures[3][1].get("routeTrial", {}).get("applied") is False
      and "comparison" in measures[3][1], str(measures[-1][1])[:200] if measures else "")
check("internal measure renders continuous phrase", len(measures) == 5
      and measures[2][1].get("renderer") == "isolated" and measures[2][1].get("referenceId")
      and measures[2][1]["frames"] == measures[2][1]["sampleRate"],
      str([r.get("frames") for _,r in measures]))
check("internal set_many supports dryRun", "dryRun" in schemas.get("set_many", {}),
      "set_many schema")
check("strict preview and mixed invalid edit leave volume unchanged", len(writes) == 5
      and writes[1][1].get("valid") and writes[1][1].get("applied") == {}
      and writes[2][1].get("errors") and writes[2][1].get("applied") == {}
      and writes[1][1]["changes"]["volume"] == writes[3][1]["changes"]["volume"]
      and writes[4][1].get("applied") == {"volume": 4624},
      str([v.get("applied") for _, v in writes]))
check("current persona reaches the provider", expected_body("prompts/system.md") in system,
      f"{len(system)} characters including the index and state")
loaded = {}
for name, content in rows:
    if name == "load_skill":
        reply = parse(content)
        loaded[reply.get("skill")] = reply.get("text", "").strip()
for skill in ("refine", "shape_with_fx"):
    text = loaded.get(skill, "")
    check(skill + " is indexed and reaches the provider intact",
          f"- {skill}:" in system and text == expected_body("skills/howto/" + skill + ".md"),
          f"{len(text)} characters")

for name in ("lfo_shape", "mod_curve"):
    points = schemas.get(name, {}).get("points", {})
    row = points.get("items", {})
    check(name + " accepts numeric point rows",
          points.get("type") == row.get("type") == "array"
          and row.get("items", {}).get("type") == "number", str(points)[:180])

curves = [parse(c) for n, c in rows if n == "lfo_shape"]
check("all LFO operations succeeded", len(curves) == 5 and all(c.get("ok") for c in curves),
      "replies=%d" % len(curves))
if len(curves) == 5:
    start, preview, unchanged, applied, final = curves
    levels = preview.get("levels", [])
    check("LFO preview leaves source unchanged", start == unchanged and start != final, "")
    check("LFO level 1 is high", len(levels) == 33 and [levels[i] for i in (0, 16, 32)] == [0, 1, 0],
          str(levels))
    for field in ("points", "levels", "smooth"):
        check("LFO preview, set and read agree on " + field,
              field in preview and preview[field] == applied.get(field) == final.get(field), "")

if len(measures) >= 2:
    before, after = measures[0][1], measures[1][1]

    # ---- shape of the reading --------------------------------------------
    needed = ["rmsDb", "peakDb", "crest", "attackMs", "centroidHz", "bandwidthHz",
              "bandsDb", "fingerprint", "ok"]
    missing = [k for k in needed if k not in before]
    check("measure answers with every field", not missing,
          "missing=%s keys=%s" % (missing, sorted(before.keys())))
    bands = before.get("bandsDb") or []
    check("eight bands, no more no less", len(bands) == 8, "bands=%d" % len(bands))
    check("the note is echoed back", before.get("note") == 60,
          "note=%s" % before.get("note"))
    check("it really rendered a second of audio",
          (before.get("samples") or 0) > 40000,
          "samples=%s rate=%s" % (before.get("samples"), before.get("sampleRate")))
    check("the patch is not silent", before.get("silent") is False,
          "silent=%s rmsDb=%.1f" % (before.get("silent"), before.get("rmsDb", -999)))
    check("the fingerprint looks like one",
          isinstance(before.get("fingerprint"), str)
          and len(before["fingerprint"]) == 8, "fp=%s" % before.get("fingerprint"))

    # ---- the loop: a change the model can see ----------------------------
    c0 = before.get("centroidHz") or 0.0
    c1 = after.get("centroidHz") or 0.0
    check("writing Filter 1 was applied", bool(writes and writes[0][1].get("ok") is not False),
          "reply=%s" % (str(writes[0][1])[:140] if writes else "no write"))
    check("closing the filter moved the centroid down", c1 < c0,
          "centroid %.0f Hz -> %.0f Hz (%.1f%%)"
          % (c0, c1, (c1 - c0) / c0 * 100.0 if c0 else 0.0))
    check("the move is bigger than the noise", (c0 - c1) > 30.0,
          "dropped %.0f Hz" % (c0 - c1))
    check("the fingerprint changed with it",
          before.get("fingerprint") != after.get("fingerprint"),
          "%s -> %s" % (before.get("fingerprint"), after.get("fingerprint")))
    print("  note  bands before: %s" % ["%.1f" % b for b in bands])
    print("  note  bands after:  %s"
          % ["%.1f" % b for b in (after.get("bandsDb") or [])])
else:
    check("both measurements came back", False, "got %d" % len(measures))

print()
print("checks=%d fail=%d" % (total[0], len(fails)))
sys.exit(1 if fails else 0)
