"""Does the conversation survive the plugin window closing?

    python tools/ai_session_probe.py            (LIVE_EXE=<path> for another build)

The whole reason the conversation was moved from the AI page to the processor is
that the page dies with the window. A cross-process probe cannot press the
window's X, so this tests the harder half of the same thing: two runs of the
standalone, with the first one killed rather than exited, so nothing but the
end-of-turn save can be responsible for what survived.

  1. run A does one whole turn against the measure stub (three tool calls, then
     an answer), seeded with SEED_A - that is what writes the session to disk;
  2. run A is terminated;
  3. run B is started with a different seed and its *first* request inspected.
     If the conversation came back it already carries SEED_A's message and the
     `tool` replies, which is also why the stub answers it immediately instead of
     asking for the same calls again, and why no second session file appears.

Where the files live: a folder of its own, handed over through
ERRA_AI_SESSION_DIR. It has to be a hook inside the plugin rather than an
environment variable JUCE already reads - userApplicationDataDirectory comes from
SHGetKnownFolderPath, so pointing %APPDATA% somewhere else does nothing, and the
probe used to work in the real folder and clean up afterwards. That was wrong in
a way this run found: the standalone hands the plugin its own saved state, so
the fourth chunk (the session id) made run A *adopt* the last conversation
instead of starting a fresh one. Nothing appeared as "new", six assertions failed
- and worse, every run appended two messages to a real conversation on the way
past. A private folder removes both problems at once.
"""
import json
import os
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
PY = sys.executable

# C:\osb is main's build tree, so it is the one worth defaulting to; the branch
# tree is a fallback only because a branch may be built while main is not.
RELEASE = r"ErraSynth_artefacts\Release\Standalone\ErraSynth.exe"
CANDIDATES = [os.path.join(t, RELEASE) for t in (r"C:\osb", r"D:\osb-ws_agent-preset")]
EXE = os.environ.get("LIVE_EXE") or next(
    (c for c in CANDIDATES if os.path.exists(c)), CANDIDATES[0])
PORT = int(os.environ.get("STUB_PORT", "8193"))

SEED_A = "measure, change, measure"
SEED_B = "second look"
SEED_C = "are you still there"
SEED_D = "and now?"

# The stub answers two kinds of "this request is not one a provider would take"
# with a 400 and a marker line, so a probe run can fail on the malformed thing
# itself instead of timing out waiting for a reply that will never come.
MARKERS = ("__schema_problem__", "__pairing_problem__")

root = tempfile.mkdtemp(prefix="errasynth_ai_session_")
sessions = os.path.join(root, "sessions")
os.makedirs(sessions, exist_ok=True)
last_path = os.path.join(sessions, "last.json")
log = os.path.join(root, "stub.jsonl")
trace = os.path.join(root, "session_trace.txt")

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


def session_files():
    if not os.path.isdir(sessions):
        return set()
    return set(f for f in os.listdir(sessions)
               if f.endswith(".json") and f != "last.json")


def launch(seed, tag):
    env = dict(os.environ)
    env["ERRA_SYNTH_TAB"] = "AI"
    env["ERRA_SYNTH_AI_ENDPOINT"] = "http://127.0.0.1:%d/plan" % PORT
    env["ERRA_SYNTH_AI_SEND"] = seed
    env["ERRA_SYNTH_AI_NOTES"] = os.path.join(root, "notes_%s.md" % tag)
    # The private store. Without this the probe writes into the user's own
    # conversations, and the standalone's saved state makes run A adopt the last
    # one instead of starting fresh - see the module docstring.
    env["ERRA_AI_SESSION_DIR"] = sessions
    # Which of the four ways this instance got its id - the only thing that can
    # tell "resumed" from "started fresh" when the answer is an empty transcript.
    env["ERRA_AI_SESSION_TRACE"] = trace
    return subprocess.Popen([EXE], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            env=env, cwd=HERE)


def wait_for_request(start, deadline_seconds, need_tool=False):
    deadline = time.time() + deadline_seconds
    while time.time() < deadline:
        time.sleep(0.5)
        lines = read_lines(log)[start:]
        if any(any(k in line for k in MARKERS) for line in lines):
            return lines
        if need_tool:
            if any('"role": "tool"' in line or '"role":"tool"' in line for line in lines):
                return lines
        elif lines:
            return lines
    return read_lines(log)[start:]


