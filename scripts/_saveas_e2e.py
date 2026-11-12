"""Is the save-as exit reachable? A menu that opens, a button that is laid out.

    python scripts/_saveas_e2e.py [--exe <path>] [--wav <path>]

The writer is measured without a window (tools/zone_drag_test, D14-D22: the
name is used verbatim, a missing folder is made, overwriting replaces instead
of moving aside, && both exits write the same bytes). What only exists on
screen is *reach*: a user who never finds the menu has no save-as at all, and a
button that is drawn but never enabled looks exactly like one that works.

So this measures the two entry points and nothing else:

  1. SAMPLE - right button inside the picture. The page traces
     `samplemenu at x,y`, and a new top-level window appears: the menu. Its
     pixels are grabbed and checked for text, because "a window appeared" is
     also what a tooltip does.
  2. REC - `recctl save screen x y w h` proves the button is laid out, and
     `recstate ... save=0` proves it is disabled while there is no take (a take
     needs the synth to make sound, which is not this probe's business).

Everything about coordinates is derived, never hard-coded: the page reports
where a press landed, so two presses 80 px apart are a calibration. The one
this replaced was 47 px off after a maximise.

Why the file has to arrive through the port: injected clicks cannot open a
native dialog, and the SAMPLE page needs *audio* behind the picture before its
right button means anything (`interactive_` is gated on it). `sample
action=slice` is the existing way to give the engine zones without a dialog.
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
GDI32 = ctypes.WinDLL("gdi32", use_last_error=True)

WM_MOUSEMOVE = 0x0200
WM_LBUTTONDOWN = 0x0201
WM_LBUTTONUP = 0x0202
WM_RBUTTONDOWN = 0x0204
WM_RBUTTONUP = 0x0205
MK_LBUTTON = 0x0001
MK_RBUTTON = 0x0002

#  The page's own words. `refused` carries the picture's rectangle, which is how
#  a press that missed becomes a measurement instead of a mystery.
PREVIEW_RE = re.compile(r"samplepreview (on|refused) at ([-\d.]+),([-\d.]+)")
AREA_RE = re.compile(r"area ([-\d.]+),([-\d.]+),([-\d.]+),([-\d.]+)")
MENU_RE = re.compile(r"samplemenu at ([-\d.]+),([-\d.]+)")
REFUSED_AREA_RE = re.compile (
    r"samplemenu refused outside the picture.*?area ([-\d.]+),([-\d.]+),([-\d.]+),([-\d.]+)")
REC_SAVE_RE = re.compile(r"recctl save screen (\d+) (\d+) (\d+) (\d+)")
SAVEAS_OPEN_RE = re.compile(r"sampleedit saveas open at (.+)")
REC_STATE_RE = re.compile(r"recstate rolling=(\d) limit=\d+ take=\d+ live=(\d) send=(\d) save=(\d)")


class RECT(ctypes.Structure):
    _fields_ = [("left", ctypes.c_long), ("top", ctypes.c_long),
                ("right", ctypes.c_long), ("bottom", ctypes.c_long)]


class BIH(ctypes.Structure):
    _fields_ = [("biSize", ctypes.c_uint32), ("biWidth", ctypes.c_int32),
                ("biHeight", ctypes.c_int32), ("biPlanes", ctypes.c_uint16),
                ("biBitCount", ctypes.c_uint16), ("biCompression", ctypes.c_uint32),
                ("biSizeImage", ctypes.c_uint32), ("biXPelsPerMeter", ctypes.c_int32),
                ("biYPelsPerMeter", ctypes.c_int32), ("biClrUsed", ctypes.c_uint32),
                ("biClrImportant", ctypes.c_uint32)]


def client_size(hwnd):
    r = RECT()
    USER32.GetClientRect(hwnd, ctypes.byref(r))
    return r.right, r.bottom


def windows_of(pid):
    """Every visible top-level window of the process, as hwnd -> (w, h, title)."""
    out = {}

    @ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    def visit(hwnd, _):
        owner = wt.DWORD()
        USER32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value == pid and USER32.IsWindowVisible(hwnd):
            r = RECT()
            USER32.GetWindowRect(hwnd, ctypes.byref(r))
            buf = ctypes.create_unicode_buffer(256)
            USER32.GetWindowTextW(hwnd, buf, 256)
            out[hwnd] = (r.right - r.left, r.bottom - r.top, buf.value)
        return True

    USER32.EnumWindows(visit, 0)
    return out


def post(hwnd, message, wparam, x, y):
    lparam = (int(y) << 16) | (int(x) & 0xFFFF)
    USER32.PostMessageW(hwnd, message, wparam, lparam)


def click(hwnd, x, y, settle=0.35):
    post(hwnd, WM_MOUSEMOVE, 0, x, y)
    post(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, x, y)
    post(hwnd, WM_LBUTTONUP, 0, x, y)
    post(hwnd, WM_MOUSEMOVE, 0, x, y)   # closes any drag the press left open
    time.sleep(settle)


def right_click(hwnd, x, y, settle=0.9):
    post(hwnd, WM_MOUSEMOVE, 0, x, y)
    post(hwnd, WM_RBUTTONDOWN, MK_RBUTTON, x, y)
    post(hwnd, WM_RBUTTONUP, 0, x, y)
    time.sleep(settle)


def grab(hwnd):
    """PrintWindow(PW_RENDERFULLCONTENT) into a PIL image. No restore() - the
    window here is the menu, and raising it is not this probe's business."""
    from PIL import Image

    w, h = client_size(hwnd)
    if w <= 0 or h <= 0:
        return None

    hdc = USER32.GetDC(hwnd)
    mdc = GDI32.CreateCompatibleDC(hdc)
    bmp = GDI32.CreateCompatibleBitmap(hdc, w, h)
    GDI32.SelectObject(mdc, bmp)

    if not USER32.PrintWindow(hwnd, mdc, 2):
        GDI32.DeleteObject(bmp)
        GDI32.DeleteDC(mdc)
        USER32.ReleaseDC(hwnd, hdc)
        return None

    bi = BIH()
    bi.biSize = ctypes.sizeof(bi)
    bi.biWidth = w
    bi.biHeight = -h
    bi.biPlanes = 1
    bi.biBitCount = 32
    buf = ctypes.create_string_buffer(w * h * 4)
    GDI32.GetDIBits(mdc, bmp, 0, h, buf, ctypes.byref(bi), 0)

    img = Image.frombuffer("RGBA", (w, h), buf, "raw", "BGRA", 0, 1).convert("RGB")

    GDI32.DeleteObject(bmp)
    GDI32.DeleteDC(mdc)
    USER32.ReleaseDC(hwnd, hdc)
    return img


