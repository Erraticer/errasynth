"""Run the VST2 close probe with an AI request parked on a socket that never answers.

The question
------------
~AiPage's destructor does `stopThread (15000)`.  Two of the three ways an AI
request can be in flight are cancellable: `abort()` closes the live stream and a
blocked read() sees it (that was a043bd3).  The third is not - a worker sitting
inside `createInputStream()` waiting for response headers has no stream to
cancel yet, so `abort()` cannot reach it and the thread only leaves when the
socket times out (10 s for the chat provider, 300 s for the generation one).

If that outlasts stopThread's 15 s, JUCE's Thread::stopThread name-checks the
timeout and then *kills the thread by force*.  A thread killed mid-connection
strands whatever lock it was holding, and the next thread to want that lock
waits forever - which is exactly the `HangType=Cross-thread` shape WER recorded,
with the host's message thread on the receiving end.

Why the real host sequence matters
----------------------------------
The wait only freezes a DAW if it happens on the thread the DAW pumps.  So this
drives vst2_close_probe.exe (effEditOpen -> effEditClose -> effClose) rather
than the Standalone, and parks the request before the editor is closed.

Usage
-----
    python vst2_ai_close_probe.py --dll D:\\errasynth\\ErraSynth.dll --mode silent
    python vst2_ai_close_probe.py --dll ... --mode headers    # parked in read()
    python vst2_ai_close_probe.py --dll ... --mode none       # control

`--mode none` is the control: same binary, same sequence, nothing in flight.
"""

import argparse
import os
import re
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from verify_shutdown_hang import BlackHole   # noqa: E402  (same directory)

PROBE = r"C:\osb_probe\vst2_close_probe.exe"
TRACE_DIR = os.path.join(os.environ.get("APPDATA", ""), "ErraSynth")

PID_RE = re.compile(r"probe pid (\d+)")


def read_trace(pid, which="shutdown_trace"):
    path = os.path.join(TRACE_DIR, "%s_%s.log" % (which, pid))
    if not os.path.isfile(path):
        return None, path
    with open(path, "r", encoding="utf-8", errors="replace") as f:
        return f.read(), path


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dll", required=True)
    ap.add_argument("--probe", default=PROBE)
    ap.add_argument("--mode", choices=("none", "silent", "headers"), default="silent",
                    help="none = control with nothing in flight; silent = the client "
                         "never gets headers (parks in createInputStream); headers = it "
                         "gets a stream and parks in read() where abort() works")
    ap.add_argument("--pump", type=float, default=3.0)
    ap.add_argument("--timeout", type=float, default=180.0)
    args = ap.parse_args()

    hole = None
    env = dict(os.environ)

    if args.mode == "none":
        env.pop("ERRA_SYNTH_AI_ENDPOINT", None)
        env.pop("ERRA_SYNTH_AI_SEND", None)
    else:
        hole = BlackHole(headers=(args.mode == "headers"))
        hole.start()
        env["ERRA_SYNTH_AI_ENDPOINT"] = "http://127.0.0.1:%d" % hole.port
        env["ERRA_SYNTH_AI_SEND"] = "shutdown probe - hold the socket, do not answer"

    cmd = [args.probe, args.dll, "--pump", str(args.pump)]
    print("mode   : %s" % args.mode)
    if hole:
        print("stub   : 127.0.0.1:%d (%s)" % (hole.port, args.mode))
    print("cmd    : %s" % " ".join(cmd))
    print("-" * 68)

    t0 = time.monotonic()
    try:
        proc = subprocess.Popen(cmd, env=env, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, text=True)
        out, _ = proc.communicate(timeout=args.timeout)
        rc = proc.returncode
        timed_out = False
    except subprocess.TimeoutExpired:
        proc.kill()
        out, _ = proc.communicate()
        rc = None
        timed_out = True

    elapsed = time.monotonic() - t0
    print(out.rstrip())
    print("-" * 68)
    print("elapsed: %.3f s   exit: %s%s"
          % (elapsed, rc, "   *** DID NOT FINISH - the close is blocked ***"
             if timed_out else ""))

    m = PID_RE.search(out or "")
    if m:
        pid = m.group(1)
        trace, path = read_trace(pid)
        print("\n=== plugin shutdown trace (%s) ===" % path)
        if trace is None:
            print("  (absent - the plugin never reached its destructor)")
        else:
            print(trace.rstrip())
            # The number that decides it: stopThread(15000) being force-killed
            # shows up as a dt at or above its own timeout.
            worst = 0.0
            for line in trace.splitlines():
                mm = re.search(r"dt=\+\s*(\d+)ms", line)
                if mm:
                    worst = max(worst, int(mm.group(1)))
            print("\nlargest single step: %d ms" % worst)
            if worst >= 15000:
                print(">>> A STEP HIT THE 15 s stopThread CAP: JUCE force-killed a "
                      "thread, and a thread killed mid-connection strands its lock.")
            elif worst >= 2000:
                print(">>> A STEP HIT THE 2 s stopThread CAP (control server): "
                      "that thread was force-killed too.")

        stall, spath = read_trace(pid, "shutdown_stall")
        if stall is not None:
            print("\n=== stall report (%s) ===" % spath)
            print(stall.rstrip())

    if hole:
        print("\nstub connections accepted: %d" % hole.count)
        hole.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
