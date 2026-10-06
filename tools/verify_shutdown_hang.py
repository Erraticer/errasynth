"""
How long does the standalone take to shut down while an AI request is parked on
a socket that accepts and never answers?

That is the whole question behind "removing the plugin from a rack froze FL
Studio". The destructor path is:

    host closes the editor -> ~AiPage -> join the chat worker / test thread
                                          -> stopThread(9000)

and every one of those waits sits on the *message thread*, which in a host is
the thread the host pumps. If nothing in front of them can reach a thread parked
inside read(), the wait is as long as the socket says - which is what the freeze
was. The fix puts an abort/cancel in front of each join; this script measures
whether the join actually returns.

Method, and why it is fair:

  * the endpoint is forced to a local black hole with ERRA_SYNTH_AI_ENDPOINT, so
    no request leaves the machine and no account is spent;
  * ERRA_SYNTH_AI_SEND seeds the first message, so the request starts on its own
    with no clicking;
  * the window is closed with WM_CLOSE as soon as the black hole sees the
    connection - i.e. while the read is genuinely blocked - which is the state
    the bug needs;
  * the same run with the seed left out is the control: it measures how long a
    shutdown takes when there is nothing in flight, so the number below can be
    read as "how much of that was the request".

Usage:
    python shutdown_case.py --exe <path to ErraSynth.exe> [--no-seed] [--json out.json]

What the three cases are worth, measured on this machine (2026-10-07, Release):

    --no-seed                    0.367 s   baseline: nothing in flight
    --headers --seed             0.388 s   parked in read(), stream published
                                          -> the cancel() path; must stay at the
                                             baseline, and did
    --seed (silent)              9.426 s   parked in createInputStream, where
                                          there is no stream to cancel yet;
                                          bounded by the socket timeout (10 s
                                          for the chat provider, 300 s for the
                                          generation one)

The middle row is the regression test: if cancel() stops reaching a parked read
this number jumps to the socket timeout. The third row is not a bug and cannot
be fixed from here - createInputStream() is not cancellable through JUCE - it
is the reason FxBridge may not be joined at all (see its destructor).
"""

import argparse
import ctypes
import ctypes.wintypes as wintypes
import json
import os
import socket
import subprocess
import sys
import threading
import time

# --------------------------------------------------------------------------
# a socket that accepts, reads, and then answers nothing at all
# --------------------------------------------------------------------------

class BlackHole:
    """Accepts connections and never replies. Keeps them open.

    Two modes, because they park the client in two different places and the
    difference decides what a fix has to do:

      heads=False  say nothing at all. The client is stuck *before* it has a
                   response stream, so there is no stream handle to cancel -
                   it can only be released by the socket timeout.
      heads=True   send a status line and headers with a large Content-Length,
                   then stop. The client has its stream and is blocked in read()
                   on the body, which is the state a cancel() can cut.
    """

    def __init__(self, headers=False):
        self.headers = headers
        self.sock = socket.socket()
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind(("127.0.0.1", 0))
        self.sock.listen(4)
        self.port = self.sock.getsockname()[1]
        self.accepted = threading.Event()
        self.count = 0
        self._held = []
        self._stop = False
        self._thread = threading.Thread(target=self._serve, daemon=True)

    def start(self):
        self._thread.start()

    def _serve(self):
        self.sock.settimeout(0.5)
        while not self._stop:
            try:
                conn, _ = self.sock.accept()
            except socket.timeout:
                continue
            except OSError:
                return
            self._held.append(conn)          # keep the reference: never closed
            self.count += 1
            if self.headers:
                try:
                    conn.sendall(b"HTTP/1.1 200 OK\r\n"
                                 b"Content-Type: application/json\r\n"
                                 b"Content-Length: 1000000\r\n"
                                 b"Connection: keep-alive\r\n"
                                 b"\r\n")
                except OSError:
                    pass
            self.accepted.set()
            # Read whatever arrives and then sit there. Not closing is the point:
            # a closed socket is an answer the client can act on.
            try:
                conn.settimeout(0.5)
                while not self._stop:
                    try:
                        if conn.recv(65536) == b"":
                            break
                    except socket.timeout:
                        continue
                    except OSError:
                        break
            except OSError:
                pass

    def close(self):
        self._stop = True
        for c in self._held:
            try:
                c.close()
            except OSError:
                pass
        try:
            self.sock.close()
        except OSError:
            pass


# --------------------------------------------------------------------------
# find the window, close it, time the exit
# --------------------------------------------------------------------------

user32 = ctypes.WinDLL("user32", use_last_error=True)
kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)

WNDENUMPROC = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
user32.EnumWindows.argtypes = [WNDENUMPROC, wintypes.LPARAM]
user32.IsWindowVisible.argtypes = [wintypes.HWND]
user32.GetWindowTextLengthW.argtypes = [wintypes.HWND]
user32.GetWindowTextW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
user32.PostMessageW.argtypes = [wintypes.HWND, ctypes.c_uint, wintypes.WPARAM, wintypes.LPARAM]
user32.GetWindow.argtypes = [wintypes.HWND, ctypes.c_uint]   # GW_OWNER

WM_CLOSE = 0x0010
GW_OWNER = 4

SYNCHRONIZE = 0x00100000
WAIT_OBJECT_0 = 0x00000000


