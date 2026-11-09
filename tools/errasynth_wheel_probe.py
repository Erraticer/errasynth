"""Does the mouse wheel move a dial, and does it leave the page alone?

    python errasynth_wheel_probe.py --shot before.png
    python errasynth_wheel_probe.py --at 210,300 --control filter_1_cutoff \
                                    --notches 5 --shot before.png --after-shot after.png

Coordinates are the panel's own design space (the 1060 x 701 layout the UI is
drawn for). The conversion to physical pixels is *measured* off the window
rather than assumed: client width / 1060 is the multiplier, so it holds at every
UI scale and every desktop DPI without this script knowing either number.

★ Not PostMessage.  JUCE ignores synthesised WM_*MOUSE messages; the only
  delivery that works is the real cursor plus mouse_event() with the window in
  the foreground (this is the recipe errasynth-ui-capture trap 6 measured, and
  the reason click_client.py exists).
★ This process is DPI-aware before any rect is read, so GetClientRect and
  ImageGrab answer in the same physical pixels.  Without it the rect comes back
  virtualised and the cursor lands somewhere else entirely.
★ The whole run has to happen inside one process: every child spawned by a
  command dies when that command returns, so the app is launched here and this
  script stays alive for the duration.
"""
import argparse
import ctypes
import ctypes.wintypes as wt
import json
import os
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import errasynth_client as osx                    # noqa: E402

user32 = ctypes.windll.user32
user32.mouse_event.argtypes = [wt.DWORD, wt.DWORD, wt.DWORD, wt.DWORD, ctypes.c_void_p]

MOUSEEVENTF_WHEEL = 0x0800
MOUSEEVENTF_MOVE = 0x0001
VK_SHIFT = 0x10

RELEASE = r"ErraSynth_artefacts\Release\Standalone\ErraSynth.exe"
CANDIDATES = [os.path.join(t, RELEASE) for t in (r"C:\osb", r"D:\osb-build")]
EXE = os.environ.get("LIVE_EXE") or next(
    (c for c in CANDIDATES if os.path.exists(c)), CANDIDATES[0])

DESIGN_W, DESIGN_H = 1060, 701


def dpi_aware():
    try:
        # -4 = PER_MONITOR_AWARE_V2
        if user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4)):
            return "per-monitor-v2"
    except Exception:                              # noqa: BLE001
        pass
    try:
        ctypes.windll.shcore.SetProcessDpiAwareness(2)
        return "per-monitor"
    except Exception:                              # noqa: BLE001
        pass
    user32.SetProcessDPIAware()
    return "system"


def hwnd_for(pid):
    found = []
    proto = ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)

    def cb(hwnd, _):
        found.append(hwnd)
        return True

    user32.EnumWindows(proto(cb), 0)
    best = None
    best_area = 0
    for hwnd in found:
        if not user32.IsWindowVisible(hwnd):
            continue
        p = wt.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(p))
        if p.value != pid:
            continue
        # The process also puts up a tiny helper window; it is visible and it can
        # even carry the title, but it is not the editor. Take the biggest one
        # instead of the first - a 192x192 window has no panel in it to aim at.
        rect = wt.RECT()
        user32.GetClientRect(hwnd, ctypes.byref(rect))
        w, h = rect.right, rect.bottom
        if w < 500 or h < 350:
            continue
        n = user32.GetWindowTextLengthW(hwnd)
        buf = ctypes.create_unicode_buffer(n + 1)
        user32.GetWindowTextW(hwnd, buf, n + 1)
        if buf.value == "ErraSynth":
            return hwnd
        if w * h > best_area:
            best, best_area = hwnd, w * h
    return best


def focus(hwnd):
    user32.keybd_event(0x12, 0, 0, 0)              # ALT down: the documented unlock
    user32.keybd_event(0x12, 0, 2, 0)
    user32.BringWindowToTop(hwnd)
    user32.SetForegroundWindow(hwnd)
    time.sleep(0.25)
    return user32.GetForegroundWindow() == hwnd


def client_box(hwnd):
    rect = wt.RECT()
    user32.GetClientRect(hwnd, ctypes.byref(rect))
    origin = wt.POINT(0, 0)
    user32.ClientToScreen(hwnd, ctypes.byref(origin))
    return origin.x, origin.y, rect.right, rect.bottom


