#!/usr/bin/env python
"""Watch a host process and capture the moment it stops responding.

Why this file exists
--------------------
FL Studio hangs when the plugin is removed from a rack.  Windows does record
THAT it happened - Application event 1002, ``HangType=Cross-thread`` - but it
never records WHERE.  Measured on this machine (2026-10-07):

  * the WER hang signature is byte-identical for every AppHang_FL64 report ever
    archived, back to 10-04 and including hangs that predate the current code,
    so the signature is a generic "this window stopped pumping" bucket and
    cannot localise anything;
  * no hang dump is kept (AppHang archives hold only ``Report.wer``, and
    ``WER\\Temp`` holds no ``.dmp``);
  * the internal metadata files are ACL-blocked.

So the only way to name the blocking call is to catch the process *while it is
still hung* and ask Windows directly.  That is what this script does, and it
asks for four independent things, because any one of them can be the one that
pays off:

  1. ``GetThreadWaitChain`` on the hung window's thread - which thread it is
     waiting on, the kind of object, and for a critical section, its owner.
  2. ``GetThreadDescription`` for every thread - JUCE names its threads, so
     ``errasynth-ai`` / ``ErraSynth control`` identify themselves.
  3. **CPU time per thread, sampled twice** - this separates the two shapes that
     look identical from outside: a *blocked* thread burns no CPU, a *spinning*
     one burns a core.  (vital has two unbounded ``while (active_audio_data_)``
     spins that a block would not look like at all.)
  4. A minidump - so the stack can be walked afterwards against
     ``ErraSynth.map`` with ``read_hang_capture.py``.

Usage
-----
    python tools/watch_hang.py                     # watch FL64.exe
    python tools/watch_hang.py --exe ErraSynth.exe
    python tools/watch_hang.py --pid 1234
    python tools/watch_hang.py --self-test         # prove the pipeline works

Captures land in ``%APPDATA%\\ErraSynth\\hang_captures\\<stamp>\\``.  The
watchdog keeps running after a capture, so a second hang is captured too; press
Ctrl-C when done.
"""

import argparse
import ctypes
import ctypes.wintypes as wintypes
import json
import os
import subprocess
import sys
import time

k32 = ctypes.WinDLL('kernel32', use_last_error=True)
u32 = ctypes.WinDLL('user32', use_last_error=True)
adv = ctypes.WinDLL('advapi32', use_last_error=True)
dbg = ctypes.WinDLL('dbghelp')

TH32CS_SNAPPROCESS = 0x2
TH32CS_SNAPTHREAD = 0x4
TH32CS_SNAPMODULE = 0x8
TH32CS_SNAPMODULE32 = 0x10

PROCESS_QUERY_INFORMATION = 0x0400
PROCESS_VM_READ = 0x0010
THREAD_QUERY_LIMITED_INFORMATION = 0x0800

SMTO_ABORTIFHUNG = 0x0002
WM_NULL = 0x0000

# MiniDumpNormal already carries the thread list and each thread's stack, which
# is exactly what a stack walk needs; ThreadInfo adds the thread start address
# and times; HandleData is deliberately left out - it inflates the file and
# nothing here needs handles.
MiniDumpNormal = 0x00000000
MiniDumpWithThreadInfo = 0x00001000
MINIDUMP_KIND = MiniDumpNormal | MiniDumpWithThreadInfo


# --------------------------------------------------------------------------
# process / thread / window snapshots
# --------------------------------------------------------------------------
class PROCESSENTRY32(ctypes.Structure):
    _fields_ = [("dwSize", wintypes.DWORD), ("cntUsage", wintypes.DWORD),
                ("th32ProcessID", wintypes.DWORD),
                ("th32DefaultHeapID", ctypes.POINTER(ctypes.c_ulong)),
                ("th32ModuleID", wintypes.DWORD), ("cntThreads", wintypes.DWORD),
                ("th32ParentProcessID", wintypes.DWORD),
                ("pcPriClassBase", ctypes.c_long), ("dwFlags", wintypes.DWORD),
                ("szExeFile", ctypes.c_char * 260)]


class THREADENTRY32(ctypes.Structure):
    _fields_ = [("dwSize", wintypes.DWORD), ("cntUsage", wintypes.DWORD),
                ("th32ThreadID", wintypes.DWORD),
                ("th32OwnerProcessID", wintypes.DWORD),
                ("tpBasePri", ctypes.c_long), ("tpDeltaPri", ctypes.c_long),
                ("dwFlags", wintypes.DWORD)]