def pairing_ok(msgs):
    """The same rule the stub and every provider enforce, written out here so a
    conversation that came back from disk can be judged without a round trip."""
    i = 0
    while i < len(msgs):
        m = msgs[i]
        if not isinstance(m, dict):
            i += 1
            continue
        if m.get("role") == "tool":
            return False, "orphaned 'tool' reply at index %d" % i
        calls = m.get("tool_calls") if m.get("role") == "assistant" else None
        if not isinstance(calls, list) or not calls:
            i += 1
            continue
        ids = [c.get("id") for c in calls if isinstance(c, dict)]
        j = i + 1
        got = []
        while j < len(msgs) and isinstance(msgs[j], dict) and msgs[j].get("role") == "tool":
            got.append(msgs[j].get("tool_call_id"))
            j += 1
        if len(got) < len(ids):
            return False, ("index %d asks for %d tools, %d replies follow"
                           % (i, len(ids), len(got)))
        if set(got[:len(ids)]) != set(ids):
            return False, "index %d: replies %s do not answer %s" % (i, got, ids)
        i = j
    return True, "ok"


def stop(proc):
    proc.terminate()
    try:
        proc.wait(timeout=5)
    except Exception:                             # noqa: BLE001
        proc.kill()


before = session_files()          # empty: the folder was created for this run
created = set()

# Run A no longer needs last.json taken away. The pointer lives in this private
# folder, so there is nothing to resume from - and removing it from the real
# folder never worked anyway: the standalone hands the plugin its own saved
# state, and the session id in that state is enough for run A to adopt the last
# conversation with no pointer involved. That is what made this probe report six
# failures on a build that was working, and append to a real conversation while
# doing it.

