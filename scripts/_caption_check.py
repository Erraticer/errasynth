"""The row under the SAMPLE bar: empty when idle, a note once there is an edit.

Why this is a probe rather than an eyeball:

  The change under test is a *deletion*, and a deleted line is the one kind of
  result a screenshot argues badly about - "I don't see it" is also what a
  mis-aimed crop, a stale build and the wrong page all say. So the page writes
  what the row would have said (`samplecaption bar=1 live=0 "..."`), and this
  script reads it. The snapshots are here to be looked at, not to be the
  evidence.

Three claims:

  C1  with nothing edited, the row is empty on the SAMPLE page (bar=1)
  C2  after a trim drag it says what the edit did ("-> N ms")
  C3  the picture did not move - the row is reserved even while empty, so the
      waveform is not dropped 11px under the cursor that is dragging it

The geometry comes from the editor, not from this script: `fxedit rect` and
`fxedit trimin` publish the picture and the trim band in screen pixels, and
`fxedit state` publishes the edit's numbers. Aiming at a hard-coded corner is
how an earlier version of this probe pressed the level dot in the middle of the
waveform, which answers nothing at all - a press on a grip writes no line,
because it is neither an audition nor a miss.

Run:  python scripts/_caption_check.py [--exe ...] [--wav ...]
"""

import argparse
import ctypes
import ctypes.wintypes as wt
import json
import os
import re
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(ROOT, "tools"))

from errasynth_client import connect  # noqa: E402

USER32 = ctypes.WinDLL("user32", use_last_error=True)

WM_MOUSEMOVE = 0x0200
WM_LBUTTONDOWN = 0x0201
WM_LBUTTONUP = 0x0202
MK_LBUTTON = 0x0001

#  What the page says about the row. The size comes first because three views
#  share this code - the sample page's big picture, the REC page's clip and the
#  58px SMP tab - and "the row is empty" is only a claim about one of them.
CAPTION_RE = re.compile(r'samplecaption (\d+)x(\d+) bar=(\d) live=(\d) "(.*)"')
PREVIEW_RE = re.compile(r"samplepreview (on|refused) at (-?\d+),(-?\d+)")
AREA_RE = re.compile(r"area (-?\d+),(-?\d+),(-?\d+),(-?\d+)")
STATE_RE = re.compile(r"fxedit state in=([\d.]+) out=([\d.]+)")


class RECT(ctypes.Structure):
    _fields_ = [("left", ctypes.c_long), ("top", ctypes.c_long),
                ("right", ctypes.c_long), ("bottom", ctypes.c_long)]


def windows_of(pid):
    out = {}

    @ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    def visit(hwnd, _):
        owner = wt.DWORD()
        USER32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value == pid and USER32.IsWindowVisible(hwnd):
            r = RECT()
            USER32.GetWindowRect(hwnd, ctypes.byref(r))
            out[hwnd] = (r.right - r.left, r.bottom - r.top)
        return True

    USER32.EnumWindows(visit, 0)
    return out


def wait_for_window(pid, timeout=25.0):
    """The biggest visible window of this pid, or None if it never shows one.

    Retried rather than read once: `IsWindowVisible` is false for the first few
    seconds of a JUCE standalone's life, and a probe that treats "not up yet" as
    "not there" reports a missing window that was only a missing second.
    """
    deadline = time.time() + timeout
    while True:
        seen = windows_of(pid)
        if seen:
            return max(seen, key=lambda h: seen[h][0] * seen[h][1])
        if time.time() >= deadline:
            return None
        time.sleep(0.5)


def post(hwnd, message, wparam, x, y):
    USER32.PostMessageW(hwnd, message, wparam, (int(y) << 16) | (int(x) & 0xFFFF))


