"""Capture the ErraSynth / ErraSynth FX standalone editor at a chosen UI scale.

    python scripts/shoot-hero.py OUT.png --exe synth --tab OSC --ui 1.5
    python scripts/shoot-hero.py OUT.png --exe fx    --tab FX  --ui 1.5

The two shots the site's hero and the FX section use:

    #  synth, OSC page, the Default patch, filter 1 switched on (the Default
    #  patch leaves both filters bypassed, and the pane then reads "BYPASS")
    python scripts/shoot-hero.py raw-osc.png --exe synth --tab OSC --ui 1.5 \
        --preset resources/presets/Default.errasynth \
        --set filter_1_on=1 --set filter_1_cutoff=72 --set filter_1_resonance=0.35

    #  FX, ten pedals on (the FX build restores an empty rack, so every pedal
    #  would read BYPASS), and a name in the preset box
    python scripts/shoot-hero.py raw-fx.png --exe fx --tab FX --ui 1.5 \
        --set chorus_on=1 --set compressor_on=1 --set delay_on=1 \
        --set distortion_on=1 --set eq_on=1 --set filter_fx_on=1 \
        --set flanger_on=1 --set phaser_on=1 --set reverb_on=1 \
        --set frequency_shifter_on=1 --name Default

Then scale the raw PNG to 2164 wide and write it as the .webp the page loads:

    python -c "from PIL import Image; im=Image.open('raw-osc.png').convert('RGB'); \
        im.resize((2164, round(im.height*2164/im.width)), Image.LANCZOS) \
          .save('site/assets/shot-osc.webp', quality=92, method=6)"

Why this exists: the site's hero images were shot at the 75% SIZE step, which is
1196 px wide - half of what an 1160 px CSS container asks for on a HiDPI screen,
so the page had to upscale them and they looked soft.

The editor redraws its layout at whatever size the window is (ErraSynthEditor::
resized derives uiScale from getWidth()/kWidth), so a bigger window is a
*sharper* picture rather than a stretched one. This resizes the desktop window
past the screen if need be and grabs it with PrintWindow(PW_RENDERFULLCONTENT),
which renders the window's own surface rather than a screen grab, so the
off-screen part is still there.

Three details that decide whether the picture is usable:

  * DPI awareness. An unaware process sees every rectangle divided by the
    desktop scale, so "resize to 2x" quietly becomes "resize to 1.33x". Set
    first, before any window call.
  * The client area, not the window. The standalone carries a native title bar
    and an Options button; the old shots cropped 33 px off the top to lose it.
    Cropping by the measured client origin does the same thing without guessing.
  * The mouse. A tooltip that happens to be up ("DETUNE PWR 1.50") is a label
    across the controls, and it is in the picture because the pointer was there.
    Parked in the corner before the shot.
"""
import argparse
import ctypes
import ctypes.wintypes as wt
import os
import subprocess
import sys
import time

from PIL import Image

#  <repo>/scripts -> <repo>/tools, where errasynth_client lives. Derived rather
#  than written down: this file is checked in, and a hard-coded worktree path
#  would be wrong for every checkout but the one it was written in.
TOOLS = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "tools")
if TOOLS not in sys.path:
    sys.path.insert(0, TOOLS)

EXES = {
    "synth": r"C:\osb\ErraSynth_artefacts\Release\Standalone\ErraSynth.exe",
    "fx": r"C:\osb\ErraSynthFX_artefacts\Release\Standalone\ErraSynth FX.exe",
}

#  The layout's own size. kWidth is that number in ErraSynthTheme.h; kHeight is
#  the sum of the five bands and is read back from the window instead of copied,
#  so a band changing height does not silently make this wrong.
K_WIDTH = 1060

#  Height of the JUCE title strip the standalone draws above the editor, in
#  logical px - inside the client rect, so it is not stripped by cropping to the
#  client. 22 is what the old shots were cropped by (33 physical at 150%).
TITLE_STRIP = 22

u32 = ctypes.windll.user32
gdi = ctypes.windll.gdi32
dwm = ctypes.windll.dwmapi