try:
    stub = subprocess.Popen([PY, os.path.join(HERE, "ai_measure_stub.py"), str(PORT)],
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            env=dict(os.environ, STUB_LOG=log))
    time.sleep(1.0)

    print("exe: %s" % EXE)
    print("store: %s" % sessions)
    print("run A: one whole turn, then killed")
    a = launch(SEED_A, "a")
    try:
        first = wait_for_request(0, 120)
        bad = [line for line in first if any(k in line for k in MARKERS)]
        if bad:
            key = next(k for k in MARKERS if k in bad[0])
            check("run A's first request is one a provider accepts", False,
                  json.loads(bad[0])[key])
        # The turn is over when the stub has answered the round that carried the
        # tool replies.
        wait_for_request(len(first), 90, need_tool=True)
        time.sleep(2.0)                 # let the turn finish and the save land
    finally:
        stop(a)

    created = session_files() - before
    print("sessions written by run A: %s" % (sorted(created) or "none"))
    check("the turn left exactly one session file", len(created) == 1,
          "new=%s" % sorted(created))

    doc = {}
    name = sorted(created)[0] if created else ""
    if name:
        with open(os.path.join(sessions, name), encoding="utf-8") as fh:
            doc = json.load(fh)

    messages = [m for m in (doc.get("messages") or []) if isinstance(m, dict)]
    roles = [m.get("role") for m in messages]
    check("the file is a versioned session", doc.get("version") == 2,
          "version=%s id=%s" % (doc.get("version"), doc.get("id")))
    check("it holds the exchange, not just the answer",
          "user" in roles and "assistant" in roles, "roles=%s" % roles)
    check("it holds the tool replies too", roles.count("tool") == 3,
          "tool replies=%d" % roles.count("tool"))
    check("the user's own words are in it",
          any(SEED_A in str(m.get("content", "")) for m in messages
              if m.get("role") == "user"), "seed=%r" % SEED_A)
    check("the standalone is pointed at it",
          os.path.exists(last_path) and json.load(open(last_path, encoding="utf-8")).get("id")
          == doc.get("id"), "id=%s" % doc.get("id"))

    print()
    print("run B: started cold with a different seed, first request read")
    offset = len(read_lines(log))
    b = launch(SEED_B, "b")
    try:
        lines = wait_for_request(offset, 90)
        time.sleep(1.0)
        lines = read_lines(log)[offset:]
    finally:
        stop(b)

    if not lines:
        check("run B reached the stub at all", False, "no request logged")
    else:
        request = {}
        for line in lines:
            try:
                request = json.loads(line)
                break
            except Exception:                     # noqa: BLE001
                continue

        body = [m for m in (request.get("messages") or []) if isinstance(m, dict)]
        roles_b = [m.get("role") for m in body]

        check("run B's first request carries run A's question",
              any(SEED_A in str(m.get("content", "")) for m in body
                  if m.get("role") == "user"),
              "messages=%d roles=%s" % (len(body), roles_b[:8]))
        check("and the tool replies that went with it", roles_b.count("tool") == 3,
              "tool replies=%d" % roles_b.count("tool"))
        check("so the stub had nothing new to ask for", len(lines) == 1,
              "requests=%d" % len(lines))
        check("and no second session was started",
              (session_files() - before) == created,
              "files now=%s" % sorted(session_files() - before))

        paired, why = pairing_ok(body)
        check("the conversation that came off the disk pairs up", paired, why)

    print()
    print("run C: a half round with a question after it, cold start")
    # The exact shape behind the 400 a user reported on 2026-10-29: one assistant
    # message asking for two tools, one reply, and then the next question. The
    # broken round is now *interior*, which is what a tail-shaped check cannot
    # see, and what made the failure permanent for the rest of the session.
    # Pressing STOP inside a tool is not something a cross-process probe can do,
    # so the file is edited instead - which also covers the other half of the
    # repair, the one that runs on load.
    if name:
        with open(os.path.join(sessions, name), encoding="utf-8") as fh:
            doc = json.load(fh)
        doc["messages"] = (doc.get("messages") or []) + [
            {"role": "assistant", "content": "", "tool_calls": [
                {"id": "call_half_1", "type": "function",
                 "function": {"name": "set_many", "arguments": "{}"}},
                {"id": "call_half_2", "type": "function",
                 "function": {"name": "set_many", "arguments": "{}"}}]},
            {"role": "tool", "tool_call_id": "call_half_1", "content": "{\"ok\":true}"},
            {"role": "user", "content": SEED_C},
        ]
        with open(os.path.join(sessions, name), "w", encoding="utf-8") as fh:
            json.dump(doc, fh, ensure_ascii=False)

    offset = len(read_lines(log))
    c = launch(SEED_D, "c")
    try:
        lines = wait_for_request(offset, 90)
        time.sleep(1.0)
        lines = read_lines(log)[offset:]
    finally:
        stop(c)

    if not lines:
        check("run C reached the stub at all", False, "no request logged")
    else:
        bad = [line for line in lines if any(k in line for k in MARKERS)]
        if bad:
            key = next(k for k in MARKERS if k in bad[0])
            check("run C's request is one a provider accepts", False,
                  json.loads(bad[0])[key])
        else:
            request = {}
            for line in lines:
                try:
                    request = json.loads(line)
                    break
                except Exception:                 # noqa: BLE001
                    continue

            body = [m for m in (request.get("messages") or []) if isinstance(m, dict)]
            tooled = sum(1 for m in body if m.get("role") == "tool")

            paired, why = pairing_ok(body)
            check("the half round never reaches the provider", paired, why)
            check("neither of its calls is still named",
                  not any(("call_half_%d" % k) in json.dumps(body) for k in (1, 2)),
                  "half ids present=%s"
                  % [k for k in (1, 2) if ("call_half_%d" % k) in json.dumps(body)])
            check("the question buried behind it is still asked",
                  any(SEED_C in str(m.get("content", "")) for m in body
                      if m.get("role") == "user"),
                  "messages=%d" % len(body))
            check("and the round before it was not collaterally dropped",
                  tooled >= 3, "tool replies=%d" % tooled)

    # The file this run wrote back is part of the same claim: `save` settles the
    # array on its way out, so what is left on disk is already sendable.
    if name and os.path.exists(os.path.join(sessions, name)):
        with open(os.path.join(sessions, name), encoding="utf-8") as fh:
            after = json.load(fh)
        paired, why = pairing_ok(after.get("messages") or [])
        check("what run C wrote back is clean as well", paired, why)

    stop(stub)
finally:
    # Nothing to put back: the store was a folder of its own and it is left in
    # place under %TEMP% so a failed run can be read afterwards.
    pass

print()
print("checks=%d pass=%d fail=%d" % (total[0], total[0] - len(fails), len(fails)))

if os.path.exists(trace):
    print()
    print("session trace (ERRA_AI_SESSION_TRACE):")
    for line in read_lines(trace)[-20:]:
        print("  " + line.rstrip())

sys.exit(1 if fails else 0)
