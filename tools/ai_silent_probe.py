"""Accepts a request, says nothing for a while, then answers - and times the silence.

    python tools/ai_silent_probe.py --port 8099 --silent 20

Point the AI page's address at http://127.0.0.1:<port>, type a model name, and
send one message. The page will sit there for the whole --silent window, so this
is how to look at the one part of a request that no other probe reaches: what the
page does while the model has not started talking yet.

Why that is worth a tool. A reasoning model computes before it emits, and on the
wire that is a socket with nothing on it. If the page's timeout is shorter than
that silence it tears the connection down and reports "connection reset" - a
sentence that names the one thing which was not wrong. Whether a given model
survives is not a matter of opinion, and it is not visible in any request body:

    gpt-5.6 / o3      o3 at medium effort waits ~45s to its first token,
                      ~66s at GPT-5 high, ~180s at o3 high      -> needs the long one
    deepseek-reasoner streams its thinking as deltas, so a 27s
                      deliberation arrives as thousands of chunks,
                      longest silence measured 0.38s           -> fine on the short one

So the output is three numbers: when the request arrived, when the client went
away (if it did), and whether the answer was still deliverable at the end. A run
that ends with "CLIENT RESET at 12.0s" is the page giving up; a run that ends with
"still connected" is the page waiting properly.

Not a test of a model - it never contacts one. It is a stub, and the number it
reports is the page's timeout, measured from the outside.
"""
import argparse
import json
import socket
import time

DEFAULT_PORT = 8099


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=DEFAULT_PORT)
    ap.add_argument("--silent", type=float, default=20.0,
                    help="seconds to stay silent before answering")
    ap.add_argument("--out", default="",
                    help="where to write the result as json (default: stdout only)")
    a = ap.parse_args()

    srv = socket.socket()
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", a.port))
    srv.listen(4)
    print("listening on %d, staying silent for %.1fs" % (a.port, a.silent), flush=True)

    conn, _ = srv.accept()
    conn.settimeout(30)

    # The request, read only to know it arrived - the page has already committed
    # to waiting by the time the body is complete, which is the state under test.
    data = b""
    while b"\r\n\r\n" not in data:
        chunk = conn.recv(65536)
        if not chunk:
            break
        data += chunk
    head, _, rest = data.partition(b"\r\n\r\n")
    length = 0
    for line in head.split(b"\r\n"):
        if line.lower().startswith(b"content-length:"):
            length = int(line.split(b":")[1])
    while len(rest) < length:
        chunk = conn.recv(65536)
        if not chunk:
            break
        rest += chunk

    t0 = time.time()
    print("request in (%.0f bytes), clock started" % len(rest), flush=True)

    # Watch for a hang-up while nothing is being sent. A short poll rather than
    # one blocking read: the read has to come back often enough to notice the
    # client leaving inside the window being measured.
    closed_at = None
    conn.setblocking(False)
    while time.time() - t0 < a.silent:
        try:
            probe = conn.recv(1)
            if probe == b"":
                closed_at = time.time() - t0
                print("CLIENT CLOSED at %.1fs" % closed_at, flush=True)
                break
        except BlockingIOError:
            pass
        except OSError as e:
            closed_at = time.time() - t0
            print("CLIENT RESET at %.1fs (%s)" % (closed_at, e), flush=True)
            break
        time.sleep(0.05)

    result = {"closed_at": closed_at, "silent_s": a.silent, "answered": False}

    if closed_at is None:
        print("still connected after %.1fs - sending the answer" % a.silent, flush=True)
        conn.setblocking(True)
        body = json.dumps({"id": "silent-probe", "object": "chat.completion",
                           "choices": [{"index": 0,
                                        "message": {"role": "assistant",
                                                    "content": "late but here"},
                                        "finish_reason": "stop"}]}).encode()
        try:
            conn.sendall(b"HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
                         b"Content-Length: %d\r\nConnection: close\r\n\r\n" % len(body) + body)
            result["answered"] = True
        except OSError as e:
            result["send_error"] = str(e)

    if a.out:
        with open(a.out, "w", encoding="utf-8") as f:
            json.dump(result, f)

    time.sleep(0.2)
    conn.close()
    srv.close()
    print("RESULT: " + json.dumps(result), flush=True)


if __name__ == "__main__":
    main()