DETACHED_PROCESS = 0x00000008
CREATE_NEW_PROCESS_GROUP = 0x00000200


class RECT(ctypes.Structure):
    _fields_ = [("l", ctypes.c_long), ("t", ctypes.c_long),
                ("r", ctypes.c_long), ("b", ctypes.c_long)]


class POINT(ctypes.Structure):
    _fields_ = [("x", ctypes.c_long), ("y", ctypes.c_long)]


class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [("biSize", wt.DWORD), ("biWidth", ctypes.c_long),
                ("biHeight", ctypes.c_long), ("biPlanes", wt.WORD),
                ("biBitCount", wt.WORD), ("biCompression", wt.DWORD),
                ("biSizeImage", wt.DWORD), ("biXPelsPerMeter", ctypes.c_long),
                ("biYPelsPerMeter", ctypes.c_long), ("biClrUsed", wt.DWORD),
                ("biClrImportant", wt.DWORD)]


def be_dpi_aware():
    """Per-monitor v2, before anything else touches a window."""
    try:
        #  -4 is DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
        ctypes.windll.user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
    except Exception:
        ctypes.windll.shcore.SetProcessDpiAwareness(2)


def find_window(pid, timeout=45.0, want="ErraSynth"):
    """The editor window owned by `pid`.

    Not "the first titled window": the process also owns a hidden helper called
    `DirectSound`, and grabbing that one yields a 348x62 sliver of nothing.
    """
    proto = ctypes.WINFUNCTYPE(ctypes.c_bool, wt.HWND, wt.LPARAM)
    deadline = time.time() + timeout
    while time.time() < deadline:
        hits = []

        def callback(hwnd, _):
            owner = wt.DWORD()
            u32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
            if owner.value != pid or not u32.IsWindowVisible(hwnd):
                return True
            n = u32.GetWindowTextLengthW(hwnd)
            if n == 0:
                return True
            buf = ctypes.create_unicode_buffer(n + 2)
            u32.GetWindowTextW(hwnd, buf, n + 2)
            if not buf.value.startswith(want):
                return True
            r = RECT()
            u32.GetWindowRect(hwnd, ctypes.byref(r))
            hits.append(((r.r - r.l) * (r.b - r.t), hwnd, buf.value))
            return True

        u32.EnumWindows(proto(callback), 0)
        if hits:
            hits.sort(reverse=True)
            return hits[0][1], hits[0][2]
        time.sleep(0.5)
    return (None, None)


def frame(hwnd, tries=6):
    d = RECT()
    for _ in range(tries):
        dwm.DwmGetWindowAttribute(hwnd, 9, ctypes.byref(d), ctypes.sizeof(d))
        if d.r - d.l > 0 and d.b - d.t > 0:
            return d
        u32.RedrawWindow(hwnd, None, None, 0x0001 | 0x0080 | 0x0100)
        time.sleep(0.5)
    return d


def client_size(hwnd):
    r = RECT()
    u32.GetClientRect(hwnd, ctypes.byref(r))
    return r.r - r.l, r.b - r.t


def client_origin_in_window(hwnd):
    """Where the client area starts inside the window, in physical px."""
    p = POINT(0, 0)
    u32.ClientToScreen(hwnd, ctypes.byref(p))
    w = RECT()
    u32.GetWindowRect(hwnd, ctypes.byref(w))
    return p.x - w.l, p.y - w.t


def banner_rows(img):
    """Height of the warning band at the top, or 0 when there is none."""
    #  Sampled low and to the left: inside the band whether it is drawn at 150%
    #  or 200%, and clear of the text that runs along its middle.
    band = img.getpixel((5, 14))
    if band == (232, 236, 244):                 # the window's own background
        return 0
    last = 0
    for y in range(0, min(160, img.height)):
        row = [img.getpixel((x, y)) for x in range(0, img.width, 23)]
        close = sum(1 for c in row if max(abs(c[i] - band[i]) for i in range(3)) <= 8)
        if close >= 0.6 * len(row):
            last = y
        elif y > 40 and last:
            break
    return last + 2 if last else 0