class MODULEENTRY32(ctypes.Structure):
    _fields_ = [("dwSize", wintypes.DWORD), ("th32ModuleID", wintypes.DWORD),
                ("th32ProcessID", wintypes.DWORD),
                ("GlblcntUsage", wintypes.DWORD), ("ProccntUsage", wintypes.DWORD),
                ("modBaseAddr", ctypes.POINTER(ctypes.c_byte)),
                ("modBaseSize", wintypes.DWORD), ("hModule", wintypes.HMODULE),
                ("szModule", ctypes.c_char * 256), ("szExePath", ctypes.c_char * 260)]


class FILETIME(ctypes.Structure):
    _fields_ = [("dwLowDateTime", wintypes.DWORD), ("dwHighDateTime", wintypes.DWORD)]


def _decode(raw):
    return raw.decode('mbcs', 'replace')


def list_processes():
    """[(exe_name, pid, thread_count), ...] - pure Python, no tasklist."""
    snap = k32.CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)
    out = []
    if not snap:
        return out
    try:
        entry = PROCESSENTRY32()
        entry.dwSize = ctypes.sizeof(entry)
        if k32.Process32First(snap, ctypes.byref(entry)):
            while True:
                out.append((_decode(entry.szExeFile), entry.th32ProcessID,
                            entry.cntThreads))
                if not k32.Process32Next(snap, ctypes.byref(entry)):
                    break
    finally:
        k32.CloseHandle(snap)
    return out


def find_pid(exe_name):
    want = exe_name.lower()
    for name, pid, _ in list_processes():
        if name.lower() == want:
            return pid
    return None


def list_threads(pid):
    snap = k32.CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0)
    out = []
    if not snap:
        return out
    try:
        entry = THREADENTRY32()
        entry.dwSize = ctypes.sizeof(entry)
        if k32.Thread32First(snap, ctypes.byref(entry)):
            while True:
                if entry.th32OwnerProcessID == pid:
                    out.append(entry.th32ThreadID)
                if not k32.Thread32Next(snap, ctypes.byref(entry)):
                    break
    finally:
        k32.CloseHandle(snap)
    return out


def list_modules(pid):
    """[(name, base, size, path), ...] - the address map a stack walk needs."""
    snap = k32.CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid)
    out = []
    if not snap:
        return out
    try:
        entry = MODULEENTRY32()
        entry.dwSize = ctypes.sizeof(entry)
        if k32.Module32First(snap, ctypes.byref(entry)):
            while True:
                base = ctypes.cast(entry.modBaseAddr, ctypes.c_void_p).value or 0
                out.append((_decode(entry.szModule), base, entry.modBaseSize,
                            _decode(entry.szExePath)))
                if not k32.Module32Next(snap, ctypes.byref(entry)):
                    break
    finally:
        k32.CloseHandle(snap)
    return out


WNDENUMPROC = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)


def top_level_windows(pid):
    """[(hwnd, title, class, owning_thread_id), ...] visible top-level windows."""
    found = []

    def callback(hwnd, _):
        owner = wintypes.DWORD()
        u32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value == pid and u32.IsWindowVisible(hwnd):
            title = ctypes.create_unicode_buffer(512)
            u32.GetWindowTextW(hwnd, title, 512)
            if title.value:
                klass = ctypes.create_unicode_buffer(256)
                u32.GetClassNameW(hwnd, klass, 256)
                tid = u32.GetWindowThreadProcessId(hwnd, None)
                found.append((hwnd, title.value, klass.value, tid))
        return True

    u32.EnumWindows(WNDENUMPROC(callback), 0)
    return found


def window_responds(hwnd, timeout_ms=400):
    """True if the window's thread answered WM_NULL inside the timeout.

    SMTO_ABORTIFHUNG is deliberately NOT set: Windows caches "this one is
    hung" and would answer instantly, which would make the very first poll
    after a freeze look like a confirmation instead of a measurement.
    """
    result = ctypes.c_ulonglong(0)
    r = u32.SendMessageTimeoutW(hwnd, WM_NULL, 0, 0, 0, timeout_ms,
                                ctypes.byref(result))
    return bool(r)


