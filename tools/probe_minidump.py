"""Probe a minidump's stream directory + identify which ErraSynth build it holds.

Written because the FL64 hangs Windows keeps under %LOCALAPPDATA%\\CrashDumps are
better evidence than anything this project can generate - the OS captured the
process when it actually hung - but they are not all the same kind of dump, and
`read_hang_capture.py` assumes the watch_hang.py shape.  This prints what is
really in the file before trusting any stack walk.

Also prints the PE TimeDateStamp of a DLL beside it, because "which build hung"
is a question the dump answers (ErraSynth.dll's own header) and the answer has
to be compared against something on disk.
"""

import os
import struct
import sys

STREAMS = {
    3: "ThreadList", 6: "Exception", 7: "SystemInfo", 9: "Memory64List",
    15: "MemoryList", 16: "MemoryInfoList", 17: "ThreadInfoList",
    18: "HandleData", 19: "UnloadedModuleList", 4: "ModuleList",
    5: "MemoryList(32)", 8: "ThreadExList", 10: "CommentA",
    11: "CommentW", 12: "HandleData(?)", 13: "FunctionTable",
    14: "UnloadedModuleList", 1: "Reserved", 2: "Reserved",
}


def probe_dump(path):
    with open(path, "rb") as f:
        head = f.read(32)
        sig, version, nstreams, dir_rva = struct.unpack_from("<IIII", head, 0)
        if sig != 0x504D444D:      # 'MDMP'
            return {"error": "not a minidump (sig=0x%08x)" % sig, "path": path}

        tds = struct.unpack_from("<I", head, 20)[0]
        flags = struct.unpack_from("<Q", head, 24)[0]

        streams = []
        for i in range(nstreams):
            f.seek(dir_rva + i * 12)
            stype, size, rva = struct.unpack("<III", f.read(12))
            streams.append({"type": stype,
                            "name": STREAMS.get(stype, "?"),
                            "size": size, "rva": rva})

        # ThreadList: ULONG32 NumberOfThreads, then 48-byte MINIDUMP_THREAD each
        nthreads = None
        threads = []
        tl = next((s for s in streams if s["type"] == 3), None)
        if tl and tl["size"] >= 4:
            f.seek(tl["rva"])
            nthreads = struct.unpack("<I", f.read(4))[0]
            for i in range(min(nthreads, 64)):
                raw = f.read(48)
                if len(raw) < 48:
                    break
                tid, susp, pri_c, pri = struct.unpack_from("<IIII", raw, 0)
                stack_rva, stack_size = struct.unpack_from("<II", raw, 32)
                ctx_rva, ctx_size = struct.unpack_from("<II", raw, 40)
                threads.append({"tid": tid, "stack_size": stack_size,
                                "ctx_size": ctx_size, "stack_rva": stack_rva})

        # ModuleList: ULONG32 count, then 108-byte MINIDUMP_MODULE each.
        # The name is the 4th field, as (size, rva) into a UTF-16 blob.
        mods = []
        ml = next((s for s in streams if s["type"] == 4), None)
        if ml:
            f.seek(ml["rva"])
            n = struct.unpack("<I", f.read(4))[0]
            for i in range(n):
                raw = f.read(108)
                if len(raw) < 108:
                    break
                base, size, checksum, tstamp = struct.unpack_from("<QII I", raw, 0)
                name_rva, name_size = struct.unpack_from("<II", raw, 24)
                mods.append({"base": base, "size": size, "tstamp": tstamp,
                             "name_rva": name_rva, "name_size": name_size})

            for m in mods:
                f.seek(m["name_rva"])
                blob = f.read(m["name_size"])
                try:
                    m["name"] = blob.decode("utf-16-le", "replace").rstrip("\x00")
                except Exception:
                    m["name"] = "?"

    return {"path": path, "size": os.path.getsize(path), "tds": tds, "flags": flags,
            "streams": streams, "nthreads": nthreads, "threads": threads, "mods": mods}


def pe_timestamp(path):
    """PE TimeDateStamp of a file, so a dump's DLL can be matched to a build."""
    try:
        with open(path, "rb") as f:
            if f.read(2) != b"MZ":
                return None
            f.seek(0x3C)
            e_lfanew = struct.unpack("<I", f.read(4))[0]
            f.seek(e_lfanew)
            if f.read(4) != b"PE\x00\x00":
                return None
            f.seek(e_lfanew + 8)
            return struct.unpack("<I", f.read(4))[0]
    except OSError:
        return None


def main():
    import datetime

    for path in sys.argv[1:]:
        if path.lower().endswith(".dll") or path.lower().endswith(".exe"):
            ts = pe_timestamp(path)
            when = datetime.datetime.utcfromtimestamp(ts).isoformat() if ts else "?"
            print("%-58s PE TimeDateStamp %s  (%s)" % (os.path.basename(path), ts, when))
            continue

        r = probe_dump(path)
        print("=" * 78)
        print(r["path"])
        if "error" in r:
            print("  ", r["error"])
            continue
        print("  size %s B   versions %s   flags 0x%x"
              % (f"{r['size']:,}", r["tds"], r["flags"]))
        print("  threads: %s" % r["nthreads"])
        for t in r["threads"][:40]:
            print("     tid %-8d stack=%8d B   context=%6d B"
                  % (t["tid"], t["stack_size"], t["ctx_size"]))
        print("  streams:")
        for s in r["streams"]:
            print("     %-20s type=%-3d size=%10d rva=%10d" % (s["name"], s["type"], s["size"], s["rva"]))
        print("  modules: %d" % len(r["mods"]))
        for m in r["mods"]:
            base = os.path.basename(m["name"]).lower()
            if "errasynth" in base or "vital" in base or "wasmtime" in base:
                when = datetime.datetime.utcfromtimestamp(m["tstamp"]).isoformat() \
                       if m["tstamp"] else "?"
                print("     %-28s base 0x%012x size %10d  tstamp %s (%s)"
                      % (m["name"], m["base"], m["size"], m["tstamp"], when))
    return 0


if __name__ == "__main__":
    sys.exit(main())