def drag(hwnd, x1, y1, x2, y2, steps=8, settle=0.8):
    """One press, a walk, one release.

    The middle moves are not decoration: the editor decides "this is a drag"
    from how far the mouse has travelled, so a press and a release at two
    different points can be read as a click at the second one.
    """
    post(hwnd, WM_MOUSEMOVE, 0, x1, y1)
    time.sleep(0.05)
    post(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, x1, y1)
    for i in range(1, steps + 1):
        post(hwnd, WM_MOUSEMOVE, MK_LBUTTON,
             x1 + (x2 - x1) * i // steps, y1 + (y2 - y1) * i // steps)
        time.sleep(0.04)
    post(hwnd, WM_LBUTTONUP, 0, x2, y2)
    post(hwnd, WM_MOUSEMOVE, 0, x2, y2)
    time.sleep(settle)


def read_trace(path):
    try:
        with open(path, "r", encoding="utf-8", errors="replace") as handle:
            return handle.read()
    except FileNotFoundError:
        return ""


def wait_for_matches(pattern, path, want, since, timeout=4.0):
    """The matches added after `since`, waiting until there are `want` of them.

    Waiting rather than reading once, because the page's writes land a frame or
    two after the message is posted and this script reads the file between the
    two ends of a press. A single read turns "not on disk yet" into "the editor
    never answered", which is the failure this probe already reported once.
    """
    deadline = time.time() + timeout
    while True:
        found = pattern.findall(read_trace(path))
        if len(found) - since >= want or time.time() >= deadline:
            return found[since:]
        time.sleep(0.15)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--exe", default=r"D:/osb-ws_sampler/ErraSynth_artefacts/"
                                        r"Release/Standalone/ErraSynth.exe")
    parser.add_argument("--wav", default=os.path.join(os.environ.get("TEMP", "."),
                                                      "continuous_probe.wav"))
    parser.add_argument("--out", default=os.path.join(os.environ.get("TEMP", "."),
                                                      "caption_check"))
    args = parser.parse_args()

    if not os.path.exists(args.wav):
        print("ABORT: no test wav at %s" % args.wav)
        return 2

    #  One control port for the machine. A leftover instance answers and the
    #  numbers belong to the build that is already on disk rather than the one
    #  just made - this has cost three false conclusions on this project.
    subprocess.run(["taskkill", "/F", "/IM", "ErraSynth.exe"], capture_output=True)
    time.sleep(2)

    env = dict(os.environ, ERRA_SYNTH_TRACE_DRAG="1")
    proc = subprocess.Popen([args.exe], env=env,
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    trace = os.path.join(os.environ["APPDATA"], "ErraSynth", "drag_trace_%d.log" % proc.pid)
    print("trace %s" % trace)

    failures = []

    def check(what, ok, detail):
        print("%s   %s\n         %s" % ("PASS" if ok else "FAIL", what, detail))
        if not ok:
            failures.append(what)

    try:
        time.sleep(9)
        client = connect()

        # ---- give the page a sample to draw -------------------------------
        #  The port is the only way in without a file dialog, and a cut that is
        #  forced is the cheapest way to fill the table with something.
        answer = client.raw({"cmd": "sample", "action": "slice",
                             "path": os.path.abspath(args.wav), "force": True}, timeout=90)
        payload = (answer or {}).get("payload") or answer or {}
        if not payload.get("ok"):
            print("ABORT: the slice did not produce zones: %s" % json.dumps(payload)[:300])
            return 2

        page = client.raw({"cmd": "page", "name": "SAMPLE",
                           "snapshot": args.out + "_idle.png"}, timeout=30)
        page_reply = page or {}
        if str(page_reply.get("page", "")).upper() != "SAMPLE":
            print("ABORT: the SAMPLE page did not come forward: %s"
                  % json.dumps(page_reply)[:200])
            return 2

        hwnd = wait_for_window(proc.pid)
        if hwnd is None:
            print("ABORT: no visible window for pid %d (alive=%s)"
                  % (proc.pid, proc.poll() is None))
            return 2

        def show_sample():
            """Put the SAMPLE page back in front and say whether it worked.

            Asked for repeatedly rather than once: another page can take the
            front on its own (the AI page follows the window), and a press that
            lands on the wrong page writes no line at all - which reads exactly
            like a broken editor.
            """
            answer = client.raw({"cmd": "page", "name": "SAMPLE"}, timeout=30)
            return str((answer or {}).get("page", "")).upper() == "SAMPLE"

        def press(x, y, settle=0.45):
            post(hwnd, WM_MOUSEMOVE, 0, x, y)
            post(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, x, y)
            post(hwnd, WM_LBUTTONUP, 0, x, y)
            time.sleep(settle)

        # ---- calibrate: two presses, read back where the page put them ----
        #  The window is 0.75x the page it draws, so a client pixel is not a
        #  page pixel and the factor is not this script's to know. Two presses
        #  80px apart on one column give it: the page says where each landed.
        #  They double as the proof that the picture answers a press at all -
        #  silence here means the view is standing down, not that the row is
        #  broken.
        calibration = []
        for attempt in range(3):
            show_sample()
            #  A second, not a quarter: a page that has just come forward is
            #  still being laid out, and a press during that lands on whatever
            #  was there a frame ago.
            time.sleep(1.0)
            before = len(PREVIEW_RE.findall(read_trace(trace)))
            for y in (110, 190):
                press(300, y)
            rows = wait_for_matches(PREVIEW_RE, trace, 2, before)
            if len(rows) >= 2:
                calibration = [(rows[0], (300, 110)), (rows[1], (300, 190))]
                break
            print("retry: %d of 2 presses seen (attempt %d)" % (len(rows), attempt + 1))

        if len(calibration) < 2:
            print("ABORT: only %d of the two calibration presses were seen"
                  % len(calibration))
            return 2

        (_, lx1, ly1), (cx1, cy1) = calibration[0]
        (_, lx2, ly2), (cx2, cy2) = calibration[1]
        dy_local = float(ly2) - float(ly1)
        if abs(dy_local) < 1.0:
            print("ABORT: the two presses landed on one page row")
            return 2

        scale = (cy2 - cy1) / dy_local
        origin_x = cx1 - scale * float(lx1)
        origin_y = cy1 - scale * float(ly1)
        print("scale %.3f   origin (%.1f, %.1f)" % (scale, origin_x, origin_y))

        def to_client(page_x, page_y):
            return (int(round(origin_x + scale * page_x)),
                    int(round(origin_y + scale * page_y)))

        def picture():
            """The picture's rectangle, in page pixels, from a deliberate miss.

            A press outside the picture but inside its view is refused *and*
            prints the rectangle, which turns a miss into the measurement. It is
            also the only geometry this script can trust: the layout is not its
            business.
            """
            found = AREA_RE.findall(read_trace(trace))
            return tuple(int(v) for v in found[-1]) if found else None

        def miss_and_measure(page_x, page_y):
            x, y = to_client(page_x, page_y)
            press(x, y)
            return picture()

        #  A press above the picture (inside the row the name bar sits in) and one
        #  below it both miss; the first one is asked for the rectangle.
        before_rect = miss_and_measure(400, 20)
        if before_rect is None:
            print("ABORT: the page never printed the picture's rectangle.")
            return 2
        print("picture  x=%d y=%d w=%d h=%d (page pixels)"
              % before_rect)

        # ---- C1: the idle row ---------------------------------------------
        #  Which row belongs to the SAMPLE page is read off its geometry rather
        #  than guessed from "the widest one": three views share this code and
        #  the page's is not the widest of them (measured: the page's picture is
        #  inside a 620-wide view while another page has a 1044-wide one).
        #  The picture sits in a 3px inset, so the view is the picture plus six.
        #
        #  Asked after the rectangle is known, because the width is what says
        #  which row is the page's.
        picture_w = before_rect[2]

        def page_row(where):
            rows = [c for c in CAPTION_RE.findall(read_trace(where))
                    if abs(int(c[0]) - (picture_w + 6)) <= 2]
            return rows[-1] if rows else None

        row = page_row(trace)
        check("the row is empty on the SAMPLE page, with nothing edited",
              row is not None and row[2] == "1" and row[3] == "0" and row[4] == "",
              'samplecaption %s' % (("%sx%s bar=%s live=%s \"%s\"" % row) if row
                                   else "no row for the page's view"))

        # ---- C2: an edit puts a note on the row ---------------------------
        #  The trim-out edge, dragged in: the left edge of the picture is the
        #  trim-in band too, but presses in the left third of this page never
        #  reach the view at all (something between the page and the picture
        #  swallows them - measured: x=160 silent, x=220 answers). The right
        #  edge is in the part that does answer, and one trim is as good as the
        #  other for asking whether the row says anything.
        #
        #  Low enough down the picture to be clear of the two fade dots in the
        #  top corners: the more specific grip answers first, and a press on a
        #  grip writes no audition line.
        ax, ay, aw, ah = before_rect
        sx, sy = to_client(ax + aw - 1.0, ay + ah * 0.78)
        ex, ey = sx - int(aw * scale * 0.08), sy
        state_before = STATE_RE.findall(read_trace(trace))[-1]
        print("trim drag  client (%d,%d) -> (%d,%d)   state in=%s out=%s"
              % (sx, sy, ex, ey, state_before[0], state_before[1]))
        drag(hwnd, sx, sy, ex, ey)

        row = page_row(trace)
        states = STATE_RE.findall(read_trace(trace))
        moved = states[-1] if states else None
        check("the row reports what the edit did",
              row is not None and row[2] == "1" and row[4].startswith("->"),
              'samplecaption %s   (state in=%s out=%s, was in=%s out=%s)'
                  % ((('%sx%s bar=%s live=%s "%s"' % row) if row else "no line after the drag"),
                     moved[0] if moved else "?", moved[1] if moved else "?",
                     state_before[0], state_before[1]))

        show_sample()
        client.raw({"cmd": "page", "name": "SAMPLE",
                    "snapshot": args.out + "_edited.png"}, timeout=30)

        # ---- C3: the row was reserved, so the picture held still ----------
        after_rect = miss_and_measure(400, 20)
        show_sample()
        check("the picture did not move when the row filled",
              after_rect == before_rect,
              "before %s   after %s" % (before_rect, after_rect))

        print("\nsnapshots: %s_idle.png  %s_edited.png" % (args.out, args.out))
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except Exception:
            proc.kill()

    print("RESULT: %s" % ("PASS" if not failures else "FAIL: " + "; ".join(failures)))
    return 0 if not failures else 1


if __name__ == "__main__":
    sys.exit(main())