# --------------------------------------------------------------------------
# thread detail: names, CPU time, wait chain
# --------------------------------------------------------------------------
def thread_name(tid):
    h = k32.OpenThread(THREAD_QUERY_LIMITED_INFORMATION, False, tid)
    if not h:
        return None
    try:
        buf = ctypes.c_wchar_p()
        hr = k32.GetThreadDescription(h, ctypes.byref(buf))
        if hr & 0x80000000:
            return None
        return buf.value
    finally:
        k32.CloseHandle(h)


def thread_cpu_ms(tid):
    h = k32.OpenThread(THREAD_QUERY_LIMITED_INFORMATION, False, tid)
    if not h:
        return None
    try:
        created, exited, kernel, user = (FILETIME(), FILETIME(), FILETIME(), FILETIME())
        if not k32.GetThreadTimes(h, ctypes.byref(created), ctypes.byref(exited),
                                  ctypes.byref(kernel), ctypes.byref(user)):
            return None
        to_int = lambda ft: (ft.dwHighDateTime << 32) | ft.dwLowDateTime
        return (to_int(kernel) + to_int(user)) / 10_000.0   # 100ns units -> ms
    finally:
        k32.CloseHandle(h)


# --- Wait Chain Traversal -------------------------------------------------
# GetThreadWaitChain answers the exact question the event log leaves open:
# "Cross-thread" says the thread waits on another thread, but not which one.
_WCT_OBJNAME_LENGTH = 128
_WCT_MAX_NODE_COUNT = 64

_WCT_TYPES = {1: "CriticalSection", 2: "SendMessage", 3: "Mutex", 4: "Alpc",
              5: "Com", 6: "ThreadWait", 7: "ProcessWait", 8: "Thread",
              9: "ComActivation", 10: "Unknown", 11: "SocketIo", 12: "SmbIo"}
_WCT_STATUS = {1: "NoAccess", 2: "Running", 3: "Blocked", 4: "PidOnly",
               5: "PidOnlyRpcss", 6: "Owned", 7: "NotOwned", 8: "Abandoned",
               9: "Unknown", 10: "Error"}


# Declared flat, not nested: a nested class cannot refer to a sibling of the
# class being defined, and _Union needs both of them.
class _WCT_LOCK_OBJECT(ctypes.Structure):
    _fields_ = [("ObjectName", ctypes.c_wchar * _WCT_OBJNAME_LENGTH),
                ("Timeout", ctypes.c_longlong), ("Alertable", wintypes.BOOL)]


class _WCT_THREAD_OBJECT(ctypes.Structure):
    _fields_ = [("ProcessId", wintypes.DWORD), ("ThreadId", wintypes.DWORD),
                ("WaitTime", wintypes.DWORD), ("ContextSwitches", wintypes.DWORD)]


class _WCT_UNION(ctypes.Union):
    _fields_ = [("LockObject", _WCT_LOCK_OBJECT),
                ("ThreadObject", _WCT_THREAD_OBJECT)]


class _WAITCHAIN_NODE_INFO(ctypes.Structure):
    _anonymous_ = ("u",)
    _fields_ = [("ObjectType", ctypes.c_int),
                ("ObjectStatus", ctypes.c_int),
                ("u", _WCT_UNION)]


# Signatures declared explicitly.  HWCT is a 64-bit pointer; without restype
# ctypes truncates it to 32 bits and the session handle handed back to
# CloseThreadWaitChainSession is garbage - which is an access violation, not an
# exception, in the middle of a capture.
adv.OpenThreadWaitChainSession.argtypes = [wintypes.DWORD, ctypes.c_void_p]
adv.OpenThreadWaitChainSession.restype = ctypes.c_void_p
adv.CloseThreadWaitChainSession.argtypes = [ctypes.c_void_p]
adv.CloseThreadWaitChainSession.restype = None


def wait_chain(tid):
    """Walk the wait chain of one thread; returns a list of readable hops.

    WCT_OUT_OF_PROC_CS is required for the critical-section owner to be
    resolved, and it is the flag that turns "blocked on a lock" into "blocked
    on a lock *whose owner is thread N*" - which is the whole answer here.
    Needs SE_DEBUG_NAME when the thread is in another process; failure is
    reported rather than raised, because the minidump still stands on its own.
    """
    try:
        return _wait_chain_inner(tid)
    except Exception as exc:                          # noqa: BLE001
        # Never let the instrument take down the capture it is serving.
        return {"error": f"wait chain raised {exc!r}"}