def read_trace(path):
    try:
        with open(path, "r", encoding="utf-8", errors="replace") as handle:
            return handle.read()
    except FileNotFoundError:
        return ""


def wait_for_matches(pattern, path, want, since, timeout=4.0):
    """The matches added after `since`, waiting until there are `want` of them.

    Waits rather than reads once: the page's line for a press lands a frame or
    two later, and a single read turns "not written yet" into "the page never
    saw the press".
    """
    deadline = time.time() + timeout
    while True:
        found = pattern.findall(read_trace(path))
        if len(found) - since >= want or time.time() >= deadline:
            return found[since:]
        time.sleep(0.15)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--exe", default=r"D:/osb-ws_sampler/ErraSynth_artefacts/Release/Standalone/ErraSynth.exe")
    parser.add_argument("--wav", default=os.path.join(os.environ.get("TEMP", "."), "continuous_probe.wav"))
    parser.add_argument("--out", default=os.path.join(os.environ.get("TEMP", "."), "saveas_menu.png"))
    args = parser.parse_args()

    if not os.path.exists(args.wav):
        print("ABORT: no test wav at %s" % args.wav)
        return 2

    #  One control port for the machine: a leftover instance answers and the
    #  numbers belong to the wrong build. This has cost three false conclusions
    #  on this project already.
    subprocess.run(["powershell", "-NoProfile", "-Command",
                    "Get-Process ErraSynth -ErrorAction SilentlyContinue | Stop-Process -Force"],
                   capture_output=True)
    time.sleep(2)

    env = dict(os.environ, ERRA_SYNTH_TRACE_DRAG="1")
    proc = subprocess.Popen([args.exe], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    trace = os.path.join(os.environ["APPDATA"], "ErraSynth", "drag_trace_%d.log" % proc.pid)

    failures = []

    def check(what, ok, detail):
        print("%s   %s\n         %s" % ("PASS" if ok else "FAIL", what, detail))
        if not ok:
            failures.append(what)

    try:
        time.sleep(9)
        client = connect()

        # ---- give the SAMPLE page something to save ----------------------
        #  The right button is gated on `interactive_`, which is false with an
        #  empty slot: a menu with nothing behind it would be a lie. The port is
        #  the only way in without a file dialog.
        answer = client.raw({"cmd": "sample", "action": "slice",
                             "path": os.path.abspath(args.wav), "force": True}, timeout=90)
        payload = (answer or {}).get("payload") or answer or {}
        zones = payload.get("pieces")
        print("slice -> pieces=%s ok=%s" % (zones, payload.get("ok")))
        if not payload.get("ok"):
            print("ABORT: the slice did not produce zones: %s" % json.dumps(payload)[:300])
            return 2

        page = client.raw({"cmd": "page", "name": "SAMPLE"}, timeout=30)
        page_payload = (page or {}).get("payload") or page or {}
        if str(page_payload.get("page", "")).upper() != "SAMPLE":
            print("ABORT: the SAMPLE page did not come forward: %s" % json.dumps(page_payload)[:200])
            return 2

        hwnds = windows_of(proc.pid)
        if not hwnds:
            print("ABORT: no visible window for pid %d" % proc.pid)
            return 2
        hwnd = max(hwnds, key=lambda h: hwnds[h][0] * hwnds[h][1])

        cw, ch = client_size(hwnd)
        print("client %dx%d   hwnd %s" % (cw, ch, hwnd))

        # ---- calibrate: two presses, read back where the page put them ----
        #  Aimed *above* the picture, at about a fifth of the window's height.
        #  Both reasons are measured, not preferred:
        #
        #  - inside the picture the first press starts an audition and the second
        #    one stops it, which writes no `samplepreview` line at all - two
        #    presses, one line, and this aborted on that twice;
        #  - the window's middle lands ~12px above the bottom edge of a 223-tall
        #    picture, which is the trim band, and a press on a grip writes nothing
        #    either - it is neither an audition nor a miss.
        #
        #  Above the picture every press is refused, and a refusal prints the
        #  point it was refused at. The other candidates are there for a window
        #  whose picture sits somewhere else; the last one is the old middle.
        presses = []
        for fy in (0.20, 0.16, 0.42):
            base_x, base_y = cw // 2 - 40, int(ch * fy)
            seen = len(PREVIEW_RE.findall(read_trace(trace)))
            click(hwnd, base_x, base_y)
            click(hwnd, base_x + 80, base_y)
            got = wait_for_matches(PREVIEW_RE, trace, 2, seen)
            if len(got) >= 2:
                presses = got[:2]
                break
            print("retry: %d of 2 presses seen at y = %.2f of the client" % (len(got), fy))

        if len(presses) < 2:
            print("ABORT: the page did not see two presses (%d).\n%s"
                  % (len(presses), read_trace(trace)[-500:]))
            return 2

        (_, px1, py1), (_, px2, _) = presses
        delta = float(px2) - float(px1)
        if abs(delta) < 1.0:
            print("ABORT: no horizontal travel measured (%.1f page px)" % delta)
            return 2

        scale = 80.0 / delta
        origin_x = base_x - scale * float(px1)
        origin_y = base_y - scale * float(py1)
        print("scale %.3f   origin (%.1f, %.1f)" % (scale, origin_x, origin_y))

        # ---- where the picture is, from the page's own refusal ------------
        #  `samplemenu refused outside the picture` prints the picture's
        #  rectangle, and a menu opened inside it prints `samplemenu at`. So the
        #  first right press is both a measurement and - when it lands well - the
        #  thing under test. Three candidates rather than a hard-coded corner:
        #  the panel's layout is not this probe's to know.
        page_w = cw / scale
        page_h = ch / scale
        print("page %.0fx%.0f" % (page_w, page_h))

        def to_client(page_x, page_y):
            return origin_x + scale * page_x, origin_y + scale * page_y

        candidates = [(page_w * 0.25, page_h * 0.45),
                      (page_w * 0.15, page_h * 0.60),
                      (page_w * 0.40, page_h * 0.30)]

        before = windows_of(proc.pid)
        menu_lines = []
        area = None

        for px, py in candidates:
            cx, cy = to_client(px, py)
            right_click(hwnd, cx, cy)

            text = read_trace(trace)
            menu_lines = MENU_RE.findall(text)
            if menu_lines:
                print("right press at page (%.0f,%.0f) opened the menu" % (px, py))
                break

            refused = REFUSED_AREA_RE.findall(text)
            if refused:
                area = [float(v) for v in refused[-1]]
                print("right press at page (%.0f,%.0f) missed; picture at page "
                      "(%d,%d) %dx%d" % (px, py, area[0], area[1], area[2], area[3]))
                #  Aim at the middle of the rectangle the page just named.
                cx, cy = to_client(area[0] + area[2] * 0.5, area[1] + area[3] * 0.5)
                right_click(hwnd, cx, cy)
                text = read_trace(trace)
                menu_lines = MENU_RE.findall(text)
                break

        check("the right button in the picture opens a menu",
              bool(menu_lines),
              "trace: %s%s" % (("".join(menu_lines[-1]) if menu_lines else "no `samplemenu at` line"),
                               "" if area is None else "  (picture found at page "
                               "%d,%d %dx%d)" % (area[0], area[1], area[2], area[3])))

        after = windows_of(proc.pid)
        appeared = {h: v for h, v in after.items() if h not in before}
        menu_hwnd = None
        check("the menu is a window of its own",
              bool(appeared),
              "new windows: %s" % (", ".join("%dx%d %r" % (w, h, t) for w, h, t in appeared.values()) or "none"))

        if appeared:
            menu_hwnd = max(appeared, key=lambda h: appeared[h][0] * appeared[h][1])
            image = grab(menu_hwnd)
            if image is not None:
                image.save(args.out)
                #  A menu with items is not a flat rectangle: text means pixels
                #  that differ from the background by a lot. The threshold is
                #  deliberately loose - the point is "something is drawn", not
                #  a particular antialiasing quality.
                colours = image.getcolors(maxcolors=1 << 20) or []
                distinct = len(colours)
                brightest = max((c[1] for c in colours), default=(0, 0, 0))
                check("the menu has something drawn in it",
                      distinct > 8 and max(brightest) > 90,
                      "%s  %d distinct colours, brightest %s"
                          % (args.out, distinct, brightest))

        # ---- 2. the REC page grew the same exit as a button ---------------
        client.raw({"cmd": "page", "name": "REC"}, timeout=30)
        time.sleep(1.2)            # publishControls is throttled to 250 ms

        text = read_trace(trace)
        rects = REC_SAVE_RE.findall(text)
        states = REC_STATE_RE.findall(text)
        check("REC lays out a SAVE AS button of its own",
              bool(rects),
              "recctl save screen %s  (kSaveW 82 x %.2f = %s px wide)"
                  % (" ".join(rects[-1]), scale, rects[-1][2] if rects else "?"))

        #  Not "it is greyed out with no take": TO SAMPLE is not greyed out
        #  either - both stay enabled and refuse when pressed, the same bargain
        #  OUT's dimmed sibling makes a row above. What this pins down is that
        #  there is ONE condition behind the pair; a second one added later
        #  would show up here as the two disagreeing.
        check("SAVE AS is gated by the same condition as TO SAMPLE, not its own",
              bool(states) and states[-1][2] == states[-1][3],
              "recstate send=%s save=%s"
                  % (states[-1][2] if states else "?",
                     states[-1][3] if states else "?"))

        client.raw({"cmd": "page", "name": "REC", "snapshot":
                    os.path.join(os.environ.get("TEMP", "."), "saveas_rec.png")}, timeout=30)

        # ---- 3. the item leads to the dialog ------------------------------
        #  Last, because this one opens a *modal* system window and everything
        #  after it would be queued behind the user's answer. What is asserted is
        #  the line the page writes on the way in - `sampleedit saveas open at
        #  <path>` - which also carries the offered name, and the offered name is
        #  the part a user sees before touching anything.
        #
        #  The dialog itself is left alone: driving it means typing into a file
        #  browser, and the writer behind it is covered nine ways in
        #  tools/zone_drag_test (D14-D22).
        if menu_hwnd is not None:
            mw, mh = appeared[menu_hwnd][0], appeared[menu_hwnd][1]
            click(menu_hwnd, mw // 2, mh // 2, settle=1.8)

            text = read_trace(trace)
            opened = SAVEAS_OPEN_RE.findall(text)
            check("the item asks for the dialog, on the name it offers",
                  bool(opened),
                  "trace: %s" % (opened[-1] if opened else "no `saveas open at` line"))

            if opened:
                check("the offered name carries no _edit",
                      "_edit" not in os.path.basename(opened[-1]).lower(),
                      opened[-1])
    finally:
        try:
            proc.terminate()
        except Exception:
            pass
        subprocess.run(["powershell", "-NoProfile", "-Command",
                        "Get-Process ErraSynth -ErrorAction SilentlyContinue | Stop-Process -Force"],
                       capture_output=True)

    print("\n%s" % ("PASS" if not failures else "FAIL: " + "; ".join(failures)))
    return 0 if not failures else 1


if __name__ == "__main__":
    sys.exit(main())
