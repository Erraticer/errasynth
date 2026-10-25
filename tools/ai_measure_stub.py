"""A stand-in model that closes the measure loop in one round.

The point is not that `measure` returns numbers - the command-level probe proves
that. The point is that a change can now be *verified by the model itself*: take
a reading, write a control, take another reading, and the second has to show the
move. So the stub asks for exactly that, in that order, and the probe compares
what came back through the tool messages.

Filter 1 is switched on for the second reading on purpose: at the patch's default
`filter_1_cutoff` does nothing because `filter_1_on` is 0, which is the same
mistake a model makes when it shapes without checking.

usage: ai_measure_stub.py <port>     (STUB_LOG=<file> for the request log)
"""
import json
import os
import sys
from http.server import BaseHTTPRequestHandler, HTTPServer

PORT = int(sys.argv[1])
LOG = os.environ.get("STUB_LOG", "errasynth_ai_tool_probe.jsonl")

CALLS = [
    # 1. The "before" reading. Filter 1 is off at this point, so this is the raw
    #    oscillator: bright, and the baseline everything else is compared with.
    ("measure", {"note": 60, "seconds": 1.0}),
    # 2. One idea, one write: open Filter 1 and close it down to 40 (60 is the
    #    default, and the scale is semitones, so this is most of an octave down).
    ("set_many", {"values": {"filter_1_on": 1, "filter_1_cutoff": 40}}),
    # 3. The "after" reading, with the same note and the same length - the
    #    fingerprint is only comparable between identical calls.
    ("measure", {"note": 60, "seconds": 1.0}),
]


def schema_problems(tools):
    """What a provider refuses the request for, before it answers anything."""
    if tools is None:
        return []
    if not isinstance(tools, list):
        return ['tools is not of type "array"']

    problems = []
    for i, t in enumerate(tools):
        if not isinstance(t, dict):
            problems.append("tools[%d] is not an object" % i)
            continue
        fn = t.get("function")
        if not isinstance(fn, dict):
            problems.append("tools[%d].function is missing" % i)
            continue

        name = fn.get("name", "?")
        params = fn.get("parameters")
        if not isinstance(params, dict):
            problems.append('Invalid schema for function \'%s\': parameters is not '
                            'of type "object"' % name)
            continue
        if params.get("type") != "object":
            problems.append('Invalid schema for function \'%s\': parameters.type is '
                            'not "object"' % name)

        props = params.get("properties")
        if not isinstance(props, dict):
            problems.append('Invalid schema for function \'%s\': properties is not '
                            'of type "object"' % name)
            props = {}

        if "required" in params:
            need = params["required"]
            if not isinstance(need, list):
                problems.append('Invalid schema for function \'%s\': %s is not of '
                                'type "array"' % (name, json.dumps(need)))
            else:
                for r in need:
                    if not isinstance(r, str):
                        problems.append('required entry %r is not a string' % (r,))
                    elif r not in props:
                        problems.append('required name %r is not in properties' % r)
    return problems


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *a):                    # quiet the default stderr line
        pass

    def do_POST(self):
        n = int(self.headers.get("Content-Length", "0"))
        body = self.rfile.read(n).decode("utf-8", "replace")
        with open(LOG, "a", encoding="utf-8") as fh:
            fh.write(body + "\n")

        try:
            req = json.loads(body)
        except Exception:                         # noqa: BLE001
            req = {}

        # The tools array is checked the way a provider checks it, because a stub
        # that answers anything answers a malformed schema too. That is exactly
        # how "measure" shipped with `required: {}` - valid JSON, valid-looking
        # code, and a 400 on the user's first message while every offline check
        # and this stub stayed green. If these checks fire, the probe fails
        # instead of the user.
        problems = schema_problems(req.get("tools"))
        if problems:
            # Leave a marker the probe can fail on immediately: without it the
            # probe waits out its whole deadline for a tool message that the
            # editor can never produce, and says "no tool came back" instead of
            # naming the malformed function.
            with open(LOG, "a", encoding="utf-8") as fh:
                fh.write(json.dumps({"__schema_problem__": problems[0]}) + "\n")

            out = json.dumps({"error": {"message": problems[0],
                                        "type": "invalid_request_error",
                                        "param": "tools"}}).encode()
            self.send_response(400)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(out)))
            self.end_headers()
            self.wfile.write(out)
            return

        msgs = req.get("messages", [])
        answered = any(m.get("role") == "tool" for m in msgs)

        if answered:
            msg = {"role": "assistant", "content": "done"}
        else:
            msg = {"role": "assistant", "content": None,
                   "tool_calls": [{"id": "call_%d" % i, "type": "function",
                                   "function": {"name": name,
                                                "arguments": json.dumps(args)}}
                                  for i, (name, args) in enumerate(CALLS)]}

        out = json.dumps({"id": "stub", "object": "chat.completion",
                          "choices": [{"index": 0, "message": msg,
                                       "finish_reason": "stop"}]}).encode()
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(out)))
        self.end_headers()
        self.wfile.write(out)


HTTPServer(("127.0.0.1", PORT), Handler).serve_forever()
