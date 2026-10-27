"""Grab our own plugin window as a bitmap, without disturbing the desktop.

PrintWindow(PW_RENDERFULLCONTENT) asks the window to render itself into a
device context. It works whether or not the window is in the foreground and
whether or not something is covering it, which is the whole point: the machine
usually has a DAW open on top, and the alternative - raise our window, then
grab the screen - both steals focus from whoever is working and silently
returns somebody else's pixels whenever the raise fails. It failed exactly that
way here: a grab of the "ErraSynth" window came back as a screenshot of FL
Studio hosting Vital.

The plain flag is not an option: for a JUCE window it returns an all-black
bitmap (measured luminance range 0..0), so PW_RENDERFULLCONTENT (2) is the only
one that produces anything.

Coordinates: the plugin reports positions in logical screen pixels, where
logical * scale = physical. The captured bitmap is the client area in physical
pixels with (0, 0) at the client's top-left corner, so a logical screen rect
lands in the bitmap at logical * scale - client origin.
"""
import ctypes
import time

try:
    ctypes.windll.shcore.SetProcessDpiAwareness(2)
except Exception:                                  # older Windows, or already set
    ctypes.windll.user32.SetProcessDPIAware()

user32 = ctypes.WinDLL("user32", use_last_error=True)
gdi32 = ctypes.WinDLL("gdi32", use_last_error=True)


class WindowNotFound(SystemExit, RuntimeError):
    """The window asked for is not there (yet).

    Inherits from both SystemExit and RuntimeError on purpose. Callers wait for
    the window in two different shapes - some catch SystemExit, some catch
    Exception - and a plain SystemExit (the original) is not an Exception, so
    the `except Exception` loops retried but the exception escaped on the very
    first try and killed the script instead. Deriving from both means either
    shape catches it, so no caller has to change.
    """

EDITOR_W = 1060.0                                   # osui::metrics::kWidth, logical

# The steps the editor may be drawn at - osui::kUiScales in UiSettings.h. Kept
# here as well rather than asked of the running app, because a probe needs the
# divisor before there is a window to ask.
#
# These must match the C++ table exactly, and 0.75 is the step that matters most
# in practice: it is the one the editor is most often left at on this machine,
# and a table without it does not fail loudly - it snaps 0.75 up to 1.0, after
# which `dpi_scale()` returns 1.128 for a display that is really at 1.5, and
# every coordinate derived from it is off by a quarter of its distance from the
# window's corner. That was the "DPI trap": the numbers looked like a plausible
# scale, so nothing anywhere reported an error.
UI_SCALE_STEPS = (0.75, 1.0, 1.25, 1.5, 2.0)


def ui_scale():
    """The step the editor is drawing itself at, from its own settings file.

    The client width is EDITOR_W times this *and* the display factor, so a probe
    that divides by EDITOR_W alone reads a scale 1.5x too large on a window at
    150% - and every coordinate derived from it then lands somewhere else, with
    no error anywhere. That is the same failure `scale_for` warns about,
    arriving by a different road.

    Read from the file rather than asked of the app: it is the file the app
    itself read on the way in, and a probe needs the answer before the window
    exists. Snapped to the table, and 1.0 on anything unexpected - a settings
    file that is missing, half-written or hand-edited must not become a wrong
    divisor silently.
    """
    try:
        import json
        import os
        path = os.path.join (os.environ.get ("APPDATA", ""), "ErraSynth", "settings.json")
        with open (path, "r", encoding="utf-8") as fh:
            raw = float (json.load (fh).get ("uiScale", 1.0))
    except Exception:
        return 1.0
    return min (UI_SCALE_STEPS, key=lambda c: abs (c - raw))



class RECT(ctypes.Structure):
    _fields_ = [("left", ctypes.c_long), ("top", ctypes.c_long),
                ("right", ctypes.c_long), ("bottom", ctypes.c_long)]


class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [("biSize", ctypes.c_uint32), ("biWidth", ctypes.c_long),
                ("biHeight", ctypes.c_long), ("biPlanes", ctypes.c_uint16),
                ("biBitCount", ctypes.c_uint16), ("biCompression", ctypes.c_uint32),
                ("biSizeImage", ctypes.c_uint32), ("biXPelsPerMeter", ctypes.c_long),
                ("biYPelsPerMeter", ctypes.c_long), ("biClrUsed", ctypes.c_uint32),
                ("biClrImportant", ctypes.c_uint32)]


