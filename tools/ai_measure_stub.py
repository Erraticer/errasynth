"""A stand-in model that closes the measure loop in one round.

The point is not that `measure` returns numbers - the command-level probe proves
that. The point is that a change can now be *verified by the model itself*: take
a reading, write a control, take another reading, and the second has to show the
move. So the stub asks for exactly that, in that order, and the probe compares
what came back through the tool messages.

Filter 1 is switched on for the second reading on purpose: at the patch's default
`filter_1_cutoff` does nothing because `filter_1_on` is 0, which is the same
mistake a model makes when it shapes without checking.

usage: ai_measure_stub.py <port>     (STUB_LOG=<file> for the request log,
                                     STUB_MODE=hold to press a chord instead and
                                     never release it - ai_note_probe.py)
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


# A second scripted turn, chosen by STUB_MODE. The model presses a chord and then
# answers without releasing it - the shape that used to leave a drone sounding
# after the turn was over. tools/ai_note_probe.py is what reads the result back.
if os.environ.get("STUB_MODE") == "hold":
    CALLS = [("note_chord", {"notes": [60, 64, 67], "velocity": 0.5})]


if os.environ.get("STUB_MODE") == "curves":
    CALLS[:0] = [("load_skill", {"name": name}) for name in ("refine", "shape_with_fx")]
    CALLS.extend([
        ("set_many", {"dryRun": True, "values": {"env_1_attack": {"ms": 3}, "volume": {"db": -12}}}),
        ("set_many", {"values": {"volume": {"db": -12}, "filter_1_cutof": 42}}),
        ("set_many", {"dryRun": True, "values": {"volume": {"db": -12}}}),
        ("set_many", {"values": {"volume": {"db": -12}}}),
    ])
    # Exercise the actual AI page dispatcher after the filter measurements.
    shape = {"lfo": 8, "smooth": True, "points": [[0, 0], [.4, 0], [.5, 1, 2], [1, 0]]}
    CALLS.extend([
        ("measure", {"phrase": {"notes": [{"note": 36, "start": 0, "length": .5, "velocity": 100}],
                               "tailSeconds": .5}, "keepReference": True}),
        ("mod_connect", {"source": "lfo_7", "destination": "filter_1_cutoff", "amount": .25}),
        ("measure", {"phrase": {"notes": [{"note": 36, "start": 0, "length": .5, "velocity": 100}]},
                     "routeTrial": {"slot": 1, "source": "lfo_7", "destination": "filter_1_cutoff",
                                    "fromAmount": .25, "amount": .1}}),
        ("measure", {"phrase": {"notes": [{"note": 36, "start": 0, "length": .5, "velocity": 100}]},
                     "offerPatch": True, "patchTrial": {"parameters": [{"name": "filter_1_cutoff", "from": 40, "value": 52}],
                                    "routes": [{"slot": 1, "source": "lfo_7", "destination": "filter_1_cutoff",
                                                "fromAmount": .25, "amount": .1}]}}),
        ("lfo_shape", {"lfo": 8}),
        ("lfo_shape", dict(shape, op="preview")),
        ("lfo_shape", {"lfo": 8}),
        ("lfo_shape", dict(shape, op="set")),
        ("lfo_shape", {"lfo": 8}),
    ])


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


def pairing_problems(msgs):
    """The other thing a provider refuses before it answers anything.

    An assistant message carrying N `tool_calls` must be followed by N `tool`
    replies naming those ids, and a `tool` reply must have something in front of
    it that asked. Real providers answer a violation with a 400 about message
    structure - which is what the editor showed a user on 2026-10-29, minutes
    after they pressed STOP, with nothing in it that points at the stop or the
    tool. This stub used to accept that shape silently, so every probe stayed
    green on a build that could not hold a conversation.
    """
    if not isinstance(msgs, list):
        return None

    i = 0
    while i < len(msgs):
        m = msgs[i]
        if not isinstance(m, dict):
            i += 1
            continue

        if m.get("role") == "tool":
            return ("a 'tool' message at index %d answers nothing: no assistant "
                    "message with 'tool_calls' in front of it" % i)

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
            return ("an assistant message at index %d asks for %d tools and is "
                    "followed by %d replies (insufficient tool messages following "
                    "tool_calls message)" % (i, len(ids), len(got)))
        if set(got[:len(ids)]) != set(ids):
            return ("the replies at index %d answer %s, the calls were %s"
                    % (i + 1, got[:len(ids)], ids))
        i = j

    return None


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

        # The second half of the same idea: a provider rejects a half-answered
        # round *and* the request fails as a whole, so a stub that lets it through
        # is testing a conversation nobody can actually have.
        half = pairing_problems(msgs)
        if half:
            with open(LOG, "a", encoding="utf-8") as fh:
                fh.write(json.dumps({"__pairing_problem__": half}) + "\n")

            out = json.dumps({"error": {"message": half,
                                        "type": "invalid_request_error",
                                        "param": "messages"}}).encode()
            self.send_response(400)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(out)))
            self.end_headers()
            self.wfile.write(out)
            return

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