def shoot(hwnd, path, banner=False):
    w = RECT()
    u32.GetWindowRect(hwnd, ctypes.byref(w))
    width, height = w.r - w.l, w.b - w.t
    cw, ch = client_size(hwnd)
    ox, oy = client_origin_in_window(hwnd)

    u32.RedrawWindow(hwnd, None, None, 0x0001 | 0x0080 | 0x0100)
    time.sleep(1.0)

    hdc = u32.GetWindowDC(hwnd)
    mem = gdi.CreateCompatibleDC(hdc)
    bmp = gdi.CreateCompatibleBitmap(hdc, width, height)
    gdi.SelectObject(mem, bmp)
    ok = u32.PrintWindow(hwnd, mem, 2)          # PW_RENDERFULLCONTENT

    info = BITMAPINFOHEADER()
    info.biSize = ctypes.sizeof(info)
    info.biWidth, info.biHeight = width, -height
    info.biPlanes, info.biBitCount = 1, 32
    buf = ctypes.create_string_buffer(width * height * 4)
    gdi.GetDIBits(mem, bmp, 0, height, buf, ctypes.byref(info), 0)

    img = Image.frombuffer("RGBA", (width, height), buf, "raw", "BGRA", 0, 1).convert("RGB")
    gdi.DeleteObject(bmp)
    gdi.DeleteDC(mem)
    u32.ReleaseDC(hwnd, hdc)

    #  Client area, then the title strip off the top: it carries the window
    #  title and JUCE's Options button, which are not part of the product.
    strip = int(round(TITLE_STRIP * (u32.GetDpiForWindow(hwnd) / 96.0)))
    img = img.crop((ox, oy + strip, ox + cw, oy + ch))

    #  The FX standalone opens with "Audio input is muted to avoid feedback
    #  loop" across the top, because it has no input device to feed it. True,
    #  and not something a product shot is about - the 12-08 shots erased the
    #  same band by colour, which left the pixels underneath whatever the
    #  eraser missed. Cropping the band off is the same decision without
    #  inventing pixels.
    if banner:
        img = img.crop((0, banner_rows(img), img.width, img.height))
    img.save(path)
    return ok, img.size, img


def control_port(pid, timeout=40.0):
    """The Client for `pid`, or None.

    The port, not the window, is the readiness signal for anything that talks:
    it comes up on first audio, and it is the same handle errasynth.py uses.
    """
    sys.path.insert(0, TOOLS)
    import errasynth_client as ec

    deadline = time.time() + timeout
    while time.time() < deadline:
        for inst in ec.discover():
            if inst.pid == pid:
                return ec.Client(inst.port)
        time.sleep(1.0)
    return None