def _titled(title):
    """Every top-level window with this exact title, as (hwnd, visible, iconic)."""
    WNDENUMPROC = ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)
    rows = []

    def visit(hwnd, _):
        n = user32.GetWindowTextLengthW(hwnd)
        if n:
            buf = ctypes.create_unicode_buffer(n + 1)
            user32.GetWindowTextW(hwnd, buf, n + 1)
            if buf.value == title:
                rows.append((hwnd, bool(user32.IsWindowVisible(hwnd)),
                             bool(user32.IsIconic(hwnd))))
        return True

    user32.EnumWindows(WNDENUMPROC(visit), None)
    return rows


def window(title="ErraSynth", pid=None):
    """The editor window.

    Not FindWindowW: that returns the first match in Z-order, and the process
    keeps several other top-level windows around - a 'JUCEWindow', the audio
    device pickers - plus, at least once, a second small window that also
    carried the title. Picking the largest of them is the difference between a
    photograph of the editor and a photograph of nothing.

    `pid` narrows it further, and is the only reliable answer when a DAW also
    has an ErraSynth loaded: that instance opens a window with the same title
    and the same size, so largest-by-area picks whichever enumeration reached
    first - which silently produced a photograph of FL Studio's window while
    the trace described ours.

    Raises WindowNotFound, which is both a SystemExit and a RuntimeError, so
    every caller's wait loop catches it whichever shape it is written in.
    """
    rows = _titled(title)
    if pid is not None:
        owner = ctypes.c_ulong()
        owned = []
        for row in rows:
            user32.GetWindowThreadProcessId(row[0], ctypes.byref(owner))
            if owner.value == pid:
                owned.append(row)
        rows = owned
    if not rows:
        raise WindowNotFound("no window titled %r%s"
                             % (title, "" if pid is None else " for pid %d" % pid))

    def area(row):
        rc = RECT()
        user32.GetClientRect(row[0], ctypes.byref(rc))
        return rc.right * rc.bottom

    return max(rows, key=area)[0]


# ShowWindow commands. SW_MINIMIZE is the one that matters for the lifetime
# test: minimising is what makes JUCE drop the editor, so it is the cheapest
# way to exercise a plugin's destruction path without closing the host.
SW_MINIMIZE = 6
SW_RESTORE = 9
SW_SHOWNOACTIVATE = 4


def restore(hwnd):
    """Un-minimise without stealing focus.

    SW_SHOWNOACTIVATE, not SW_RESTORE: the machine is usually in the middle of
    something else, and raising our window over it to take a picture is a rude
    way to ask. A minimised window has nothing to render and PrintWindow returns
    black for it, so this has to happen before capturing.
    """
    if user32.IsIconic(hwnd):
        user32.ShowWindow(hwnd, SW_SHOWNOACTIVATE)
        user32.SetWindowPos(hwnd, 0, 0, 0, 0, 0, 0x0013)    # NOSIZE|NOMOVE|NOZORDER|NOACTIVATE
        return True
    return False


def client_size(hwnd):
    rc = RECT()
    user32.GetClientRect(hwnd, ctypes.byref(rc))
    return rc.right, rc.bottom


def client_origin(hwnd):
    """Top-left of the client area, in physical desktop pixels."""
    class POINT(ctypes.Structure):
        _fields_ = [("x", ctypes.c_long), ("y", ctypes.c_long)]

    pt = POINT(0, 0)
    user32.ClientToScreen(hwnd, ctypes.byref(pt))
    return pt.x, pt.y


def dpi_scale(hwnd=None):
    """Logical -> physical. The divisor carries the editor's own size step too:
    the window is EDITOR_W times that as well, so it is not a display factor on
    its own - see ui_scale()."""
    w, _ = client_size(hwnd or window())
    return w / (EDITOR_W * ui_scale())


def scale_for(hwnd):
    """The logical->physical factor, as `client width / EDITOR_W`.

    It is NOT the system DPI scale and it is not read from the frame: it is a
    ratio taken from the live client width, which means **it is only meaningful
    once the window has stopped being built**.  Read too early it returns
    whatever fraction the frame happened to have, and every coordinate derived
    from it lands somewhere else with no error anywhere - measured, twice:
    192/1060 = 0.1811, from a probe that accepted `client_size > 100` as "laid
    out", after which twelve clicks in a row all aimed at nothing.

    So: call `settled_scale()` rather than this, unless you have already
    established the width is final.  The height is deliberately not used - the
    standalone draws its own title strip inside the client area, so the height
    moves while the width does not.
    """
    return dpi_scale(hwnd)


