"""
Does deleting the plugin still freeze the host, and if so, *where*?

Reproduces, outside FL Studio, the conditions under which "removing the plugin
from a rack froze FL Studio" was reported:

  * user modules are loaded (the standalone restores them from its saved state,
    so this is whatever the machine had last - the report came from a session
    that had been using the MODULES page);
  * a note is held, so a voice is inside SynthOscillator::process() and the
    wavetable handshake (markUsed/markUnused, wavetable.cpp:86) is live;
  * optionally, a control-port client is connected that has stopped reading -
    the AI page and the MCP tools both talk to that port, and a client that
    goes away without closing cleanly leaves the server pushing into a socket
    nobody drains (ControlServer::send loops on a blocking socket->write());

and then closes the window with WM_CLOSE, which is the only close that runs the
destructors (TerminateProcess does not - see the note in verify_shutdown_hang.py).

What it measures and where the answer is
----------------------------------------
The instrumented build narrates its own teardown to

    %APPDATA%\ErraSynth\shutdown_trace_<pid>.log     one line per step finished
    %APPDATA%\ErraSynth\shutdown_stall_<pid>.log     written by the watchdog

The last line of the trace names the last step that *completed*; the step that
never returned is the next one in the source.  The stall log then says whether
that thread was spinning (a core at 100%) or blocked on a lock, and whether the
audio callback was still running - which is the difference between the two
candidate causes on this path.

Usage:
    python repro_rack_delete.py --exe <path to ErraSynth.exe> [--dead-client]
                                [--no-note] [--json out.json] [--keep-running]

The script never kills a process it believes is hung: a frozen host is the
evidence, and killing it loses nothing on disk (both logs are flushed per line)
but throws away the chance to attach to it by hand.
"""

import argparse
import ctypes
import ctypes.wintypes as wintypes
import json
import os
import socket
import subprocess
import sys
import time

# --------------------------------------------------------------------------
# the control port
# --------------------------------------------------------------------------
# Discovery is by file, not by scanning: ControlServer writes
# instances/<pid>.json with its port.  Same contract errasynth_client.py uses.

def instance_port(pid, timeout=30.0):
    appdata = os.environ.get("APPDATA", "")
    path = os.path.join(appdata, "ErraSynth", "instances", "%d.json" % pid)
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        try:
            with open(path, "r", encoding="utf-8") as f:
                return int(json.load(f)["port"])
        except (OSError, ValueError, KeyError):
            time.sleep(0.05)
    return None


class Wire:
    """One line of JSON in, one line of JSON out."""

    def __init__(self, port, rcvbuf=None):
        self.sock = socket.socket()
        if rcvbuf is not None:
            # A small receive buffer is the point of the "dead client" case: it
            # is what stops the kernel absorbing the server's writes on the
            # client's behalf, so the sender really does block.
            self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, rcvbuf)
        self.sock.settimeout(2.0)
        self.sock.connect(("127.0.0.1", port))
        self.buf = b""

    def send(self, obj):
        self.sock.sendall((json.dumps(obj) + "\n").encode("utf-8"))

    def call(self, obj):
        self.send(obj)
        deadline = time.monotonic() + 5.0
        while time.monotonic() < deadline:
            nl = self.buf.find(b"\n")
            if nl >= 0:
                line, self.buf = self.buf[:nl], self.buf[nl + 1:]
                try:
                    return json.loads(line.decode("utf-8", "replace"))
                except ValueError:
                    continue
            try:
                chunk = self.sock.recv(65536)
            except socket.timeout:
                return None
            if not chunk:
                return None
            self.buf += chunk
        return None

    def stop_reading(self):
        """Stay connected, never read again."""
        self.sock.settimeout(None)

    def close(self):
        try:
            self.sock.close()
        except OSError:
            pass


