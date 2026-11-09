"""Does a double-click open the typed-value plate, and does typing reach the engine?

    python errasynth_value_entry_probe.py --at 40,81 --type "3" \
        --control osc_1_transpose --shot _ws/ue_before.png --open-shot _ws/ue_open.png

Coordinates are the panel's own design space (the 1060 x 701 layout), converted
to physical pixels by measuring the window - the same rule as
errasynth_wheel_probe.py, and for the same reason: it holds at every UI scale and
every desktop DPI without this script knowing either.

What it measures, in the order it happens:

  1. the value before (control port `get`)
  2. a real double-click at --at, then a screenshot (`--open-shot`) - the plate
     is the only thing in this test that a control port cannot see
  3. whatever --type says, key by key, then Enter
  4. the value after, and every parameter that moved (`--all`)

★ Real input only. PostMessage is ignored by JUCE (see errasynth_wheel_probe).
★ The window has to be foreground before the keys go in, or the keystrokes land
  in whatever the desktop had in front.
★ One process for the whole run: a child spawned by a command dies when that
  command returns, so the app is launched here and this script stays alive.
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

MOUSEEVENTF_LEFTDOWN = 0x0002
MOUSEEVENTF_LEFTUP = 0x0004
MOUSEEVENTF_RIGHTDOWN = 0x0008
MOUSEEVENTF_RIGHTUP = 0x0010
MOUSEEVENTF_MOVE = 0x0001

RELEASE = r"ErraSynth_artefacts\Release\Standalone\ErraSynth.exe"
CANDIDATES = [os.path.join(t, RELEASE) for t in (r"C:\osb", r"D:\osb-build")]
EXE = os.environ.get("LIVE_EXE") or next(
    (c for c in CANDIDATES if os.path.exists(c)), CANDIDATES[0])

DESIGN_W, DESIGN_H = 1060, 701

# What a keyboard can say to the field. The editor refuses letters, so these are
# all the keys a real run needs; anything else is a bug in the test, not a
# feature request.
KEYS = {".": 0xBE, "-": 0xBD, "+": 0xBB, "%": 0x35, " ": 0x20}
VK_SHIFT = 0x10
VK_RETURN = 0x0D
VK_ESCAPE = 0x1B
VK_BACK = 0x08


def dpi_aware():
    try:
        if user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4)):   # per-monitor v2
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


def hwnd_for(pid, min_w=800, min_h=500):
    found = []
    proto = ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)

    def cb(hwnd, _):
        found.append(hwnd)
        return True

    user32.EnumWindows(proto(cb), 0)
    best = None
    for hwnd in found:
        if not user32.IsWindowVisible(hwnd):
            continue
        p = wt.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(p))
        if p.value != pid:
            continue

        # The editor window, not whatever else the process happens to own: a
        # splash or a helper is also visible, is also the right pid, and is the
        # size of a postage stamp. Measuring rather than trusting the title,
        # because the title is only set once the editor is up.
        rect = wt.RECT()
        user32.GetWindowRect(hwnd, ctypes.byref(rect))
        if (rect.right - rect.left) < min_w or (rect.bottom - rect.top) < min_h:
            continue

        n = user32.GetWindowTextLengthW(hwnd)
        buf = ctypes.create_unicode_buffer(n + 1)
        user32.GetWindowTextW(hwnd, buf, n + 1)
        if buf.value == "ErraSynth":
            return hwnd
        if best is None:
            best = hwnd
    return best


def focus(hwnd):
    user32.keybd_event(0x12, 0, 0, 0)              # ALT tap: the documented unlock
    user32.keybd_event(0x12, 0, 2, 0)

    # Topmost as well as foreground. The desktop this runs on has the agent's own
    # window on it and that window is itself always-on-top, so a merely
    # "foreground" synth is still behind it - the clicks and the screenshot would
    # both land on the chat app.
    HWND_TOPMOST, SWP_NOMOVE, SWP_NOSIZE, SWP_SHOWWINDOW = -1, 0x0002, 0x0001, 0x0040
    user32.SetWindowPos.argtypes = [wt.HWND, wt.HWND, ctypes.c_int, ctypes.c_int,
                                    ctypes.c_int, ctypes.c_int, wt.UINT]
    ok = user32.SetWindowPos (wt.HWND (hwnd), wt.HWND (HWND_TOPMOST), 0, 0, 0, 0,
                              SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW)

    # SetForegroundWindow is refused for a window that did not just receive input
    # from the user. Attaching to the foreground thread's input queue is the
    # supported way round that refusal.
    kernel32 = ctypes.windll.kernel32
    for _ in range(6):
        fg = user32.GetForegroundWindow()
        if fg == hwnd:
            break
        tid_fg = user32.GetWindowThreadProcessId (fg, None)
        tid_me = kernel32.GetCurrentThreadId()
        user32.AttachThreadInput (tid_me, tid_fg, True)
        user32.BringWindowToTop (hwnd)
        user32.SetForegroundWindow (hwnd)
        user32.SetFocus (hwnd)
        user32.AttachThreadInput (tid_me, tid_fg, False)
        time.sleep (0.25)

    time.sleep (0.25)
    print ("topmost=%s fg=%s" % (bool (ok),
                                 user32.GetForegroundWindow() == hwnd))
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


def move_to(sx, sy):
    # Two steps and a move event: JUCE only knows where the cursor is from a move
    # it actually receives (same recipe as the wheel probe).
    user32.SetCursorPos(sx - 40, sy)
    time.sleep(0.10)
    user32.SetCursorPos(sx, sy)
    time.sleep(0.10)
    user32.mouse_event(MOUSEEVENTF_MOVE, 0, 0, 0, None)
    time.sleep(0.15)


def double_click(sx, sy):
    move_to(sx, sy)
    for _ in range(2):
        user32.mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, None)
        time.sleep(0.03)
        user32.mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, None)
        time.sleep(0.06)


def single_click(sx, sy, button="left"):
    move_to(sx, sy)
    down, up = ((MOUSEEVENTF_RIGHTDOWN, MOUSEEVENTF_RIGHTUP) if button == "right"
                else (MOUSEEVENTF_LEFTDOWN, MOUSEEVENTF_LEFTUP))
    user32.mouse_event(down, 0, 0, 0, None)
    time.sleep(0.04)
    user32.mouse_event(up, 0, 0, 0, None)
    time.sleep(0.30)


def design_point(ox, oy, scale, text):
    dx, dy = (float(v) for v in text.split(","))
    return int(ox + dx * scale), int(oy + dy * scale)


def tap(vk, shift=False):
    if shift:
        user32.keybd_event(VK_SHIFT, 0, 0, 0)
    user32.keybd_event(vk, 0, 0, 0)
    time.sleep(0.02)
    user32.keybd_event(vk, 0, 2, 0)
    if shift:
        user32.keybd_event(VK_SHIFT, 0, 2, 0)
    time.sleep(0.03)


def type_text(text):
    for ch in text:
        if ch.isdigit():
            tap(0x30 + int(ch))
        elif ch == "%":
            # Shift+5 on every layout this runs on; the field refuses letters,
            # so a layout where this is wrong shows up as "nothing committed".
            tap(0x35, shift=True)
        elif ch in KEYS:
            tap(KEYS[ch])
        else:
            raise SystemExit("cannot type %r" % ch)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--at", required=True, help="design coords X,Y of the control")
    ap.add_argument("--page", default="OSC", help="editor tab to bring to the front")
    ap.add_argument("--type", default="", help="text to type after opening the plate")
    ap.add_argument("--enter", action="store_true", default=True)
    ap.add_argument("--escape", action="store_true", help="press Esc instead of Enter")
    ap.add_argument("--arrows", type=int, default=0, help="Up (+) / Down (-) presses")
    ap.add_argument("--control", action="append", default=[], help="control to read")
    # Some questions only exist away from the default: "does the plate's own
    # bottom row put the value back" is unobservable on a control that is
    # already sitting on its default. Set through the control port first, so the
    # plate is the only thing the run is testing.
    ap.add_argument("--pre-set", action="append", default=[],
                    help="NAME=VALUE to set before the click")
    ap.add_argument("--all", action="store_true", help="report every parameter that moved")
    ap.add_argument("--shot", help="client screenshot before the double-click")
    ap.add_argument("--open-shot", help="client screenshot with the plate open")
    ap.add_argument("--after-shot", help="client screenshot after the commit")
    # The modulation menu is the other way into the same plate: right-click a
    # control, then pick "Set value...". Its presence is only visible, so this
    # takes a picture instead of asserting.
    ap.add_argument("--right-at", help="design X,Y to right-click first (then Esc)")
    ap.add_argument("--menu-shot", help="client screenshot with the menu open")
    # The plate's own bottom row is the reset. Clicking it means clicking inside
    # the plate, i.e. at a point this script cannot derive - the trace line
    # "place-xy / place-wh" says where the plate landed, and this takes that.
    ap.add_argument("--then-click", help="design X,Y to click after the plate opens")
    ap.add_argument("--then-shot", help="client screenshot after --then-click")
    ap.add_argument("--settle", type=float, default=0.6)
    # The plate is placed in panel coordinates and clamped to the panel, so the
    # question at another zoom is only "did the arithmetic survive the scale".
    # The window's client size already scales, so the click mapping does too.
    ap.add_argument("--ui-scale", type=float, default=0.0,
                    help="write settings.json with this uiScale before launching")
    args = ap.parse_args()

    print("dpi awareness: %s" % dpi_aware())
    print("exe: %s" % EXE)

    settings_dir = tempfile.mkdtemp(prefix="errasynth_ue_settings_")
    session_dir = tempfile.mkdtemp(prefix="errasynth_ue_sessions_")
    env = dict(os.environ)
    env["ERRA_SYNTH_SETTINGS_DIR"] = settings_dir
    env["ERRA_AI_SESSION_DIR"] = session_dir
    # The "double-click -> plate" path is invisible to a control port and a failed
    # open looks exactly like a click that never arrived. The synth writes one
    # line per step to this file when the variable is set (ValueEntry.h).
    env["ERRA_SYNTH_TRACE_ENTRY"] = "1"
    trace_file = os.path.join(tempfile.gettempdir(), "erra_entry_trace.txt")
    try:
        os.remove(trace_file)
    except OSError:
        pass

    if args.ui_scale > 0:
        with open(os.path.join(settings_dir, "settings.json"), "w",
                  encoding="utf-8") as fh:
            json.dump({"uiScale": args.ui_scale}, fh)
        print("settings.json: uiScale %s" % args.ui_scale)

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
        # The client area is not the panel. The standalone window draws its own
        # title bar *inside* the client, above a body that is always 1060 x 701
        # design px - so the panel starts some way down, and a click measured
        # from the client's top-left lands that far too low. Every coordinate in
        # this script is a panel coordinate, so the origin has to be measured:
        # deriving it from the two known sizes keeps it right at every UI scale
        # without this script knowing how tall the title bar is.
        ox, oy = x0 + (cw - DESIGN_W * scale) / 2.0, y0 + ch - DESIGN_H * scale
        print("client %dx%d at %d,%d  scale %.4f  panel origin %.0f,%.0f"
              % (cw, ch, x0, y0, scale, ox, oy))

        if args.page:
            print("page: %s" % call({"cmd": "page", "name": args.page}))
            time.sleep(0.9)

        every = [p["name"] for p in call({"cmd": "list"})["params"]] if args.all else []

        for item in args.pre_set:
            n, _, v = item.partition("=")
            print("pre-set %s = %s -> %s" % (n, v, call({"cmd": "set", "name": n,
                                                        "value": float(v)})))
        if args.pre_set:
            time.sleep(0.4)

        def read(names):
            return call({"cmd": "get", "names": names})["values"] if names else {}

        before = read(args.control)
        prev_all = read(every) if every else {}

        if args.shot:
            grab(x0, y0, cw, ch, args.shot)
            print("shot: %s" % args.shot)

        if args.right_at:
            rx, ry = design_point(ox, oy, scale, args.right_at)
            print("right-click at design %s -> screen %d,%d" % (args.right_at, rx, ry))
            single_click(rx, ry, "right")
            time.sleep(args.settle)
            if args.menu_shot:
                grab(x0, y0, cw, ch, args.menu_shot)
                print("menu shot: %s" % args.menu_shot)
            tap(VK_ESCAPE)               # the menu is modal; close it either way
            time.sleep(args.settle)

        sx, sy = design_point(ox, oy, scale, args.at)
        print("double-click at design %s -> screen %d,%d" % (args.at, sx, sy))
        double_click(sx, sy)
        time.sleep(args.settle)

        if args.open_shot:
            grab(x0, y0, cw, ch, args.open_shot)
            print("open shot: %s" % args.open_shot)

        if args.then_click:
            cx2, cy2 = design_point(ox, oy, scale, args.then_click)
            print("click at design %s -> screen %d,%d" % (args.then_click, cx2, cy2))
            single_click(cx2, cy2)
            time.sleep(args.settle)
            if args.then_shot:
                grab(x0, y0, cw, ch, args.then_shot)
                print("then shot: %s" % args.then_shot)

        for _ in range(abs(args.arrows)):
            tap(0x26 if args.arrows > 0 else 0x28)     # VK_UP / VK_DOWN
            time.sleep(0.10)

        if args.type:
            print("type: %r" % args.type)
            type_text(args.type)

        if args.escape:
            tap(VK_ESCAPE)
        else:
            tap(VK_RETURN)

        time.sleep(args.settle)

        if args.after_shot:
            grab(x0, y0, cw, ch, args.after_shot)
            print("after shot: %s" % args.after_shot)

        after = read(args.control)
        for name in args.control:
            print("  %-24s %s -> %s" % (name, before.get(name), after.get(name)))

        if every:
            cur = read(every)
            moved = [(n, prev_all.get(n), cur.get(n)) for n in every
                     if prev_all.get(n) != cur.get(n)]
            print("  changed: %d of %d" % (len(moved), len(every)))
            for n, b, a in moved[:10]:
                print("    %-28s %s -> %s" % (n, b, a))

        print(json.dumps({"before": before, "after": after}, indent=1))

        # The trace answers the one question a screenshot cannot: did the
        # double-click reach a control at all?
        if os.path.exists(trace_file):
            with open(trace_file, encoding="utf-8", errors="replace") as fh:
                lines = [ln.rstrip() for ln in fh if ln.strip()]
            print("trace (%d lines):" % len(lines))
            for ln in lines[-12:]:
                print("  " + ln)
        else:
            print("trace: none written - no double-click reached a cell")
    finally:
        try:
            ed.terminate()
        except Exception:                          # noqa: BLE001
            pass


if __name__ == "__main__":
    main()