def _wait_chain_inner(tid):
    hwct = adv.OpenThreadWaitChainSession(0, None)
    if not hwct:
        return {"error": f"OpenThreadWaitChainSession failed "
                         f"(err={ctypes.get_last_error()})"}
    try:
        nodes = (_WAITCHAIN_NODE_INFO * _WCT_MAX_NODE_COUNT)()
        count = wintypes.DWORD(_WCT_MAX_NODE_COUNT)
        is_cycle = wintypes.BOOL(False)
        adv.GetThreadWaitChain.argtypes = [
            ctypes.c_void_p, ctypes.c_void_p, wintypes.DWORD, wintypes.DWORD,
            ctypes.POINTER(wintypes.DWORD), ctypes.POINTER(_WAITCHAIN_NODE_INFO),
            ctypes.POINTER(wintypes.BOOL)]
        adv.GetThreadWaitChain.restype = wintypes.BOOL
        ok = adv.GetThreadWaitChain(hwct, None, 1, tid, ctypes.byref(count),
                                    nodes, ctypes.byref(is_cycle))
        if not ok:
            return {"error": f"GetThreadWaitChain failed (err={ctypes.get_last_error()})"}
        hops = []
        for i in range(count.value):
            node = nodes[i]
            hop = {"type": _WCT_TYPES.get(node.ObjectType, node.ObjectType),
                   "status": _WCT_STATUS.get(node.ObjectStatus, node.ObjectStatus)}
            if node.ObjectType in (1, 2, 3, 4, 5, 10, 11, 12):
                hop["object"] = node.LockObject.ObjectName
                hop["alertable"] = bool(node.LockObject.Alertable)
            else:
                hop["pid"] = node.ThreadObject.ProcessId
                hop["tid"] = node.ThreadObject.ThreadId
                hop["wait_ms"] = node.ThreadObject.WaitTime
            hops.append(hop)
        return {"cycle": bool(is_cycle.value), "hops": hops}
    finally:
        adv.CloseThreadWaitChainSession(hwct)


# --------------------------------------------------------------------------
# minidump
# --------------------------------------------------------------------------
def write_minidump(pid, path):
    """Write a minidump of pid to path.

    The file handle has to come from CreateFileW, not from a Python file
    object: ``fh.fileno()`` is a CRT descriptor, and MiniDumpWriteDump given
    one fails with ERROR_TIMEOUT (1460) - measured, and thoroughly misleading,
    because 1460 on a hung target reads exactly like "the process would not
    answer" rather than "you handed me the wrong kind of handle".
    """
    k32.CreateFileW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD,
                                ctypes.c_void_p, wintypes.DWORD, wintypes.DWORD,
                                wintypes.HANDLE]
    k32.CreateFileW.restype = wintypes.HANDLE
    dbg.MiniDumpWriteDump.argtypes = [wintypes.HANDLE, wintypes.DWORD, wintypes.HANDLE,
                                      ctypes.c_int, ctypes.c_void_p, ctypes.c_void_p,
                                      ctypes.c_void_p]
    dbg.MiniDumpWriteDump.restype = wintypes.BOOL

    handle = k32.OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, False, pid)
    if not handle:
        return f"OpenProcess failed (err={ctypes.get_last_error()})"
    GENERIC_WRITE, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL = 0x40000000, 2, 0x80
    file_handle = k32.CreateFileW(path, GENERIC_WRITE, 0, None, CREATE_ALWAYS,
                                  FILE_ATTRIBUTE_NORMAL, None)
    try:
        if file_handle == wintypes.HANDLE(-1).value or not file_handle:
            return f"CreateFileW failed (err={ctypes.get_last_error()})"
        ok = dbg.MiniDumpWriteDump(handle, pid, file_handle, MINIDUMP_KIND,
                                   None, None, None)
        if not ok:
            return f"MiniDumpWriteDump failed (err={ctypes.get_last_error()})"
        return None
    finally:
        if file_handle and file_handle != wintypes.HANDLE(-1).value:
            k32.CloseHandle(file_handle)
        k32.CloseHandle(handle)


