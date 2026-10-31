"""Replies to the AI page with a refusal you choose, and records what it sent.

    python tools/ai_400_probe.py --case astra          (PORT=8099 to move it)

Point the AI page's address at http://127.0.0.1:<port>, type a model name, and
send one message. What comes back is a 400 shaped like the one a service sends,
so the page's own sentence can be read without a key, a network or a bill.

The request body is printed and appended to a jsonl outside the repo, because
the interesting half of "the request was refused" is what the request contained:
whether temperature went out, whether tools did, and under which name the token
cap travelled. A probe that only showed the reply would answer none of that.

The cases are the refusals worth being able to reproduce, and they are chosen to
include the two that must NOT be classified as model problems - an ordinary 400
and our own broken schema:

    ok           a minimal answer, for what a good request looks like
    astra        function tools are not supported on /v1/chat/completions
    temperature  'temperature' does not support 0.4 with this model
    reasoning    reasoning_effort does not support 'none'
    plain        an ordinary 400 (context length) - the false-positive control
    schema       our own malformed tool schema - must not blame the model

It answers --count requests and exits, so a script can drive it as well as a
person. A streamed request gets a whole JSON reply rather than an SSE stream:
the page reads a non-streamed body back from the same socket, which is the
fallback it already has for servers that ignore "stream" (see AIProvider.h).
"""
import argparse
import json
import os
import sys
import tempfile
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

PORT = int(os.environ.get("PORT", "8099"))

# Outside the repo: a probe run should not leave a file the next `git status`
# has to explain. Override with --record to keep one deliberately.
RECORD = os.path.join(tempfile.gettempdir(), "errasynth_ai_400_probe.jsonl")

CASES = {
    # A refusal is one code and several causes; this is the one a reasoning
    # model produces, and the one that has a cure worth naming.
    "astra": (400, {
        "error": {
            "message": "Function tools with reasoning_effort are not supported for "
                       "gpt-6-astra in /v1/chat/completions. To use function tools, "
                       "use /v1/responses or set reasoning_effort to 'none'.",
            "type": "invalid_request_error",
            "param": "tools",
            "code": "unsupported_endpoint",
        }
    }),
    "temperature": (400, {
        "error": {
            "message": "Unsupported value: 'temperature' does not support 0.4 with "
                       "this model. Only the default (1) value is supported.",
            "type": "invalid_request_error",
            "param": "temperature",
            "code": "unsupported_value",
        }
    }),
    "reasoning": (400, {
        "error": {
            "message": "'reasoning_effort' does not support 'none' with this model. "
                       "Supported values are: 'low', 'medium', 'high', 'xhigh'.",
            "type": "invalid_request_error",
            "param": "reasoning_effort",
        }
    }),
    "plain": (400, {
        "error": {
            "message": "This model's maximum context length is 8192 tokens.",
            "code": "context_length_exceeded",
        }
    }),
    "schema": (400, {
        "error": {
            "message": "Invalid schema for function 'set': "
                       "tools[0].function.parameters is not supported.",
            "param": "tools",
        }
    }),
    "ok": (200, {
        "id": "probe-1",
        "object": "chat.completion",
        "model": "probe",
        "choices": [{"index": 0, "finish_reason": "stop",
                     "message": {"role": "assistant", "content": "the probe answered"}}],
    }),
}


def summarise(body):
    """The few facts a request is being probed for, in the order they matter."""
    lines = []
    if not isinstance(body, dict):
        return ["body was not a JSON object"]

    lines.append("model:   " + str(body.get("model", "(absent)")))

    # The whole reason this probe exists: an absent field and a field set to
    # something harmless look identical in the reply, and only one of them is
    # accepted by a reasoning model.
    if "temperature" in body:
        lines.append("temperature: %s  <-- sent" % body["temperature"])
    else:
        lines.append("temperature: ABSENT")

    for cap in ("max_tokens", "max_completion_tokens"):
        if cap in body:
            lines.append("%s: %s" % (cap, body[cap]))

    tools = body.get("tools")
    if isinstance(tools, list):
        names = [t.get("function", {}).get("name") for t in tools]
        lines.append("tools: %d (%s...)" % (len(tools), ", ".join(n or "?" for n in names[:4])))
        lines.append("tool_choice: %s" % body.get("tool_choice", "(absent)"))
    else:
        lines.append("tools: ABSENT")

    msgs = body.get("messages")
    if isinstance(msgs, list):
        lines.append("messages: %d (%s)" % (len(msgs), ", ".join(m.get("role", "?") for m in msgs)))

    # Any other top-level field is a surprise worth seeing rather than hiding.
    known = {"model", "messages", "temperature", "max_tokens", "max_completion_tokens",
             "tools", "tool_choice", "stream"}
    extra = sorted(set(body) - known)
    if extra:
        lines.append("also:    " + ", ".join(extra))

    return lines


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    counter = 0
    lock = threading.Lock()

    def log_message(self, fmt, *args):
        pass                      # the summary below is the log

    def do_GET(self):
        # The page does not GET anything, but a browser checking the port should
        # not look like a failure.
        self.reply(200, {"ok": True, "case": self.server.case})

    def do_POST(self):
        n = int(self.headers.get("Content-Length") or 0)
        raw = self.rfile.read(n) if n else b""

        try:
            body = json.loads(raw.decode("utf-8"))
        except Exception:
            body = None

        print("\n=== request %s %s ===" % (self.server.case, self.path))
        for line in summarise(body):
            print("  " + line)

        if raw:
            with open(self.server.record, "ab") as f:
                f.write(raw + b"\n")
            print("  recorded: %s" % self.server.record)

        status, payload = CASES[self.server.case]
        self.reply(status, payload)

        with Handler.lock:
            Handler.counter += 1
            done = Handler.counter >= self.server.count
        if done:
            # Shutting down from the handler thread deadlocks serve_forever, so
            # it happens on a thread that is allowed to wait for it.
            threading.Thread(target=self.server.shutdown, daemon=True).start()

    def reply(self, status, payload):
        data = json.dumps(payload).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--case", default="astra", choices=sorted(CASES))
    ap.add_argument("--port", type=int, default=PORT)
    ap.add_argument("--count", type=int, default=1,
                    help="how many requests to answer before exiting (default 1)")
    ap.add_argument("--record", default=RECORD,
                    help="jsonl file the request bodies are appended to")
    args = ap.parse_args()

    server = ThreadingHTTPServer(("127.0.0.1", args.port), Handler)
    server.case = args.case
    server.count = args.count
    server.record = args.record

    status, _ = CASES[args.case]
    print("serving %s on http://127.0.0.1:%d  (case=%s, status=%d, count=%d)"
          % (args.case, args.port, args.case, status, args.count))
    print("point the AI page's address at http://127.0.0.1:%d" % args.port)

    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()

    print("\nanswered %d request(s)" % Handler.counter)
    return 0 if Handler.counter else 1


if __name__ == "__main__":
    sys.exit(main())
