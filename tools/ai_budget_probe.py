"""Three things the conversation store got wrong, checked from outside.

    python tools/ai_budget_probe.py            (LIVE_EXE=<path> for another build)

Each one is a case a run of the product cannot reach by itself, which is why
none of them were caught by the probes that came before:

  C. A Chinese question sent through ERRA_SYNTH_AI_SEND. `getenv` hands back
     ANSI bytes (GBK on this machine) and the page decodes them as UTF-8, so the
     model was asked "°Ñ Filter 1 µÄ½ØÖ¹ÆµÂÊÉèµ½ 900 Hz". The page's main input
     is Chinese; a test hook that cannot carry it tests the wrong thing. Read
     back off the stub's request log, because that is what the model receives.

  A. A conversation whose thoughts add up to more than the budget. Eighteen
     thoughts of 5000 bytes is 90 kB of a file that is rewritten in full on
     every round trip - the per-turn cap of 4000 says nothing about this. The
     store is handed a file already over budget, and a single ordinary turn has
     to bring it back: oldest shrunk, receipt kept, newest untouched.

  B. A turn stopped mid-thought. The thought existed, no answer did, and until
     now nothing wrote it down - STOP read as an eraser once the window closed.
     The stub dribbles its frames so the stop lands inside the thinking, and
     ERRA_SYNTH_AI_STOP_MS presses the button at 2.5 s. Then a cold start is
     asked what it sends: the empty answer must be in the history, and the
     thought must not be.

What none of this can check is the picture - a half round should come back as a
folded line with nothing under it. That is what _ws/shots_ai/stopped_round.png is
for, and it is taken here too.
"""
import json
import os
import subprocess
import sys
import tempfile
import time
import uuid

HERE = os.path.dirname(os.path.abspath(__file__))
PY = sys.executable
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "scripts"))

RELEASE = r"ErraSynth_artefacts\Release\Standalone\ErraSynth.exe"
CANDIDATES = [os.path.join(t, RELEASE) for t in (r"C:\osb", r"D:\osb-ws_preset")]
EXE = os.environ.get("LIVE_EXE") or next(
    (c for c in CANDIDATES if os.path.exists(c)), CANDIDATES[0])
PORT = int(os.environ.get("STUB_PORT", "8196"))

THOUGHT_MARK = "[thought-"

# Chinese on purpose, and with the parameter name in it: the mojibake this
# catches turned the whole sentence into `°Ñ Filter 1 µÄ...`, which a model can
# neither follow nor complain about in a way that reaches the log.
SEED_ZH = "把 Filter 1 的截止频率设到 900 Hz，然后报一下你读回来的值。"
SEED_A = "make it brighter"
SEED_B = "and now?"

# AiSession::kThinkingBudgetBytes is 48000. Eighteen full-size thoughts is more
# than twice that, so the shrink pass alone cannot get under it - the numbers are
# chosen so the *oldest* end up cut and the newest do not, which is what the
# order of the pass is for.
THOUGHTS = 18
SIZE = 5000
BUDGET = 48000

root = tempfile.mkdtemp(prefix="errasynth_ai_budget_")
log = os.path.join(root, "stub.jsonl")

fails = []
total = [0]


def check(label, ok, detail):
    total[0] += 1
    print(("  PASS  " if ok else "  FAIL  ") + label + "   " + detail)
    if not ok:
        fails.append(label)


def read_lines(path):
    if not os.path.exists(path):
        return []
    with open(path, encoding="utf-8") as fh:
        return [line for line in fh if line.strip()]


def session_files(store):
    if not os.path.isdir(store):
        return set()
    return set(f for f in os.listdir(store)
               if f.endswith(".json") and f != "last.json")


def start_stub(mode=""):
    return subprocess.Popen(
        [PY, os.path.join(HERE, "ai_thinking_stub.py"), str(PORT)],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
        env=dict(os.environ, STUB_LOG=log, STUB_MODE=mode))


def stop(proc):
    proc.terminate()
    try:
        proc.wait(timeout=5)
    except Exception:                             # noqa: BLE001
        proc.kill()


def launch(seed, store, tag, extra=None):
    env = dict(os.environ)
    env["ERRA_SYNTH_TAB"] = "AI"
    env["ERRA_SYNTH_AI_ENDPOINT"] = "http://127.0.0.1:%d/plan" % PORT
    env["ERRA_SYNTH_AI_NOTES"] = os.path.join(root, "notes_%s.md" % tag)
    env["ERRA_AI_SESSION_DIR"] = store

    if seed is not None:
        env["ERRA_SYNTH_AI_SEND"] = seed

    for k, v in (extra or {}).items():
        env[k] = v

    return subprocess.Popen([EXE], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            env=env, cwd=HERE)