# --------------------------------------------------------------------------
# the capture itself
# --------------------------------------------------------------------------
def capture(pid, exe_name, out_root, want_dump=True):
    stamp = time.strftime('%Y%m%d-%H%M%S')
    out_dir = os.path.join(out_root, f"{stamp}_{exe_name}_{pid}")
    os.makedirs(out_dir, exist_ok=True)

    windows = top_level_windows(pid)
    report = {
        "captured_at": time.strftime('%Y-%m-%d %H:%M:%S'),
        "exe": exe_name,
        "pid": pid,
        "windows": [{"hwnd": f"0x{h[0]:x}", "title": h[1], "class": h[2],
                     "thread_id": h[3]} for h in windows],
        "modules": [], "threads": [], "wait_chains": {}, "notes": [],
    }

    ui_threads = {h[3] for h in windows}

    report["modules"] = [
        {"name": n, "base": f"0x{b:x}", "size": s, "path": p}
        for n, b, s, p in list_modules(pid)
    ]

    #
    # CPU time is sampled twice, one second apart, on purpose: a thread parked
    # on a synchronisation object accrues none, a thread spinning in a
    # `while (...) yield()` loop burns a whole core.  The two look identical in
    # every other observable, so this is the measurement that tells them apart.
    #
    before = {t: thread_cpu_ms(t) for t in list_threads(pid)}
    time.sleep(1.0)
    after = {t: thread_cpu_ms(t) for t in list_threads(pid)}

    for tid in sorted(set(before) | set(after)):
        b, a = before.get(tid), after.get(tid)
        entry = {
            "tid": tid,
            "name": thread_name(tid),
            "cpu_ms_before": b,
            "cpu_ms_after": a,
            "cpu_ms_in_1s": (round(a - b, 1) if (a is not None and b is not None) else None),
            "is_ui_thread": tid in ui_threads,
        }
        report["threads"].append(entry)

    # The wait chain only matters for the threads that could be holding the
    # host's message loop hostage: the UI threads first, then any thread that
    # burned no CPU (i.e. is blocked rather than spinning).
    suspect = [t for t in ui_threads]
    suspect += [e["tid"] for e in report["threads"]
                if e["cpu_ms_in_1s"] is not None and e["cpu_ms_in_1s"] < 50
                and e["tid"] not in ui_threads]
    for tid in suspect:
        report["wait_chains"][str(tid)] = wait_chain(tid)

    report["responding"] = {f"0x{h[0]:x}": window_responds(h[0], 300) for h in windows}

    if want_dump:
        dump_path = os.path.join(out_dir, f"{exe_name}.{pid}.dmp")
        err = write_minidump(pid, dump_path)
        if err:
            report["notes"].append(f"dump: {err}")
        else:
            report["notes"].append(f"dump: {os.path.basename(dump_path)} "
                                   f"({os.path.getsize(dump_path):,} B)")

    with open(os.path.join(out_dir, "capture.json"), 'w', encoding='utf-8') as fh:
        json.dump(report, fh, indent=2, ensure_ascii=False)

    return out_dir, report


def print_capture(report):
    print("\n" + "=" * 78)
    print(f"  HANG CAPTURED  {report['captured_at']}   {report['exe']}  pid {report['pid']}")
    print("=" * 78)

    print("\n-- windows --")
    for win in report["windows"]:
        print(f"  {win['hwnd']}  thread {win['thread_id']}  [{win['class']}]  {win['title'][:60]}")
    print("  responds:", report["responding"])

    print("\n-- threads, sorted by CPU burned in the last second --")
    print(f"  {'tid':>7s} {'cpu/s':>9s} {'UI':>3s}  name")
    for entry in sorted(report["threads"],
                        key=lambda e: -(e["cpu_ms_in_1s"] or 0)):
        spin = ""
        if entry["cpu_ms_in_1s"] is not None:
            spin = "  <== SPINNING" if entry["cpu_ms_in_1s"] > 500 else ""
        print(f"  {entry['tid']:>7d} {str(entry['cpu_ms_in_1s']):>9s} "
              f"{'yes' if entry['is_ui_thread'] else '   ':>3s}  "
              f"{entry['name'] or '(unnamed)'}{spin}")

    print("\n-- wait chains (what each thread is waiting ON) --")
    for tid, chain in report["wait_chains"].items():
        name = next((e["name"] for e in report["threads"] if str(e["tid"]) == tid), None)
        print(f"  thread {tid} {('(' + name + ')') if name else ''}:")
        if "error" in chain:
            print(f"      {chain['error']}")
            continue
        for i, hop in enumerate(chain["hops"]):
            detail = hop.get("object") or ""
            if "tid" in hop:
                detail += f" -> thread {hop['tid']} (pid {hop['pid']})"
                if hop.get("wait_ms"):
                    detail += f" waited {hop['wait_ms']} ms"
            print(f"      {i}. {hop['type']:<18s} {hop['status']:<10s} {detail}")
        if chain.get("cycle"):
            print("      ** CYCLE DETECTED **")

    print("\n-- modules of interest --")
    for mod in report["modules"]:
        if any(k in mod["name"].lower() for k in ("errasynth", "vital", "fl64")):
            print(f"  {mod['name']:<24s} {mod['base']}  size {mod['size']:>10,}  {mod['path']}")

    for note in report["notes"]:
        print(f"\n  note: {note}")


