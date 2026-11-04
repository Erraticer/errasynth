"""Does the model's thinking survive the window closing?

    python tools/ai_thinking_probe.py            (LIVE_EXE=<path> for another build)

The thinking used to be a page-only thing: it arrived on a stream, was drawn in
the answer's bubble, and died with the window - reopening showed the answer with
no account of how the model got there. It now rides with the assistant message
it belongs to, under a private key, and this is the probe that says so from
outside the process:

  1. run A does one whole turn against a streaming stub and is killed - nothing
     but the end-of-turn save can be responsible for what survived;
  2. the session file is read back: the thought is in it, the answer is not
     contaminated by it, and the version is the one that has the key;
  3. run A' repeats with a thought past the store's cap, on a store of its own,
     so the truncation branch is exercised by the real code rather than by an
     edited file;
  4. run B is started cold and its *first* request read back off the stub: the
     conversation came back, and the thought did not come back with it - that
     last part is the whole safety property, because a thought sent back to the
     model would be a thought the model is told it said, and an unknown field on
     an assistant message is a 400 on the stricter services;
  5. run C opens the window with no question and is photographed, because
     "restored" is a claim about what is on screen and the file cannot say it.

The stub speaks SSE and is the only one in tools/ that does: the thought arrives
as delta.reasoning_content frames, and a stub that answers one JSON object has
no thinking in it at all.
"""
import json
import os
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
PY = sys.executable
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "scripts"))

RELEASE = r"ErraSynth_artefacts\Release\Standalone\ErraSynth.exe"
CANDIDATES = [os.path.join(t, RELEASE) for t in (r"C:\osb", r"D:\osb-ws_preset")]
EXE = os.environ.get("LIVE_EXE") or next(
    (c for c in CANDIDATES if os.path.exists(c)), CANDIDATES[0])
PORT = int(os.environ.get("STUB_PORT", "8194"))

SEED_A = "make it brighter"
SEED_B = "and now?"
ANSWER_MARK = "[answered]"
THOUGHT_MARK = "[thought-"

# 6000 characters of deliberation, against AiPage::kMaxStoredThinking = 4000.
LONG = 6000

root = tempfile.mkdtemp(prefix="errasynth_ai_thinking_")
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


def launch(seed, store, tag, shot=None):
    env = dict(os.environ)
    env["ERRA_SYNTH_TAB"] = "AI"
    env["ERRA_SYNTH_AI_ENDPOINT"] = "http://127.0.0.1:%d/plan" % PORT
    env["ERRA_SYNTH_AI_NOTES"] = os.path.join(root, "notes_%s.md" % tag)
    env["ERRA_AI_SESSION_DIR"] = store
    if seed is not None:
        env["ERRA_SYNTH_AI_SEND"] = seed
    return subprocess.Popen([EXE], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            env=env, cwd=HERE)


def wait_for_request(start, deadline_seconds):
    deadline = time.time() + deadline_seconds
    while time.time() < deadline:
        time.sleep(0.5)
        lines = read_lines(log)[start:]
        if lines:
            return lines
    return read_lines(log)[start:]


def stop(proc):
    proc.terminate()
    try:
        proc.wait(timeout=5)
    except Exception:                             # noqa: BLE001
        proc.kill()


def start_stub(mode=""):
    return subprocess.Popen(
        [PY, os.path.join(HERE, "ai_thinking_stub.py"), str(PORT)],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
        env=dict(os.environ, STUB_LOG=log, STUB_MODE=mode))


def only_session(store):
    files = sorted(session_files(store))
    if len(files) != 1:
        return {}
    with open(os.path.join(store, files[0]), encoding="utf-8") as fh:
        return json.load(fh)


def assistant_with_thought(doc):
    for m in doc.get("messages") or []:
        if isinstance(m, dict) and m.get("role") == "assistant" and m.get("_thinking"):
            return m
    return {}


def first_request_from(lines):
    for line in lines:
        try:
            return json.loads(line)
        except Exception:                         # noqa: BLE001
            continue
    return {}


# ---- run A: a short thought, then killed ------------------------------------
store_a = os.path.join(root, "short")
os.makedirs(store_a, exist_ok=True)

stub = start_stub()
time.sleep(1.0)

print("exe: %s" % EXE)
print("store: %s" % store_a)
print("run A: one whole turn, then killed")
a = launch(SEED_A, store_a, "a")
try:
    first = wait_for_request(0, 120)
    time.sleep(2.5)                 # let the turn end and the save land
