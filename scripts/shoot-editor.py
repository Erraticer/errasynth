"""Launch OpenSynth's standalone build, screenshot tabs, leave it running.

    python shoot_ui.py OUT_PREFIX [TAB ...]

Tabs are clicked by posting WM_LBUTTONDOWN/UP in client coordinates, which
works without stealing focus from whatever the user is doing. The tab x
positions below were measured off a 1020-wide editor at 150% scaling; they
only need to be roughly inside the right tab.

The window is captured with PrintWindow(PW_RENDERFULLCONTENT) rather than
ImageGrab.grab(), because a full-screen game in the foreground would otherwise
end up in the picture.
"""
import ctypes
import ctypes.wintypes as wt
import os
import subprocess
import sys
import time

from PIL import Image

EXE = r"C:\osb\OpenSynth_artefacts\Release\Standalone\OpenSynth.exe"

# Client-area x of the middle of each tab. Tab widths follow their label, so
# these move whenever a tab is added or renamed - they are estimates, and
# OPEN_SYNTH_TAB (which the app reads at startup) is the reliable way to reach a
# page. Clicking stays useful for anything that has to happen after startup.
TAB_X = {"OSC": 25, "FILTER": 81, "ENV": 135, "LFO": 185,
         "RANDOM": 241, "MATRIX": 303, "FX": 358, "VOICE": 411}
TAB_Y = 36

u32 = ctypes.windll.user32
gdi = ctypes.windll.gdi32
dwm = ctypes.windll.dwmapi

WM_LBUTTONDOWN = 0x0201
WM_LBUTTONUP = 0x0202
DETACHED_PROCESS = 0x00000008
CREATE_NEW_PROCESS_GROUP = 0x00000200


class RECT(ctypes.Structure):
    _fields_ = [("l", ctypes.c_long), ("t", ctypes.c_long),
                ("r", ctypes.c_long), ("b", ctypes.c_long)]


class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [("biSize", wt.DWORD), ("biWidth", ctypes.c_long),
                ("biHeight", ctypes.c_long), ("biPlanes", wt.WORD),
                ("biBitCount", wt.WORD), ("biCompression", wt.DWORD),
                ("biSizeImage", wt.DWORD), ("biXPelsPerMeter", ctypes.c_long),
                ("biYPelsPerMeter", ctypes.c_long), ("biClrUsed", wt.DWORD),
                ("biClrImportant", wt.DWORD)]


def launch():
    proc = subprocess.Popen([EXE],
                            creationflags=DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP,
                            close_fds=True)
    print("launched pid", proc.pid)
    return proc


def findWindow(pid):
    hits = []
    proto = ctypes.WINFUNCTYPE(ctypes.c_bool, wt.HWND, wt.LPARAM)

    def callback(hwnd, _):
        owner = wt.DWORD()
        u32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value != pid:
            return True
        length = u32.GetWindowTextLengthW(hwnd)
        if length == 0:
            return True
        buf = ctypes.create_unicode_buffer(length + 2)
        u32.GetWindowTextW(hwnd, buf, length + 2)
        if buf.value == "OpenSynth":
            hits.append(hwnd)
        return True

    u32.EnumWindows(proto(callback), 0)
    return hits[0] if hits else None


def shoot(hwnd, path):
    u32.RedrawWindow(hwnd, None, None, 0x0001 | 0x0080 | 0x0100)  # invalidate all
    time.sleep(1.2)
    d = RECT()
    dwm.DwmGetWindowAttribute(hwnd, 9, ctypes.byref(d), ctypes.sizeof(d))
    width, height = d.r - d.l, d.b - d.t

    hdcWindow = u32.GetWindowDC(hwnd)
    hdcMemory = gdi.CreateCompatibleDC(hdcWindow)
    hbitmap = gdi.CreateCompatibleBitmap(hdcWindow, width, height)
    gdi.SelectObject(hdcMemory, hbitmap)
    u32.PrintWindow(hwnd, hdcMemory, 2)                 # PW_RENDERFULLCONTENT

    info = BITMAPINFOHEADER()
    info.biSize = ctypes.sizeof(info)
    info.biWidth, info.biHeight = width, -height
    info.biPlanes, info.biBitCount = 1, 32
    buf = ctypes.create_string_buffer(width * height * 4)
    gdi.GetDIBits(hdcMemory, hbitmap, 0, height, buf, ctypes.byref(info), 0)

    img = Image.frombuffer("RGBA", (width, height), buf, "raw", "BGRA", 0, 1).convert("RGB")
    img.save(path)
    print("  saved %s  %s" % (path, img.size))

    gdi.DeleteObject(hbitmap)
    gdi.DeleteDC(hdcMemory)
    u32.ReleaseDC(hwnd, hdcWindow)


def click(hwnd, x, y):
    lp = (y << 16) | x
    u32.PostMessageW(hwnd, WM_LBUTTONDOWN, 1, lp)
    u32.PostMessageW(hwnd, WM_LBUTTONUP, 0, lp)
    time.sleep(0.8)


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 1

    prefix = sys.argv[1]
    # If the app was told which tab to open on (OPEN_SYNTH_TAB), clicking would
    # only get in the way.
    tabs = sys.argv[2:] or ([] if os.environ.get("OPEN_SYNTH_TAB") else ["OSC"])

    proc = launch()
    hwnd = None
    for _ in range(5):
        time.sleep(3)
        hwnd = findWindow(proc.pid)
        if hwnd:
            break
    if hwnd is None:
        print("no window appeared")
        return 1

    if u32.IsIconic(hwnd):
        u32.ShowWindow(hwnd, 4)          # SW_SHOWNOACTIVATE: restore, keep focus
        time.sleep(1.0)

    if not tabs:
        shoot(hwnd, "%s.png" % prefix)
    else:
        for tab in tabs:
            if tab in TAB_X:
                click(hwnd, TAB_X[tab], TAB_Y)
            shoot(hwnd, "%s_%s.png" % (prefix, tab))

    with open("_ui_pid.txt", "w") as fh:
        fh.write("%d %d" % (proc.pid, hwnd))

    if os.environ.get("SHOOT_EXIT"):
        proc.terminate()          # a normal close, so the discovery card is removed
        print("closed pid %d" % proc.pid)

    print("pid=%d hwnd=%d" % (proc.pid, hwnd))
    return 0


if __name__ == "__main__":
    sys.exit(main())