def wait_for(lines_from, deadline_seconds):
    deadline = time.time() + deadline_seconds
    while time.time() < deadline:
        time.sleep(0.5)
        lines = read_lines(log)[lines_from:]
        if lines:
            return lines
    return read_lines(log)[lines_from:]


def only_session(store):
    files = sorted(session_files(store))
    if len(files) != 1:
        return {}
    with open(os.path.join(store, files[0]), encoding="utf-8") as fh:
        return json.load(fh)


def seed_over_budget(store):
    """Grow the conversation the exe wrote into one that is over budget.

    A file dropped into the store is not enough: the standalone carries its own
    session id in its settings, so it adopts that id and never consults
    last.json - which means a hand-written file is simply not the conversation
    it opens. So a real turn happens first, and then the *same* file it wrote is
    given eighteen thoughts of 5000 bytes on top. That is also closer to the
    thing being tested: a conversation that grew over weeks.
    """
    offset = len(read_lines(log))
    seed_run = launch(SEED_A, store, "seed")
    try:
        wait_for(offset, 120)
        time.sleep(2.5)
    finally:
        stop(seed_run)

    files = sorted(session_files(store))
    if not files:
        return None

    path = os.path.join(store, files[0])
    with open(path, encoding="utf-8") as fh:
        doc = json.load(fh)

    injected = []
    for i in range(THOUGHTS):
        injected.append({"role": "user", "content": "question %02d" % i})
        injected.append({"role": "assistant", "content": "answer %02d" % i,
                         "_thinking": "x" * SIZE})

    doc["messages"] = injected + list(doc.get("messages") or [])

    with open(path, "w", encoding="utf-8") as fh:
        json.dump(doc, fh, ensure_ascii=False)

    return path


def thoughts_of(doc):
    out = []
    for m in doc.get("messages") or []:
        if isinstance(m, dict) and m.get("role") == "assistant":
            out.append((m, m.get("_thinking") or ""))
    return out


print("exe:   %s" % EXE)
print("store: %s" % root)

# ---- C: a Chinese question has to arrive as Chinese -------------------------
store_c = os.path.join(root, "utf8")
os.makedirs(store_c, exist_ok=True)

print()
print("C: a Chinese question through ERRA_SYNTH_AI_SEND")
stub = start_stub()
time.sleep(1.0)

c = launch(SEED_ZH, store_c, "utf8")
try:
    lines = wait_for(0, 120)
    time.sleep(2.0)
finally:
    stop(c)

request = {}
for line in lines:
    try:
        request = json.loads(line)
        break
    except Exception:                             # noqa: BLE001
        continue

sent = [m for m in (request.get("messages") or [])
        if isinstance(m, dict) and m.get("role") == "user"]

check("C1 the question reached the stub", bool(sent), "user messages=%d" % len(sent))
check("C2 it is the sentence that was seeded, character for character",
      any(m.get("content") == SEED_ZH for m in sent),
      "got %r" % (sent[0].get("content") if sent else None))
check("C3 and no replacement characters came along",
      "\ufffd" not in json.dumps(sent, ensure_ascii=False),
      "replacement chars=%d" % json.dumps(sent, ensure_ascii=False).count("\ufffd"))

# ---- A: the budget is enforced on the way in -------------------------------
store_a = os.path.join(root, "budget")
os.makedirs(store_a, exist_ok=True)

print()
print("A: a conversation grown to %d thoughts of %d bytes" % (THOUGHTS, SIZE))
seed_over_budget(store_a)

before = only_session(store_a)
before_total = sum(len(t) for _, t in thoughts_of(before))
check("A1 the grown file really is over budget", before_total > BUDGET,
      "%d bytes of thought in %d turns" % (before_total, len(thoughts_of(before))))

offset = len(read_lines(log))
a = launch(SEED_B, store_a, "budget")
try:
    wait_for(offset, 120)
    time.sleep(2.5)
finally:
    stop(a)

doc_a = only_session(store_a)
rows = thoughts_of(doc_a)
after_total = sum(len(t) for _, t in rows)

check("A2 every thought is still attached to a message", len(rows) >= THOUGHTS,
      "assistant messages=%d" % len(rows))