# --------------------------------------------------------------------------
# self test: prove the pipeline on a process we hang on purpose
# --------------------------------------------------------------------------
SELF_TEST_CHILD = r'''
import ctypes, ctypes.wintypes as wt, time, sys
k32 = ctypes.WinDLL("kernel32"); u32 = ctypes.WinDLL("user32")

WNDPROC = ctypes.WINFUNCTYPE(ctypes.c_longlong, wt.HWND, ctypes.c_uint, ctypes.c_ulonglong, ctypes.c_longlong)
def wndproc(h, m, wp, lp):
    return u32.DefWindowProcW(h, m, wp, lp)

class WNDCLASSEXW(ctypes.Structure):
    _fields_ = [("cbSize", wt.UINT), ("style", wt.UINT), ("lpfnWndProc", WNDPROC),
                ("cbClsExtra", ctypes.c_int), ("cbWndExtra", ctypes.c_int),
                ("hInstance", wt.HINSTANCE), ("hIcon", wt.HICON), ("hCursor", wt.HANDLE),
                ("hbrBackground", wt.HBRUSH), ("lpszMenuName", wt.LPCWSTR),
                ("lpszClassName", wt.LPCWSTR), ("hIconSm", wt.HICON)]

kc = WNDCLASSEXW()
kc.cbSize = ctypes.sizeof(kc)
kc.lpfnWndProc = WNDPROC(wndproc)
kc.hInstance = k32.GetModuleHandleW(None)
kc.lpszClassName = "ErraHangSelfTest"
# Declared explicitly: without argtypes ctypes guesses, and a 64-bit HMODULE
# passed as a plain int overflows the 32-bit slot it guessed.
u32.CreateWindowExW.argtypes = [wt.DWORD, wt.LPCWSTR, wt.LPCWSTR, wt.DWORD,
                                ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int,
                                wt.HWND, wt.HMENU, wt.HINSTANCE, ctypes.c_void_p]
u32.CreateWindowExW.restype = wt.HWND
u32.ShowWindow.argtypes = [wt.HWND, ctypes.c_int]
u32.RegisterClassExW.argtypes = [ctypes.c_void_p]
u32.RegisterClassExW.restype = wt.ATOM
u32.DefWindowProcW.argtypes = [wt.HWND, wt.UINT, ctypes.c_ulonglong, ctypes.c_longlong]
u32.DefWindowProcW.restype = ctypes.c_longlong
u32.RegisterClassExW(ctypes.byref(kc))
hwnd = u32.CreateWindowExW(0, "ErraHangSelfTest", "HANG SELF TEST", 0x00CF0000,
                           80, 80, 420, 200, None, None, kc.hInstance, None)
u32.ShowWindow(hwnd, 5)
sys.stdout.write("READY\n"); sys.stdout.flush()
# Pump briefly so the window is fully created, then stop pumping forever -
# which is exactly what "not responding" means.
end = time.time() + 1.5
msg = wt.MSG()
while time.time() < end:
    while u32.PeekMessageW(ctypes.byref(msg), None, 0, 0, 1):
        u32.TranslateMessage(ctypes.byref(msg)); u32.DispatchMessageW(ctypes.byref(msg))
    time.sleep(0.01)
time.sleep(120)
'''