# The scale the divisor carries, kept so the wait loop below does not re-read
# the settings file ten times a second for an answer that cannot change under
# it: a probe that wants to step the scale restarts the app to do it.
_SETTLED_UI_SCALE = None


def settled_scale(hwnd, deadline=60.0, quiet=1.0):
    """`scale_for()` once the client width has held still for `quiet` seconds.

    Returns the scale, or None if the width never settled - which the caller
    must treat as a failure.  Falling back to an unsettled scale is how a probe
    ends up measuring a window that was never the window.
    """
    global _SETTLED_UI_SCALE
    _SETTLED_UI_SCALE = ui_scale()
    divisor = EDITOR_W * _SETTLED_UI_SCALE

    end = time.time() + deadline
    prev, since = None, None
    while time.time() < end:
        w, h = client_size(hwnd)
        if w <= 0:
            # A window that exists but has not been laid out yet is 0 x 0 - and
            # 0 is perfectly stable, so without this the loop calls it settled
            # about a second after the window is created and returns a scale of
            # 0.0, after which every coordinate derived from it is nothing. The
            # wait is on the window being a window, not on it holding still.
            prev, since = None, None
            time.sleep(0.1)
            continue
        if w == prev:
            if since is not None and time.time() - since >= quiet:
                return w / divisor
        else:
            prev, since = w, time.time()
        time.sleep(0.1)
    return None


def capture(hwnd=None):
    """The client area as a PIL RGB image, in physical pixels."""
    from PIL import Image

    hwnd = hwnd or window()
    restore(hwnd)
    w, h = client_size(hwnd)

    hdc = user32.GetDC(hwnd)
    mdc = gdi32.CreateCompatibleDC(hdc)
    bmp = gdi32.CreateCompatibleBitmap(hdc, w, h)
    gdi32.SelectObject(mdc, bmp)

    if not user32.PrintWindow(hwnd, mdc, 2):
        raise SystemExit("PrintWindow failed for hwnd %d" % hwnd)

    bi = BITMAPINFOHEADER()
    bi.biSize = ctypes.sizeof(bi)
    bi.biWidth = w
    bi.biHeight = -h                     # negative: rows top-down
    bi.biPlanes = 1
    bi.biBitCount = 32
    buf = ctypes.create_string_buffer(w * h * 4)
    gdi32.GetDIBits(mdc, bmp, 0, h, buf, ctypes.byref(bi), 0)

    img = Image.frombuffer("RGBA", (w, h), buf, "raw", "BGRA", 0, 1).convert("RGB")

    gdi32.DeleteObject(bmp)
    gdi32.DeleteDC(mdc)
    user32.ReleaseDC(hwnd, hdc)
    return img


def rect_in_client(hwnd, logical_rect, pad=0):
    """A logical screen rect (as the plugin reports it) -> bitmap crop box."""
    s = scale_for(hwnd)
    ox, oy = client_origin(hwnd)
    x, y, w, h = logical_rect
    return (int(x * s - ox) - pad, int(y * s - oy) - pad,
            int((x + w) * s - ox) + pad, int((y + h) * s - oy) + pad)


def grab_screen_rect(x, y, w, h):
    """A rectangle of the desktop, in physical pixels.

    For windows that cannot be photographed with PrintWindow: a JUCE popup menu
    is a layered window and comes back black, and it is the one thing a test of
    a menu most needs to see. This reads the screen itself, so whatever is on top
    is what lands in the image - which for a menu that is up is the menu.
    """
    from PIL import Image

    hdc = user32.GetDC(0)                    # the screen's DC
    mdc = gdi32.CreateCompatibleDC(hdc)
    bmp = gdi32.CreateCompatibleBitmap(hdc, w, h)
    gdi32.SelectObject(mdc, bmp)
    gdi32.BitBlt(mdc, 0, 0, w, h, hdc, x, y, 0x00CC0020)   # SRCCOPY

    bi = BITMAPINFOHEADER()
    bi.biSize = ctypes.sizeof(bi)
    bi.biWidth = w
    bi.biHeight = -h
    bi.biPlanes = 1
    bi.biBitCount = 32
    buf = ctypes.create_string_buffer(w * h * 4)
    gdi32.GetDIBits(mdc, bmp, 0, h, buf, ctypes.byref(bi), 0)

    img = Image.frombuffer("RGBA", (w, h), buf, "raw", "BGRA", 0, 1).convert("RGB")

    gdi32.DeleteObject(bmp)
    gdi32.DeleteDC(mdc)
    user32.ReleaseDC(0, hdc)
    return img