def windows_of(pid):
    found = []

    def cb(hwnd, _):
        wpid = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(wpid))
        if wpid.value != pid:
            return True
        n = user32.GetWindowTextLengthW(hwnd)
        buf = ctypes.create_unicode_buffer(n + 1)
        user32.GetWindowTextW(hwnd, buf, n + 1)
        found.append({
            "hwnd": hwnd,
            "title": buf.value,
            "visible": bool(user32.IsWindowVisible(hwnd)),
            "owner": user32.GetWindow(hwnd, GW_OWNER),
        })
        return True

    user32.EnumWindows(WNDENUMPROC(cb), 0)
    return found


def run_case(exe, seed=True, headers=False, open_timeout=40.0, exit_timeout=120.0):
    hole = BlackHole(headers=headers)
    hole.start()

    env = dict(os.environ)
    env["ERRA_SYNTH_AI_ENDPOINT"] = "http://127.0.0.1:%d" % hole.port
    if seed:
        env["ERRA_SYNTH_AI_SEND"] = "shutdown test - hold the socket, do not answer"
    else:
        env.pop("ERRA_SYNTH_AI_SEND", None)

    t_launch = time.monotonic()
    proc = subprocess.Popen([exe], env=env, cwd=os.path.dirname(exe),
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    result = {
        "exe": os.path.basename(exe),
        "seed": seed,
        "stub_port": hole.port,
        "connected": False,
        "window": None,
        "t_connected_s": None,
        "t_closed_s": None,
        "shutdown_s": None,
        "exit_code": None,
        "note": "",
    }

    handle = kernel32.OpenProcess(SYNCHRONIZE, False, proc.pid)
    try:
        # 1. wait for the request to reach the black hole (if seeded)
        if seed:
            if not hole.accepted.wait(open_timeout):
                result["note"] = ("the seeded request never reached the stub within %.0f s "
                                  "- nothing was in flight, the number below is not the "
                                  "measurement" % open_timeout)
            else:
                result["connected"] = True
                result["t_connected_s"] = round(time.monotonic() - t_launch, 3)

        # 2. find the window. Even unseeded we need it, so wait for it either way.
        deadline = time.monotonic() + open_timeout
        chosen = None
        while time.monotonic() < deadline:
            wins = [x for x in windows_of(proc.pid) if x["visible"] and x["title"]]
            if wins:
                # the real frame: visible, titled, and not owned by another window
                owned = [x for x in wins if not x["owner"]]
                chosen = (owned or wins)[0]
                break
            if proc.poll() is not None:
                result["note"] = "the process exited before it had a window"
                break
            time.sleep(0.05)

        if chosen is None:
            if not result["note"]:
                result["note"] = "no titled window appeared"
            return finish(proc, handle, hole, result, t_launch)

        result["window"] = chosen["title"]
        titles = [x["title"] for x in windows_of(proc.pid) if x["visible"] and x["title"]]
        result["all_window_titles"] = titles

        # 3. close it
        t_close = time.monotonic()
        result["t_closed_s"] = round(t_close - t_launch, 3)
        user32.PostMessageW(chosen["hwnd"], WM_CLOSE, 0, 0)

        # 4. time the exit
        while time.monotonic() - t_close < exit_timeout:
            if kernel32.WaitForSingleObject(handle, 0) == WAIT_OBJECT_0:
                break
            if proc.poll() is not None:
                break
            time.sleep(0.02)
        result["shutdown_s"] = round(time.monotonic() - t_close, 3)
        result["exit_code"] = proc.poll()
        if result["shutdown_s"] >= exit_timeout:
            result["note"] = ("did not exit within %.0f s - the shutdown is blocked"
                              % exit_timeout)
    finally:
        pass

    return finish(proc, handle, hole, result, t_launch)


def finish(proc, handle, hole, result, t_launch):
    if result["exit_code"] is None:
        result["exit_code"] = proc.poll()
    if proc.poll() is None:
        proc.kill()
        proc.wait(timeout=10)
    kernel32.CloseHandle(handle)
    hole.close()
    result["total_s"] = round(time.monotonic() - t_launch, 3)
    return result


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", required=True)
    ap.add_argument("--no-seed", action="store_true")
    ap.add_argument("--headers", action="store_true",
                    help="stub answers the headers and withholds the body, so the "
                         "client is parked in read() with a live stream rather than "
                         "before one exists")
    ap.add_argument("--json", default="")
    ap.add_argument("--label", default="")
    args = ap.parse_args()

    exe = os.path.abspath(args.exe)
    if not os.path.isfile(exe):
        print("no such exe: %s" % exe)
        return 2

    label = args.label or ("baseline (nothing in flight)" if args.no_seed
                           else "parked AI request")
    print("case   : %s" % label)
    print("exe    : %s" % exe)
    res = run_case(exe, seed=not args.no_seed, headers=args.headers)
    print("stub   : 127.0.0.1:%d   connected=%s   mode=%s"
          % (res["stub_port"], res["connected"],
             "headers-then-hold" if args.headers else "silent"))
    print("window : %s" % res["window"])
    print("closed : %s s after launch" % res["t_closed_s"])
    print("SHUTDOWN: %s s" % res["shutdown_s"])
    print("exit   : %s" % res["exit_code"])
    if res["note"]:
        print("note   : %s" % res["note"])
    if args.json:
        with open(args.json, "w", encoding="utf-8") as f:
            json.dump(res, f, indent=2, ensure_ascii=False)
        print("json   : %s" % args.json)
    return 0


if __name__ == "__main__":
    sys.exit(main())
