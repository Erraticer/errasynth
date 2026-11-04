"""A stand-in model that thinks out loud before it answers.

    ai_thinking_stub.py <port>        STUB_LOG=<file> for the request log
                                      STUB_MODE=long for a 6000-character thought
                                      STUB_MODE=slow to deliver it over ~4.5 s

Everything else in tools/ answers a whole JSON object at once, which is right
for testing the tool loop and useless for testing the thinking: the thought
only ever arrives as `delta.reasoning_content` frames on a stream. So this one
speaks SSE, and the shape below is DeepSeek's - three reasoning frames, then the
answer, then the terminator - which is what the page was measured against
(2026-11-02, deepseek-flash).

Both halves of the reply carry a marker, and they are different markers on
purpose: a session file can then be asked "did the thought land" and "did the
thought leak into the answer" with two unrelated greps.

`slow` exists for one test: stopping mid-thought. The turn has to still be
thinking when STOP arrives, so the frames are dribbled out with a sleep between
them rather than written in one go - a stub that answers instantly is a stub
whose whole turn is over before ERRA_SYNTH_AI_STOP_MS can fire.

usage from the probes in tools/ only; nothing else starts this.
"""
import json
import os
import sys
import time
from http.server import BaseHTTPRequestHandler, HTTPServer

PORT = int(sys.argv[1])
LOG = os.environ.get("STUB_LOG", "errasynth_ai_thinking_probe.jsonl")
MODE = os.environ.get("STUB_MODE", "")

THOUGHT_MARK = "[thought-"
ANSWER_MARK = "[answered]"

# Deliberately not English prose: what is being tested is the plumbing, and a
# sentence would invite reading it as though the model said something.
THOUGHT = "".join("[thought-%02d] weigh the filter against the envelope. " % i
                  for i in range(12))

if MODE == "long":
    # Past AiPage::kMaxStoredThinking (4000) on purpose: that is the branch
    # where the store cuts the thought and keeps its length in `_thinkingChars`,
    # and it is the branch no ordinary model run here reaches.
    THOUGHT = THOUGHT + "".join("[thought-%03d] padding the deliberation. " % i
                                for i in range(170))

if MODE == "slow":
    # Long enough that the stream is still running when STOP lands - and long
    # enough that the first burst below is nowhere near the end of it.
    THOUGHT = THOUGHT * 10

ANSWER = (ANSWER_MARK + " filter_1_cutoff is at 40 semitones and filter_1_on is "
          "already 1, so the patch is brighter than it was.")


def frame(obj):
    return ("data: " + json.dumps(obj, ensure_ascii=False) + "\n\n").encode("utf-8")


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *args):        # quiet: the probe prints its own lines
        pass

    def do_POST(self):
        n = int(self.headers.get("Content-Length") or 0)
        body = self.rfile.read(n).decode("utf-8", "replace")

        # One line per request, whole. tools/ai_thinking_probe.py greps these for
        # the key that must never appear, and reads them back as JSON to check
        # the conversation that came off the disk.
        with open(LOG, "a", encoding="utf-8") as fh:
            fh.write(body.replace("\n", " ") + "\n")

        pieces = []
        for i in range(0, len(THOUGHT), 60):
            pieces.append(frame({"choices": [{"index": 0, "delta":
                                {"reasoning_content": THOUGHT[i:i + 60]}}]}))
        for i in range(0, len(ANSWER), 30):
            pieces.append(frame({"choices": [{"index": 0, "delta":
                                {"content": ANSWER[i:i + 30]}}]}))
        pieces.append(frame({"choices": [{"index": 0, "delta": {},
                                          "finish_reason": "stop"}]}))
        pieces.append(b"data: [DONE]\n\n")

        payload = b"".join(pieces)
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Content-Length", str(len(payload)))
        self.end_headers()

        if MODE == "slow":
            # A fast head, then a trickle.
            #
            # The head is not a shortcut, it is what makes the test measure the
            # thing it claims to: the client reads in blocks and hands a line to
            # the page only once a block has arrived, so a stream that dribbles
            # from the first byte leaves the page with nothing at all until the
            # end - and "stop mid-thought" would then be "stop before any
            # thought", which is a different case entirely. A real reasoning
            # service is fast in exactly this way.
            head = payload[:6000]
            self.wfile.write(head)
            self.wfile.flush()

            for i in range(len(head), len(payload), 120):
                self.wfile.write(payload[i:i + 120])
                self.wfile.flush()
                time.sleep(0.30)
        else:
            self.wfile.write(payload)
            self.wfile.flush()


HTTPServer(("127.0.0.1", PORT), Handler).serve_forever()