check("A3 the total came back under the budget", after_total <= BUDGET,
      "%d bytes (was %d)" % (after_total, before_total))
check("A4 nothing in the file is larger than it was",
      all(len(t) <= SIZE for _, t in rows),
      "largest=%d" % max((len(t) for _, t in rows), default=0))

shrunk = [m for m, t in rows if 0 < len(t) <= 1000 and "_thinkingChars" in m]
whole = [m for m, t in rows if len(t) == SIZE]

check("A5 the oldest were shrunk rather than dropped", len(shrunk) >= 10,
      "shrunk=%d whole=%d" % (len(shrunk), len(whole)))
check("A6 a shrunk thought still reports what it was",
      all(m.get("_thinkingChars", 0) >= 1000 for m in shrunk),
      "counts=%s" % [m.get("_thinkingChars") for m in shrunk][:4])
check("A7 and the newest were left alone", len(whole) >= 6,
      "whole=%d (the last turn is the one on screen)" % len(whole))
check("A8 the heads are what was kept, not the tails",
      all(t.startswith("x") for m, t in rows
          if len(t) <= 1000 and m.get("_thinkingChars")),
      "sample=%r" % (next((t[:8] for m, t in rows
                           if len(t) <= 1000 and m.get("_thinkingChars")), "")))

# ---- B: a turn stopped mid-thought ----------------------------------------
stop(stub)

store_b = os.path.join(root, "stopped")
os.makedirs(store_b, exist_ok=True)

print()
print("B: STOP pressed 6 s in, while the slow stream is still thinking")
stub = start_stub("slow")
time.sleep(1.0)

b = launch(SEED_A, store_b, "stopped", {"ERRA_SYNTH_AI_STOP_MS": "6000"})
try:
    time.sleep(22.0)                # the stop, the unwind, the save on the way out
finally:
    stop(b)

doc_b = only_session(store_b)
msgs_b = doc_b.get("messages") or []

check("B1 the turn left a user question", any(m.get("role") == "user" for m in msgs_b),
      "roles=%s" % [m.get("role") for m in msgs_b])
check("B2 and a message for the half round", any(m.get("role") == "assistant" for m in msgs_b),
      "roles=%s" % [m.get("role") for m in msgs_b])

half = next((m for m in msgs_b
             if m.get("role") == "assistant" and not (m.get("content") or "")), {})
check("B3 that message carries the thought the user watched",
      THOUGHT_MARK in (half.get("_thinking") or ""),
      "%d bytes, starts %r" % (len(half.get("_thinking") or ""),
                               (half.get("_thinking") or "")[:20]))
check("B4 and has no answer in it, because none existed",
      (half.get("content") or "") == "", "content=%r" % half.get("content"))

# Cold start on the same store: what travels out is the question and the empty
# answer, never the thought.
offset = len(read_lines(log))
b2 = launch(SEED_B, store_b, "stopped2")
try:
    lines = wait_for(offset, 90)
    time.sleep(1.0)
finally:
    stop(b2)

request = {}
for line in lines:
    try:
        request = json.loads(line)
        break
    except Exception:                             # noqa: BLE001
        continue

body = [m for m in (request.get("messages") or []) if isinstance(m, dict)]
check("B5 the half round came back into the history",
      any(m.get("role") == "assistant" and (m.get("content") or "") == "" for m in body),
      "roles=%s" % [m.get("role") for m in body][:8])
check("B6 the thought did not travel with it",
      "_thinking" not in json.dumps(body), "found=%s" % ("_thinking" in json.dumps(body)))

# ---- the picture, since "a folded line with nothing under it" is a claim
#      about the screen ------------------------------------------------------
print()
print("B': the restored window, photographed")
shot = os.path.join(HERE, "..", "_ws", "shots_ai", "stopped_round.png")
os.makedirs(os.path.dirname(os.path.abspath(shot)), exist_ok=True)

b3 = launch(None, store_b, "stopped3")
try:
    time.sleep(8.0)
    try:
        import _win_capture
        _win_capture.capture().save(os.path.abspath(shot))
        check("B7 the restored window was photographed", True, os.path.abspath(shot))
    except Exception as exc:                      # noqa: BLE001
        check("B7 the restored window was photographed", False, repr(exc))
finally:
    stop(b3)

stop(stub)

print()
print("checks=%d pass=%d fail=%d" % (total[0], total[0] - len(fails), len(fails)))
print("store left at %s" % root)

sys.exit(1 if fails else 0)
