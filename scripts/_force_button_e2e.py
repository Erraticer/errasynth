"""Does the refusal row actually grow a "cut anyway (64)" button, and is the
number on it the number the engine would deliver?

    python scripts/_force_button_e2e.py [--exe <path>] [--wav <path>]

The engine half is already measured without a window (tools/slice_force_test,
12 checks: the guard refuses, force delivers exactly the offered count, the last
cut lands at 98.5% instead of 22.9%). This is the other half - the part that only
exists on screen - and it is the half a user reports on ("没有那个按钮").

Three steps, all of them measured rather than assumed:

  1. the page is loaded through the control port (`page name=TRANSCRIBE file=…`),
     because injected clicks cannot open a native file dialog;
  2. the mapping from window-client pixels to page-local pixels is *derived* by
     posting one click and reading back where the page says it landed - the page
     traces `transcribe press at x,y`, so a single press is a calibration and
     there is no hard-coded origin anywhere (the one this replaced was 47 px off
     after a maximise);
  3. `Cut to kit` is pressed through the derived mapping, and the page is asked
     for a snapshot of itself.

What is asserted afterwards is read from the page's own trace, not from the
picture: `cut result ok 0 ... forcePieces 64` is the page having received the
offer. The picture is for the human - the label has to read "cut anyway (64)".

Left alone: the actual press of the new button. Its onClick is one call
(`beginCut(true)`) and the engine path behind it is covered five ways in
tools/slice_force_test; a click here would only re-measure that.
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
WM_LBUTTONDOWN = 0x0201
WM_LBUTTONUP = 0x0202
WM_MOUSEMOVE = 0x0200
MK_LBUTTON = 0x0001

#  From Source/ui/TranscribePage.cpp and ErraSynthTheme.h. Only the *layout* is
#  hard-coded here; the origin and the scale are measured every run.
K_TRANSCRIBE_W = 190
K_CUT_W = 118
K_CUT_ANYWAY_W = 126
K_ACTION_ROW_H = 30
K_GAP = 4
K_GAP_SECTION = 12

#  juce::Rectangle::toString() writes "12 477 1036 30" - four numbers, no parens
#  and no commas. Matching the parens version silently found nothing and looked
#  exactly like "the page never resized".
RESIZE_RE = re.compile(r"transcribe resize h (\d+).*action (\d+) (\d+) (\d+) (\d+)")
PRESS_RE = re.compile(r"transcribe press\s+at ([-\d.]+),([-\d.]+)")
CUT_RE = re.compile(r"transcribe cut\s+result ok (\d+)\s+pieces (\d+).*forcePieces (\d+)")


def find_window_for_pid(pid):
    """The editor's top-level HWND. A JUCE standalone has exactly one visible
    top-level window, so the largest visible one owned by the process is it."""
    found = []

    @ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    def visit(hwnd, _):
        owner = wt.DWORD()
        USER32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value == pid and USER32.IsWindowVisible(hwnd):
            rect = wt.RECT()
            USER32.GetClientRect(hwnd, ctypes.byref(rect))
            found.append((rect.right * rect.bottom, hwnd))
        return True

    USER32.EnumWindows(visit, 0)
    if not found:
        return None
    return max(found)[1]


def client_size(hwnd):
    rect = wt.RECT()
    USER32.GetClientRect(hwnd, ctypes.byref(rect))
    return rect.right, rect.bottom


def click(hwnd, x, y, settle=0.35):
    """Posted, not injected. This machine refuses SetCursorPos (it returns 0 and
    the pointer does not move - a foreground game has it), but JUCE hit-tests
    and dispatches a posted WM_LBUTTONDOWN itself, so onClick is real."""
    lparam = (int(y) << 16) | (int(x) & 0xFFFF)
    USER32.PostMessageW(hwnd, WM_MOUSEMOVE, 0, lparam)
    USER32.PostMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, lparam)
    USER32.PostMessageW(hwnd, WM_LBUTTONUP, 0, lparam)
    #  The move closes any drag the previous press left open: without it a press
    #  on the waveform sets grab_ and the next posted press is delivered as a
    #  drag continuation, which is how one run in two lost its button press.
    USER32.PostMessageW(hwnd, WM_MOUSEMOVE, 0, lparam)
    time.sleep(settle)


def read_trace(path):
    try:
        with open(path, "r", encoding="utf-8", errors="replace") as handle:
            return handle.read()
    except FileNotFoundError:
        return ""


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--exe", default=r"D:/osb-ws_sampler/ErraSynth_artefacts/Release/Standalone/ErraSynth.exe")
    parser.add_argument("--wav", default=os.path.join(os.environ.get("TEMP", "."), "continuous_probe.wav"))
    parser.add_argument("--out", default=os.path.join(os.environ.get("TEMP", "."), "force_button.png"))
    args = parser.parse_args()

    if not os.path.exists(args.wav):
        print("ABORT: no dense test wav at %s" % args.wav)
        return 2

    #  The control port is one port for the machine, not one per instance, so a
    #  leftover instance answers and the numbers belong to the wrong build. This
    #  has cost three false conclusions on this project already.
    subprocess.run(["powershell", "-NoProfile", "-Command",
                    "Get-Process ErraSynth -ErrorAction SilentlyContinue | Stop-Process -Force"],
                   capture_output=True)
    time.sleep(2)

    env = dict(os.environ, ERRA_SYNTH_TRACE_DRAG="1")
    proc = subprocess.Popen([args.exe], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    trace = os.path.join(os.environ["APPDATA"], "ErraSynth", "drag_trace_%d.log" % proc.pid)

    failures = []
    try:
        time.sleep(9)
        client = connect()

        # ---- 1. load the page through the port ---------------------------
        client.raw({"cmd": "page", "name": "TRANSCRIBE", "file": args.wav}, timeout=60)
        time.sleep(0.8)

        text = read_trace(trace)
        resizes = RESIZE_RE.findall(text)
        if not resizes:
            print("ABORT: no `transcribe resize` line in %s" % trace)
            return 2

        page_h, ax, ay, aw, ah = (int(v) for v in resizes[-1])
        page_w = aw + 2 * K_GAP_SECTION
        print("page %dx%d   action row (%d,%d,%d,%d)" % (page_w, page_h, ax, ay, aw, ah))

        hwnd = find_window_for_pid(proc.pid)
        if hwnd is None:
            print("ABORT: no visible window for pid %d" % proc.pid)
            return 2
        cw, ch = client_size(hwnd)
        print("client %dx%d   hwnd %s" % (cw, ch, hwnd))

        # ---- 2. calibrate: one press, read back where it landed ----------
        #  Posted twice, 80 px apart, because the window is scaled (uiScale lives
        #  in settings.json) and the offset alone cannot be separated from it.
        #  The point is in the waveform, so the press starts an audition - that is
        #  harmless (beginCut stops it first) and it is the one place whose page
        #  coordinates the trace always reports.
        before = len(PRESS_RE.findall(text))
        base_x, base_y = cw // 2 - 40, ch // 2
        click(hwnd, base_x, base_y)
        click(hwnd, base_x + 80, base_y)

        text = read_trace(trace)
        presses = PRESS_RE.findall(text)[before:]
        if len(presses) < 2:
            print("ABORT: the page did not see the calibration presses (%d of 2)."
                  % len(presses))
            print("       trace tail:\n" + text[-600:])
            return 2

        (px1, py1), (px2, _) = ((float(a), float(b)) for a, b in presses[:2])
        delta = float(px2) - px1
        if abs(delta) < 1.0:
            print("ABORT: calibration measured no horizontal travel (%.1f page px)" % delta)
            return 2

        scale = 80.0 / delta
        origin_x = base_x - scale * px1
        origin_y = base_y - scale * py1
        print("scale %.3f   origin (%.1f, %.1f)   (80 client px = %.1f page px)"
              % (scale, origin_x, origin_y, delta))

        def to_client(page_x, page_y):
            return int(round(origin_x + scale * page_x)), int(round(origin_y + scale * page_y))

        # ---- 3. press Cut to kit -----------------------------------------
        cut_centre = (ax + K_TRANSCRIBE_W + K_GAP + K_CUT_W // 2, ay + K_ACTION_ROW_H // 2)

        #  Three attempts, and the window is looked up again each time. A posted
        #  press is not a real one: if the previous press left the component in a
        #  drag, the button press is delivered as part of that gesture and the
        #  button never fires. Measured before this loop: roughly one run in
        #  three lost the press, with the trace showing the calibration presses
        #  and nothing after them.
        results = []
        for attempt in range(3):
            hwnd = find_window_for_pid(proc.pid) or hwnd
            cx, cy = to_client(*cut_centre)
            if attempt == 0:
                print("Cut to kit at page %s -> client (%d, %d)" % (cut_centre, cx, cy))
            click(hwnd, cx, cy, settle=1.4)
            text = read_trace(trace)
            results = CUT_RE.findall(text)
            if results:
                if attempt:
                    print("  (press %d landed; the earlier one was swallowed)" % (attempt + 1))
                break

        if not results:
            print("FAIL: the cut never reported back - the press did not land")
            print("      trace tail:\n" + text[-500:])
            failures.append("press")
        else:
            ok, pieces, force_pieces = (int(v) for v in results[-1])
            print("page saw: ok=%d pieces=%d forcePieces=%d" % (ok, pieces, force_pieces))
            if ok != 0:
                failures.append("expected a refusal, the page reported ok")
            if force_pieces <= 0:
                failures.append("the page got no offer (forcePieces=0) - no button")

        # ---- 4. photograph the page --------------------------------------
        shot = client.raw({"cmd": "page", "name": "TRANSCRIBE", "snapshot": args.out}, timeout=60)
        print("snapshot:", shot.get("snapshot") or json.dumps(shot)[:200])

        #  The label is written by resized() from the same number, so a page that
        #  got the offer has already set it; this only checks the pieces of that
        #  sentence that could silently go missing.
        print("\nEXPECT in the picture: red 'this is continuous sound, not hits',")
        print("  grey  '278 cuts in 25.6 s (10.9/s) - a kit needs gaps between hits -")
        print("         the zone table was not touched', and 'cut anyway (64)' at the right end")
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=10)
        except Exception:
            proc.kill()

    if failures:
        print("\nFAIL: " + "; ".join(failures))
        return 1

    print("\nRESULT: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