def grab(x, y, w, h, path):
    from PIL import ImageGrab
    img = ImageGrab.grab(bbox=(x, y, x + w, y + h), all_screens=True)
    img.save(path)
    return img


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--at", help="design coords X,Y to hover before wheeling")
    ap.add_argument("--page", help="bring this editor tab to the front first (OSC, FX, ...)")
    ap.add_argument("--all", action="store_true",
                    help="snapshot every control and print only what the wheel moved")
    ap.add_argument("--notches", type=int, default=0, help="+ = up, - = down")
    ap.add_argument("--shift", action="store_true", help="hold Shift (fine step)")
    ap.add_argument("--ctrl", action="store_true", help="hold Ctrl (coarse step)")
    ap.add_argument("--control", action="append", default=[], help="control to read")
    ap.add_argument("--shot", help="save a client screenshot before the wheel")
    ap.add_argument("--after-shot", help="save a client screenshot after the wheel")
    ap.add_argument("--settle", type=float, default=0.45)
    args = ap.parse_args()

    print("dpi awareness: %s" % dpi_aware())
    print("exe: %s" % EXE)

    settings_dir = tempfile.mkdtemp(prefix="errasynth_wheel_settings_")
    session_dir = tempfile.mkdtemp(prefix="errasynth_wheel_sessions_")
    env = dict(os.environ)
    env["ERRA_SYNTH_SETTINGS_DIR"] = settings_dir
    env["ERRA_AI_SESSION_DIR"] = session_dir

    ed = subprocess.Popen([EXE], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          env=env, cwd=HERE)
    try:
        card = os.path.join(osx.instance_dir(), "%d.json" % ed.pid)
        port = 0
        deadline = time.time() + 240
        while time.time() < deadline and port == 0:
            time.sleep(1.0)
            if os.path.exists(card):
                try:
                    with open(card, encoding="utf-8") as fh:
                        port = int(json.load(fh)["port"])
                except Exception:                  # noqa: BLE001
                    port = 0
        if port == 0:
            raise SystemExit("the control port never came up")
        print("control port %d  pid %d" % (port, ed.pid))

        def call(request):
            return osx._talk(port, request, timeout=15.0)

        hwnd = hwnd_for(ed.pid)
        if hwnd is None:
            # The port opens before the editor does (it is the processor that
            # listens), so finding the port is not the same as having a window.
            deadline = time.time() + 90
            while hwnd is None and time.time() < deadline:
                time.sleep(0.5)
                hwnd = hwnd_for(ed.pid)
        if hwnd is None:
            raise SystemExit("no window for pid %d" % ed.pid)
        print("fg: %s  hwnd %d" % (focus(hwnd), hwnd))
        time.sleep(0.8)

        x0, y0, cw, ch = client_box(hwnd)
        scale = cw / float(DESIGN_W)
        # The panel does not start at the client's top-left: the standalone draws
        # its own title bar *inside* the client area, so the panel hangs off the
        # bottom of it by ~40 design px. Aiming at the client origin put every
        # --at coordinate that far too low - it only looked right because the
        # knob cells are tall enough to catch a point 27 design px off. Measure
        # the origin from the two known sizes instead of guessing the bar height.
        ox, oy = x0 + (cw - DESIGN_W * scale) / 2.0, y0 + ch - DESIGN_H * scale
        print("client %dx%d at %d,%d  scale %.4f  panel origin %.0f,%.0f  (design %dx%d)"
              % (cw, ch, x0, y0, scale, ox, oy, DESIGN_W, DESIGN_H))

        if args.shot:
            grab(x0, y0, cw, ch, args.shot)
            print("shot: %s" % args.shot)

        def read(names):
            if not names:
                return {}
            return call({"cmd": "get", "names": names})["values"]

        every = []
        if args.all:
            every = [p["name"] for p in call({"cmd": "list"})["params"]]

        if args.page:
            print("page: %s" % call({"cmd": "page", "name": args.page}))
            time.sleep(0.8)
            if args.shot:
                grab(x0, y0, cw, ch, args.shot)
                print("shot: %s" % args.shot)

        before = read(args.control)
        prev_all = read(every) if every else {}

        def report(prev):
            if not every:
                return prev
            cur = read(every)
            moved = [(n, prev.get(n), cur.get(n)) for n in every
                     if prev.get(n) != cur.get(n)]
            print("  changed: %d of %d" % (len(moved), len(every)))
            for n, b, a in moved[:10]:
                print("    %-28s %s -> %s" % (n, b, a))
            return cur

        if args.at and args.notches:
            points = [tuple(float(v) for v in p.split(","))
                      for p in args.at.split(";") if p.strip()]

            for dx, dy in points:
                sx, sy = int(ox + dx * scale), int(oy + dy * scale)
                print("wheel: %d notches at design %s -> screen %d,%d"
                      % (args.notches, (dx, dy), sx, sy))

                # Two-step move, then a move event: JUCE only knows where the
                # cursor is from a move it actually receives.
                user32.SetCursorPos(sx - 40, sy)
                time.sleep(0.10)
                user32.SetCursorPos(sx, sy)
                time.sleep(0.10)
                user32.mouse_event(MOUSEEVENTF_MOVE, 0, 0, 0, None)
                time.sleep(0.20)

                if args.shift:
                    user32.keybd_event(VK_SHIFT, 0, 0, 0)
                if args.ctrl:
                    user32.keybd_event(0x11, 0, 0, 0)
                time.sleep(0.05)

                step = 120 if args.notches > 0 else -120
                for _ in range(abs(args.notches)):
                    user32.mouse_event(MOUSEEVENTF_WHEEL, 0, 0, step, None)
                    time.sleep(0.10)

                if args.shift:
                    user32.keybd_event(VK_SHIFT, 0, 2, 0)
                if args.ctrl:
                    user32.keybd_event(0x11, 0, 2, 0)

                time.sleep(args.settle)
                prev_all = report(prev_all)

        if args.after_shot:
            grab(x0, y0, cw, ch, args.after_shot)
            print("after shot: %s" % args.after_shot)

        after = read(args.control)

        print("")
        for name in args.control:
            b = before.get(name)
            a = after.get(name)
            print("  %-24s %s -> %s" % (name, b, a))

        prev_all = report(prev_all)
        print(json.dumps({"before": before, "after": after}, indent=1))
    finally:
        try:
            ed.terminate()
        except Exception:                          # noqa: BLE001
            pass


if __name__ == "__main__":
    main()