def load_preset(pid, path):
    """Hand the running instance a preset over its control port.

    Used to get the hero shot onto a named patch instead of whatever the last
    session left in ErraSynth.settings, which is a dev leftover with a name like
    `_b3_payload` printed across the top of the picture.
    """
    sys.path.insert(0, TOOLS)
    import errasynth_client as ec

    deadline = time.time() + 40.0
    while time.time() < deadline:
        for inst in ec.discover():
            if inst.pid == pid:
                r = ec.Client(inst.port).import_preset(path)
                print("import ->", {k: r.get(k) for k in ("ok", "preset", "error")})
                return True
        time.sleep(1.0)
    print("FAIL: no control port for pid", pid)
    return False


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out")
    ap.add_argument("--exe", default="synth", choices=["synth", "fx"])
    ap.add_argument("--tab", default="OSC")
    ap.add_argument("--ui", type=float, default=1.5)
    ap.add_argument("--preset")
    ap.add_argument("--name", help="save the live state under this preset name, "
                                   "so the bar shows a name instead of an empty box")
    ap.add_argument("--set", action="append", default=[], metavar="NAME=VALUE",
                    help="write a control after loading the preset (repeatable)")
    a = ap.parse_args()

    be_dpi_aware()

    exe = EXES[a.exe]
    if not os.path.exists(exe):
        print("FAIL: no exe at", exe)
        return 1

    env = dict(os.environ)
    env["ERRA_SYNTH_TAB"] = a.tab
    if a.exe == "fx":
        #  The FX build opens no control port unless asked; without it the ten
        #  pedals stay on whatever the last session left, which is all off.
        env["ERRA_FX_CONTROL_PORT"] = "1"
    env.pop("ERRA_SHUTDOWN_TRACE", None)

    #  Pointer out of the window: a tooltip is a label sitting on the controls.
    u32.SetCursorPos(2, 1590)

    proc = subprocess.Popen([exe], env=env,
                            creationflags=DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP,
                            close_fds=True)
    print("launched pid", proc.pid)

    try:
        hwnd, title = find_window(proc.pid)
        if not hwnd:
            print("FAIL: no window")
            return 1
        print("hwnd=%d title=%r" % (hwnd, title))

        if u32.IsIconic(hwnd):
            u32.ShowWindow(hwnd, 9)
            time.sleep(1.0)
        frame(hwnd)

        base_w, base_h = client_size(hwnd)
        dpi = u32.GetDpiForWindow(hwnd)
        desk = dpi / 96.0
        strip = int(round(TITLE_STRIP * desk))
        print("client %dx%d, dpi %d (%.0f%%), uiScale in force %.3f"
              % (base_w, base_h, dpi, desk * 100,
                 base_w / (K_WIDTH * desk)))

        #  The window keeps the editor's aspect ratio, so it moves whichever way
        #  it likes if the request is not already the right shape: asking for
        #  2385x1657 got 2446x1657, because the constrainer kept the height and
        #  widened the editor to its own 1060 : kHeight. So the height is derived
        #  from a measurement rather than assumed - kHeight is not a constant
        #  this script should be copying, and the top strip is 22 logical px of
        #  JUCE title bar that is inside the client rect.
        for attempt in range(4):
            got_w, got_h = client_size(hwnd)
            k_h = K_WIDTH * (got_h - strip) / got_w
            want_w = int(round(K_WIDTH * a.ui * desk))
            want_h = int(round(strip + k_h * a.ui * desk))
            if abs(got_w - want_w) <= 2 and abs(got_h - want_h) <= 2:
                break
            u32.SetWindowPos(hwnd, 0, 20, 6, want_w, want_h,
                             0x0004 | 0x0040)      # SWP_NOZORDER | SWP_SHOWWINDOW
            time.sleep(2.5)
        got_w, got_h = client_size(hwnd)
        print("client after resize %dx%d (asked %dx%d), kHeight %.1f -> uiScale %.3f"
              % (got_w, got_h, want_w, want_h, k_h, got_w / (K_WIDTH * desk)))

        if a.preset:
            load_preset(proc.pid, a.preset)
            time.sleep(2.0)

        if a.set:
            c = control_port(proc.pid)
            if c is None:
                print("FAIL: no control port to write", a.set)
                return 1
            for pair in a.set:
                name, _, value = pair.partition("=")
                r = c.call(cmd="set", name=name, value=float(value))
                print("set %s=%s -> ok=%s" % (name, value, r.get("ok")))
            time.sleep(1.5)

        if a.name:
            c = control_port(proc.pid)
            if c is None:
                print("FAIL: no control port to save the preset")
                return 1
            tmp = os.path.join(os.environ.get("TEMP", "."), a.name + ".errapreset")
            r = c.call(cmd="save", path=tmp, overwrite=True)
            print("save %s -> ok=%s, preset now %r" % (a.name, r.get("ok"), c.preset()))
            time.sleep(1.0)

        ok, size, img = shoot(hwnd, a.out, banner=(a.exe == "fx"))
        print("PrintWindow=%d  saved %s %s" % (ok, a.out, size))

        ex = img.convert("L").getextrema()
        if ex[0] == ex[1]:
            print("FAIL: flat image, nothing was painted")
            return 1
        return 0
    finally:
        u32.SetCursorPos(2, 1590)
        try:
            proc.terminate()
            proc.wait(timeout=10)
        except Exception:
            pass


if __name__ == "__main__":
    sys.exit(main())