def find_volume_control(synth):
    """The name of a global output level, so a test run is not loud.

    Asked for rather than hardcoded: the control list is the authority, and a
    name that moved would otherwise turn this into a script that fails for the
    wrong reason.
    """
    listing = synth.call({"cmd": "list"})
    if not listing:
        return None
    controls = listing.get("controls") or listing.get("names") or []
    best = None
    for entry in controls:
        name = entry if isinstance(entry, str) else (entry.get("name") or "")
        low = name.lower()
        if low in ("volume", "master_volume", "mastervol"):
            return name
        if ("volume" in low or "level" in low) and "master" in low and best is None:
            best = name
    return best


# --------------------------------------------------------------------------
# windows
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
user32.GetWindow.argtypes = [wintypes.HWND, ctypes.c_uint]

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
        found.append({"hwnd": hwnd, "title": buf.value,
                      "visible": bool(user32.IsWindowVisible(hwnd)),
                      "owner": user32.GetWindow(hwnd, GW_OWNER)})
        return True

    user32.EnumWindows(WNDENUMPROC(cb), 0)
    return found


# --------------------------------------------------------------------------

def read_logs(pid):
    appdata = os.environ.get("APPDATA", "")
    out = {}
    for label, name in (("trace", "shutdown_trace_%d.log" % pid),
                        ("stall", "shutdown_stall_%d.log" % pid)):
        path = os.path.join(appdata, "ErraSynth", name)
        try:
            with open(path, "r", encoding="utf-8", errors="replace") as f:
                out[label] = f.read()
        except OSError:
            out[label] = ""
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", required=True)
    ap.add_argument("--dead-client", action="store_true",
                    help="connect a control client that stops reading, the way a "
                         "crashed AI page or MCP tool would")
    ap.add_argument("--churn", type=int, default=0,
                    help="write this many parameter changes while the dead clients "
                         "are not reading, so the server has something to push into "
                         "them - pushChanges() only sends on change")
    ap.add_argument("--no-note", action="store_true")
    ap.add_argument("--exit-timeout", type=float, default=60.0)
    ap.add_argument("--json", default="")
    ap.add_argument("--keep-running", action="store_true",
                    help="do not kill even if it exited; useful when it hangs")
    args = ap.parse_args()

    exe = os.path.abspath(args.exe)
    if not os.path.isfile(exe):
        print("no such exe: %s" % exe)
        return 2

    env = dict(os.environ)
    env.setdefault("ERRA_SHUTDOWN_TRACE", "1")

    print("exe    : %s" % exe)
    t0 = time.monotonic()
    proc = subprocess.Popen([exe], env=env, cwd=os.path.dirname(exe),
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    print("pid    : %d" % proc.pid)

    result = {"exe": os.path.basename(exe), "pid": proc.pid, "steps": {}}
    handle = kernel32.OpenProcess(SYNCHRONIZE, False, proc.pid)

    port = instance_port(proc.pid)
    if port is None:
        print("the control port never appeared - is the build instrumented and running?")
        result["steps"]["control_port"] = "absent"
    else:
        print("port   : %d" % port)
        result["steps"]["control_port"] = "ok"

    dead = []
    live = Wire(port) if port else None

    try:
        if live is not None:
            hello = live.call({"cmd": "ping"})
            print("ping   : %s" % (hello is not None))

            vol = find_volume_control(live)
            if vol:
                live.call({"cmd": "set", "name": vol, "value": 0.0})
                print("volume : %s -> 0" % vol)
                result["steps"]["volume_control"] = vol

            # user modules, if this machine has any restored
            lib = live.call({"cmd": "library"})
            mods = (lib or {}).get("modules")
            if mods:
                print("modules: %s" % (", ".join(sorted(mods.keys())) or "(none)"))
                result["steps"]["modules"] = sorted(mods.keys())

        if args.dead_client and port:
            for _ in range(2):
                w = Wire(port, rcvbuf=1024)
                # ask to be pushed to, then never read: the server's next write
                # to this socket is the one that can block
                w.send({"cmd": "watch", "on": True})
                w.stop_reading()
                dead.append(w)
            print("dead   : %d client(s) connected and no longer reading" % len(dead))
            result["steps"]["dead_clients"] = len(dead)

        if args.churn and live is not None:
            # Fire and forget.  The replies are deliberately not read: once the
            # server thread is parked in a write to a dead client it cannot
            # answer anyway, and waiting for a reply here would stall the
            # harness instead of the thing under test.
            for i in range(args.churn):
                live.send({"cmd": "set", "name": "filter_1_cutoff", "value": 60.0 + (i % 2)})
                if i % 25 == 0:
                    time.sleep(0.03)
            print("churn  : %d changes written" % args.churn)
            result["steps"]["churn"] = args.churn

            # Did the control thread survive it?  If it did not, a ping goes
            # unanswered - which is the state that makes the later
            # stopThread(2000) a kill rather than a join.
            time.sleep(0.4)
            alive = live.call({"cmd": "ping"})
            print("ping   : %s  (control thread %s)"
                  % (alive is not None, "RESPONSIVE" if alive is not None else "STUCK"))
            result["steps"]["control_thread_after_churn"] = \
                "responsive" if alive is not None else "stuck"

        if not args.no_note and live is not None:
            live.call({"cmd": "note", "action": "on", "note": 60, "velocity": 0.8})
            print("note   : on (60)")
            result["steps"]["note"] = "on"

        # find the frame
        chosen = None
        deadline = time.monotonic() + 20.0
        while time.monotonic() < deadline:
            wins = [x for x in windows_of(proc.pid) if x["visible"] and x["title"]]
            if wins:
                owned = [x for x in wins if not x["owner"]]
                chosen = (owned or wins)[0]
                break
            if proc.poll() is not None:
                break
            time.sleep(0.05)

        if chosen is None:
            print("no titled window appeared")
            result["steps"]["window"] = "absent"
        else:
            result["steps"]["window"] = chosen["title"]
            print("window : %s" % chosen["title"])

            # let the note actually sound and the polls run a few cycles, so the
            # teardown happens against a running engine rather than a cold one
            time.sleep(2.0)

            t_close = time.monotonic()
            user32.PostMessageW(chosen["hwnd"], WM_CLOSE, 0, 0)
            print("closed : WM_CLOSE sent")

            while time.monotonic() - t_close < args.exit_timeout:
                if kernel32.WaitForSingleObject(handle, 0) == WAIT_OBJECT_0:
                    break
                if proc.poll() is not None:
                    break
                time.sleep(0.02)

            shutdown = time.monotonic() - t_close
            result["shutdown_s"] = round(shutdown, 3)
            result["exit_code"] = proc.poll()
            print("SHUTDOWN: %.3f s   exit=%s" % (shutdown, proc.poll()))
            result["steps"]["shutdown"] = "ok" if proc.poll() is not None else "HUNG"

    finally:
        for w in dead:
            pass          # deliberately left open until the measurements are out
        if live is not None:
            live.close()

    logs = read_logs(proc.pid)
    result["trace"] = logs["trace"]
    result["stall"] = logs["stall"]

    print("\n----- shutdown_trace_%d.log -----" % proc.pid)
    print(logs["trace"] or "(empty - no teardown step was recorded)")
    if logs["stall"]:
        print("\n----- shutdown_stall_%d.log -----" % proc.pid)
        print(logs["stall"])

    if proc.poll() is None:
        print("\n*** still alive after %.1f s: THIS IS THE FREEZE ***" % args.exit_timeout)
        print("    the process is left running on purpose - attach to it, and read the")
        print("    two logs above.  Kill it by hand when you are done.")
    else:
        for w in dead:
            w.close()

    kernel32.CloseHandle(handle)
    if args.json:
        with open(args.json, "w", encoding="utf-8") as f:
            json.dump(result, f, indent=2, ensure_ascii=False)
        print("\njson   : %s" % args.json)
    return 0


if __name__ == "__main__":
    sys.exit(main())