def self_test(out_root):
    print("[self-test] spawning a window that stops pumping, on purpose ...")
    child = subprocess.Popen([sys.executable, "-c", SELF_TEST_CHILD],
                             stdout=subprocess.PIPE, text=True)
    try:
        line = child.stdout.readline().strip()
        if line != "READY":
            print(f"[self-test] child did not become ready (said {line!r})")
            return 1
        # Let it stop pumping, then poll exactly like the real loop does.
        time.sleep(2.5)
        pid = child.pid
        windows = top_level_windows(pid)
        print(f"[self-test] child pid {pid}, windows: "
              f"{[(hex(h[0]), h[1], h[3]) for h in windows]}")
        if not windows:
            print("[self-test] FAIL: no window found for the child")
            return 1
        hwnd, _title, _klass, ui_tid = windows[0]
        print(f"[self-test] WM_NULL to the window: "
              f"{'RESPONDS (fail)' if window_responds(hwnd) else 'NO RESPONSE (correct)'}")
        print(f"[self-test] wait chain of thread {ui_tid}: {wait_chain(ui_tid)}")
        out_dir, report = capture(pid, "hangselftest", out_root)
        print_capture(report)
        print(f"\n[self-test] capture written to {out_dir}")
        return 0
    finally:
        child.kill()


# --------------------------------------------------------------------------
def default_out_root():
    base = os.environ.get('APPDATA') or os.path.expanduser('~')
    return os.path.join(base, "ErraSynth", "hang_captures")


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--exe', default='FL64.exe',
                        help='process to watch (default FL64.exe)')
    parser.add_argument('--pid', type=int, default=None,
                        help='watch this pid instead of resolving --exe')
    parser.add_argument('--out', default=None, help='capture root directory')
    parser.add_argument('--poll', type=float, default=0.4,
                        help='seconds between polls (default 0.4)')
    parser.add_argument('--confirm', type=int, default=2,
                        help='consecutive failed polls before a capture (default 2)')
    parser.add_argument('--no-dump', action='store_true',
                        help='skip the minidump (wait chain + CPU only)')
    parser.add_argument('--self-test', action='store_true',
                        help='hang a window we create ourselves and capture it')
    args = parser.parse_args()

    out_root = args.out or default_out_root()

    if args.self_test:
        return self_test(out_root)

    print(f"watching for {args.exe}{'' if args.pid is None else f' (pid {args.pid})'}")
    print(f"captures -> {out_root}")
    print("start FL Studio, remove the plugin from the rack, and leave the host "
          "hung.\nCtrl-C when done.\n")

    pid = args.pid
    strikes = 0
    captures = 0
    try:
        while True:
            if pid is None:
                pid = find_pid(args.exe)
                if pid is None:
                    time.sleep(1.0)
                    continue

            windows = top_level_windows(pid)
            if not windows:
                if args.pid is None and find_pid(args.exe) is None:
                    pid = None       # host exited; go back to waiting for it
                strikes = 0
                time.sleep(args.poll)
                continue

            alive = [w for w in windows if window_responds(w[0], 400)]
            if alive:
                strike_note = ""
                if strikes:
                    strike_note = f"  (recovered after {strikes} strike(s))"
                print(f"  {time.strftime('%H:%M:%S')}  {len(windows)} window(s), "
                      f"{len(alive)} responding{strike_note}")
                strikes = 0
                time.sleep(args.poll)
                continue

            strikes += 1
            print(f"  {time.strftime('%H:%M:%S')}  no window responding "
                  f"(strike {strikes}/{args.confirm})")
            if strikes < args.confirm:
                time.sleep(args.poll)
                continue

            print("\n  *** HUNG - capturing now, before anything kills the process ***")
            try:
                out_dir, report = capture(pid, args.exe, out_root,
                                          want_dump=not args.no_dump)
                print_capture(report)
                print(f"\n  capture -> {out_dir}")
                captures += 1
            except Exception as exc:                       # noqa: BLE001
                print(f"  capture failed: {exc!r}")
            strikes = 0
            # The process is usually killed right after; wait for a new one.
            if args.pid is None:
                pid = None
            time.sleep(2.0)
    except KeyboardInterrupt:
        print(f"\nstopped. {captures} capture(s) written under {out_root}")
    return 0


if __name__ == '__main__':
    sys.exit(main())