finally:
    stop(a)

doc = only_session(store_a)
check("the turn left exactly one session file", bool(doc),
      "files=%s" % sorted(session_files(store_a)))
check("the file is the version that carries the thinking", doc.get("version") == 2,
      "version=%s" % doc.get("version"))

msg = assistant_with_thought(doc)
thought = msg.get("_thinking", "")
check("the thought was written with the answer", THOUGHT_MARK in thought,
      "%d chars, starts %r" % (len(thought), thought[:24]))
check("and it is the whole thought, not a summary", thought.count(THOUGHT_MARK) >= 12,
      "frames=%d" % thought.count(THOUGHT_MARK))
check("it is not marked truncated when it was not",
      "_thinkingChars" not in msg, "keys=%s" % sorted(msg))
check("the answer itself does not carry the thought",
      THOUGHT_MARK not in str(msg.get("content", "")),
      "content=%r" % str(msg.get("content", ""))[:40])
check("the answer is still there", ANSWER_MARK in str(msg.get("content", "")),
      "content=%r" % str(msg.get("content", ""))[:40])

# ---- run B: cold start, the next request read back -------------------------
print()
print("run B: started cold with a different question, first request read")
offset = len(read_lines(log))
b = launch(SEED_B, store_a, "b")
try:
    wait_for_request(offset, 90)
    time.sleep(1.0)
    lines = read_lines(log)[offset:]
finally:
    stop(b)

request = first_request_from(lines)
body = [m for m in (request.get("messages") or []) if isinstance(m, dict)]
roles = [m.get("role") for m in body]

check("run B reached the stub at all", bool(body), "messages=%d" % len(body))
check("the conversation came back off the disk",
      any(SEED_A in str(m.get("content", "")) for m in body if m.get("role") == "user"),
      "roles=%s" % roles[:8])
check("the thought did not come back with it",
      "_thinking" not in json.dumps(body), "found=%s"
      % ("_thinking" in json.dumps(body)))
check("nor did its length", "_thinkingChars" not in json.dumps(body),
      "found=%s" % ("_thinkingChars" in json.dumps(body)))
check("the answer the thought explained is still in the history",
      any(ANSWER_MARK in str(m.get("content", "")) for m in body
          if m.get("role") == "assistant"), "roles=%s" % roles[:8])

stop(stub)

# ---- run A': a thought past the store's cap --------------------------------
store_l = os.path.join(root, "long")
os.makedirs(store_l, exist_ok=True)

print()
print("run A': a %d-character thought, against the 4000-character cap" % LONG)
stub = start_stub("long")
time.sleep(1.0)
a2 = launch(SEED_A, store_l, "long")
try:
    wait_for_request(0, 120)
    time.sleep(2.5)
finally:
    stop(a2)
stop(stub)

doc_l = only_session(store_l)
msg_l = assistant_with_thought(doc_l)
kept = msg_l.get("_thinking", "")
counted = msg_l.get("_thinkingChars", 0)
check("the long thought reached the store", bool(kept), "kept=%d" % len(kept))
check("it was cut at the cap", len(kept.encode("utf-8")) <= 4000,
      "kept=%d bytes" % len(kept.encode("utf-8")))
check("and the cut is not silent - the length it had is kept beside it",
      counted >= LONG, "_thinkingChars=%s" % counted)
check("what was kept is the head of the thought, not a tail",
      kept.startswith("[thought-00]"), "starts %r" % kept[:24])

# ---- run C: the window, restored, photographed -----------------------------
print()
print("run C: the window opened with no question, and photographed")
shot = os.path.join(HERE, "..", "_ws", "shots_ai", "thought_restored.png")
os.makedirs(os.path.dirname(os.path.abspath(shot)), exist_ok=True)

c = launch(None, store_a, "c")
try:
    time.sleep(8.0)                 # window up, transcript restored
    try:
        import _win_capture
        img = _win_capture.capture()      # PrintWindow(PW_RENDERFULLCONTENT)
        img.save(os.path.abspath(shot))
        check("the restored window was photographed", True, os.path.abspath(shot))
    except Exception as exc:                  # noqa: BLE001
        check("the restored window was photographed", False, repr(exc))
finally:
    stop(c)

print()
print("checks=%d pass=%d fail=%d" % (total[0], total[0] - len(fails), len(fails)))
print("store left at %s" % root)

sys.exit(1 if fails else 0)
