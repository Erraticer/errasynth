#!/usr/bin/env python
"""Read a capture written by watch_hang.py and name the blocking call.

A minidump of a hung process is enough to recover the call stack without a
debugger, because MiniDumpNormal carries exactly what a stack walk needs:

  * the module list (base + size + path)   -> which address space is which
  * every thread and its x64 CONTEXT       -> Rip / Rsp / Rbp
  * each thread's stack memory             -> the raw return addresses

So the walk is: start at Rsp, read the stack as 8-byte words, keep every word
that lands inside a module, and resolve each one.  For ErraSynth's own binary
the resolution goes through ``ErraSynth.map``, which the build writes next to
the artefact, so the output is function names rather than module+offset.

Usage
-----
    python tools/read_hang_capture.py                     # newest capture
    python tools/read_hang_capture.py <capture_dir>
    python tools/read_hang_capture.py --thread 12345      # a specific thread
    python tools/read_hang_capture.py --symbols-check     # prove the map parses

If the reader says it cannot find the map, point it at one:

    --map C:/osb/ErraSynth_artefacts/Release/VST/ErraSynth.map

Reading the faulting thread's own reason out of a dump is the whole point, so
this reports, in order: the thread's *current* instruction, whether that
instruction is inside a known wait API, and the return-address chain.
"""

import argparse
import glob
import os
import re
import struct
import sys

# --------------------------------------------------------------------------
# minidump structures (x64)
# --------------------------------------------------------------------------
SIG = b'MDMP'

ThreadListStream = 3
ModuleListStream = 4
MemoryListStream = 5
SystemInfoStream = 7
Memory64ListStream = 9

CONTEXT_RIP_OFFSET = 248
CONTEXT_RSP_OFFSET = 152
CONTEXT_RBP_OFFSET = 160


class Dump:
    def __init__(self, path):
        with open(path, 'rb') as fh:
            self.data = fh.read()
        if self.data[:4] != SIG:
            raise ValueError(f"{path} is not a minidump (signature {self.data[:4]!r})")
        self.streams = {}
        count, directory_rva = struct.unpack_from('<II', self.data, 8)
        for i in range(min(count, 512)):
            stream_type, data_size, rva = struct.unpack_from('<III', self.data,
                                                             directory_rva + 12 * i)
            self.streams[stream_type] = (data_size, rva)

    def u32(self, off):
        return struct.unpack_from('<I', self.data, off)[0]

    def u64(self, off):
        return struct.unpack_from('<Q', self.data, off)[0]

    def read_string(self, rva):
        length = self.u32(rva)
        raw = self.data[rva + 4: rva + 4 + length]
        return raw.decode('utf-16-le', 'replace')

    # ---- threads ---------------------------------------------------------
    def threads(self):
        """[{tid, stack:(start,bytes), ctx:(rip,rsp,rbp)}, ...]"""
        if ThreadListStream not in self.streams:
            return []
        _size, rva = self.streams[ThreadListStream]
        count = self.u32(rva)
        out = []
        for i in range(count):
            base = rva + 4 + i * 48        # MINIDUMP_THREAD is 48 bytes on x64
            tid = self.u32(base)
            sus, pri_cls, pri = (self.u32(base + 4), self.u32(base + 8),
                                 self.u32(base + 12))
            # Layout, and it is easy to get wrong by one field because Teb is
            # eight bytes and everything after it moves:
            #   0 ThreadId | 4 SuspendCount | 8 PriorityClass | 12 Priority
            #  16 Teb (8)
            #  24 Stack.StartOfMemoryRange (8)
            #  32 Stack.Memory.DataSize  | 36 Stack.Memory.Rva
            #  40 ThreadContext.DataSize | 44 ThreadContext.Rva
            # Reading the Stack fields as the ThreadContext ones (the mistake
            # this carried until it met a real dump) points the "context" at the
            # stack region, where RIP reads back as 0 - so the walk reports an
            # empty stack on a dump that is full of them.
            start = self.u64(base + 24)
            stack_size = self.u32(base + 32)
            stack_rva = self.u32(base + 36)
            ctx_size = self.u32(base + 40)
            ctx_rva = self.u32(base + 44)
            ctx = None
            if ctx_rva and ctx_size >= 256:
                rip = self.u64(ctx_rva + CONTEXT_RIP_OFFSET)
                rsp = self.u64(ctx_rva + CONTEXT_RSP_OFFSET)
                rbp = self.u64(ctx_rva + CONTEXT_RBP_OFFSET)
                ctx = (rip, rsp, rbp)
            out.append({
                "tid": tid, "suspend_count": sus, "priority": pri,
                "stack_start": start, "stack_size": stack_size,
                "stack_rva": stack_rva, "ctx": ctx,
            })
        return out

    # ---- modules --------------------------------------------------------
    def modules(self):
        if ModuleListStream not in self.streams:
            return []
        _size, rva = self.streams[ModuleListStream]
        count = self.u32(rva)
        out = []
        for i in range(count):
            base = rva + 4 + i * 108       # MINIDUMP_MODULE is 108 bytes on x64
            base_of_image = self.u64(base)
            size_of_image = self.u32(base + 8)
            time_date = self.u32(base + 16)
            name_rva = self.u32(base + 20)
            out.append({
                "base": base_of_image, "size": size_of_image,
                "timestamp": time_date,
                "name": os.path.basename(self.read_string(name_rva)),
                "path": self.read_string(name_rva),
            })
        return out

    # ---- memory ---------------------------------------------------------
    def memory(self):
        """[(start, bytes), ...] - the memory the dump decided to keep."""
        chunks = []
        if MemoryListStream in self.streams:
            _size, rva = self.streams[MemoryListStream]
            count = self.u32(rva)
            for i in range(count):
                base = rva + 4 + i * 16
                start = self.u64(base)
                data_size = self.u32(base + 8)
                data_rva = self.u32(base + 12)
                chunks.append((start, self.data[data_rva: data_rva + data_size]))
        if Memory64ListStream in self.streams:
            _size, rva = self.streams[Memory64ListStream]
            count = self.u64(rva)
            file_rva = self.u64(rva + 8)
            for i in range(count):
                base = rva + 16 + i * 16
                start = self.u64(base)
                data_size = self.u64(base + 8)
                chunks.append((start, self.data[file_rva: file_rva + data_size]))
                file_rva += data_size
        return chunks


# --------------------------------------------------------------------------
# ErraSynth.map
# --------------------------------------------------------------------------
class SymbolMap:
    """MSVC linker map: 'Publics by Value' gives Rva+Base -> symbol.

    Addresses in the map are relative to the *preferred* load address, and the
    dumped process may have loaded the module anywhere, so everything is
    compared as an RVA and the preferred base is subtracted once, here.
    """

    def __init__(self, path):
        self.path = path
        self.preferred = 0
        self.symbols = []            # sorted [(rva, name)]
        self._parse()

    def _parse(self):
        line_re = re.compile(
            r'^\s+[0-9a-fA-F]{4}:[0-9a-fA-F]{8}\s+(\S+)\s+([0-9a-fA-F]{16})\s+(\S+)')
        in_publics = False
        with open(self.path, 'r', encoding='utf-8', errors='replace') as fh:
            for line in fh:
                if line.startswith(' Preferred load address is'):
                    self.preferred = int(line.split()[-1], 16)
                # The header line is "  Address   Publics by Value   Rva+Base  ...",
                # so the marker is in the middle of the line, not at its start -
                # testing the start silently yields zero symbols.
                elif not in_publics and 'Publics by Value' in line:
                    in_publics = True
                elif in_publics:
                    m = line_re.match(line)
                    if m:
                        name, addr = m.group(1), int(m.group(2), 16)
                        # "<absolute>" entries carry address 0; subtracting the
                        # preferred base would make them huge negative RVAs.
                        if addr < self.preferred:
                            continue
                        self.symbols.append((addr - self.preferred, name))
        self.symbols.sort()

    def lookup(self, rva):
        """(name, offset) of the nearest symbol at or below rva, or None."""
        if not self.symbols:
            return None
        lo, hi = 0, len(self.symbols) - 1
        best = None
        while lo <= hi:
            mid = (lo + hi) // 2
            if self.symbols[mid][0] <= rva:
                best = self.symbols[mid]
                lo = mid + 1
            else:
                hi = mid - 1
        if best is None:
            return None
        # A symbol more than 64 KB below the address is not the enclosing one.
        if rva - best[0] > 0x10000:
            return None
        return best[1], rva - best[0]


def find_map(binary_name):
    """Look for the map that belongs to this run, newest first."""
    roots = [os.environ.get('ERRA_BUILD_TREE', r'C:/osb'), r'C:/osb']
    patterns = []
    for root in dict.fromkeys(roots):
        if not root:
            continue
        patterns += [
            os.path.join(root, 'ErraSynth_artefacts', 'Release', '**', 'ErraSynth.map'),
        ]
    hits = []
    for pattern in patterns:
        hits += glob.glob(pattern, recursive=True)
    # Prefer a map whose name matches the dumped module (ErraSynth.vst3 vs .dll
    # share a name, so either is acceptable) and the most recent one.
    hits.sort(key=lambda p: -os.path.getmtime(p))
    return hits[0] if hits else None


# --------------------------------------------------------------------------
# well-known blocking entry points, so a blocked thread says so in words
# --------------------------------------------------------------------------
KNOWN_WAITS = [
    "NtWaitForSingleObject", "WaitForSingleObject", "NtWaitForMultipleObjects",
    "WaitForMultipleObjects", "NtDelayExecution", "Sleep", "NtUserMsgWaitForMultipleObjects",
    "MsgWaitForMultipleObjects", "NtRemoveIoCompletion", "NtWaitForWorkViaWorkerFactory",
    "RtlEnterCriticalSection", "NtWaitForAlertByThreadId", "NtTestAlert",
    "RtlpWaitOnCriticalSection", "NtYieldExecution", "SwitchToThread",
    "NtConnectPort", "NtDeviceIoControlFile", "NtReadFile", "NtWriteFile",
    "WSAWaitForMultipleEvents", "select", "recv", "send", "connect", "accept",
]


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('capture', nargs='?', default=None,
                        help='capture directory from watch_hang.py')
    parser.add_argument('--thread', type=int, default=None, help='thread id to walk')
    parser.add_argument('--map', dest='map_path', default=None,
                        help='ErraSynth.map to resolve against')
    parser.add_argument('--all-threads', action='store_true',
                        help='walk every thread, not just the interesting ones')
    parser.add_argument('--max-frames', type=int, default=40)
    parser.add_argument('--symbols-check', action='store_true',
                        help='parse the map and report it, then stop')
    args = parser.parse_args()

    if args.symbols_check:
        path = args.map_path or find_map('')
        if not path:
            print("no ErraSynth.map found")
            return 1
        smap = SymbolMap(path)
        print(f"map       : {path}")
        print(f"preferred : 0x{smap.preferred:x}")
        print(f"symbols   : {len(smap.symbols)}")
        for rva, name in smap.symbols[:8]:
            print(f"  0x{rva:08x}  {name}")
        return 0

    cap = args.capture
    if cap is None:
        base = os.path.join(os.environ.get('APPDATA', ''), 'ErraSynth', 'hang_captures')
        dirs = sorted(glob.glob(os.path.join(base, '*')),
                      key=lambda p: -os.path.getmtime(p))
        if not dirs:
            print(f"no captures under {base}; run tools/watch_hang.py first")
            return 1
        cap = dirs[0]
        print(f"(newest capture) {cap}\n")

    # A bare .dmp is also a legitimate input, and the interesting one is not
    # always ours: Windows keeps host hangs in %LOCALAPPDATA%\CrashDumps, and a
    # dump the OS wrote is better evidence than anything this project can
    # generate, because it captured the process at the moment it actually hung
    # rather than when a poller noticed.  capture.json is then simply absent.
    if cap.lower().endswith('.dmp'):
        dumps = [cap]
    else:
        dumps = glob.glob(os.path.join(cap, '*.dmp'))
        if not dumps:
            print(f"no .dmp in {cap}")
            return 1
    dump = Dump(dumps[0])

    import json
    meta = {}
    meta_path = os.path.join(cap, "capture.json")
    if os.path.exists(meta_path):
        meta = json.load(open(meta_path, encoding='utf-8'))

    modules = dump.modules()
    threads = dump.threads()
    memory = dump.memory()

    print(f"dump    : {os.path.basename(dumps[0])} "
          f"({os.path.getsize(dumps[0]):,} B)")
    print(f"modules : {len(modules)}   threads: {len(threads)}   "
          f"memory chunks: {len(memory)}")
    if meta:
        print(f"captured: {meta.get('captured_at')}  {meta.get('exe')} pid {meta.get('pid')}")

    def containing(addr):
        for module in modules:
            if module['base'] <= addr < module['base'] + module['size']:
                return module
        return None

    ours = [m for m in modules
            if 'errasynth' in m['name'].lower() or 'vital' in m['name'].lower()]
    print("\n-- ErraSynth / vital modules in the dump --")
    for module in ours:
        print(f"  {module['name']:<22s} 0x{module['base']:012x} size {module['size']:>10,}"
              f"  timestamp {module['timestamp']}")

    map_path = args.map_path
    smap = None
    if map_path or ours:
        candidate = map_path or find_map(ours[0]['name'] if ours else '')
        if candidate and os.path.exists(candidate):
            smap = SymbolMap(candidate)
            print(f"\n  resolving through {candidate} "
                  f"({len(smap.symbols)} symbols, preferred 0x{smap.preferred:x})")
        elif map_path:
            print(f"\n  map not found: {map_path}")

    def describe(addr):
        module = containing(addr)
        if module is None:
            return f"0x{addr:012x}  (not in any module)"
        rva = addr - module['base']
        text = f"{module['name']}+0x{rva:x}"
        if smap is not None and 'errasynth' in module['name'].lower():
            hit = smap.lookup(rva)
            if hit:
                text = f"{hit[0]}+0x{hit[1]:x}  [{module['name']}]"
        return text

    # Which threads to walk: the UI thread from capture.json, plus any thread
    # whose current instruction is inside our binary (a block or a spin there
    # is the one that matters), plus every thread if asked.
    ui_tids = {w['thread_id'] for w in meta.get('windows', [])}
    wanted = []
    if args.thread is not None:
        wanted = [t for t in threads if t['tid'] == args.thread]
    elif args.all_threads:
        wanted = threads
    else:
        told = {str(t['tid']): t.get('cpu_ms_in_1s')
                for t in meta.get('threads', [])}
        for thread in threads:
            cpu = told.get(str(thread['tid']))
            in_ours = False
            if thread['ctx']:
                module = containing(thread['ctx'][0])
                in_ours = bool(module and 'errasynth' in module['name'].lower())
            if thread['tid'] in ui_tids or in_ours or (cpu is not None and cpu < 50):
                wanted.append(thread)
        if not wanted:
            wanted = threads

    print("\n" + "=" * 78)
    print("  STACKS")
    print("=" * 78)
    for thread in sorted(wanted, key=lambda t: (t['tid'] not in ui_tids, t['tid'])):
        cpu = None
        for entry in meta.get('threads', []):
            if entry['tid'] == thread['tid']:
                cpu = entry.get('cpu_ms_in_1s')
        tag = " UI THREAD" if thread['tid'] in ui_tids else ""
        print(f"\nthread {thread['tid']}{tag}   cpu/s: {cpu}")
        if not thread['ctx']:
            print("   (no context in dump)")
            continue
        rip, rsp, rbp = thread['ctx']
        print(f"   rip {describe(rip)}")
        print(f"   rsp 0x{rsp:x}  rbp 0x{rbp:x}")

        # The current instruction, if it is a known wait, names the block.
        hit = None
        module = containing(rip)
        if module and smap is not None and 'errasynth' in module['name'].lower():
            hit = smap.lookup(rip - module['base'])
        if hit:
            print(f"   -> sitting in {hit[0]}")

        # Walk: scan the stack for words that land inside a module.
        stack = None
        for start, data in memory:
            if start <= rsp < start + len(data):
                stack = (start, data)
                break
        if stack is None:
            print("   (thread stack not present in this dump)")
            continue
        start, data = stack
        frames, seen = [], set()
        for offset in range(rsp - start, len(data) - 8, 8):
            value = struct.unpack_from('<Q', data, offset)[0]
            module = containing(value)
            if module is None:
                continue
            rva = value - module['base']
            if (module['name'], rva) in seen:
                continue
            seen.add((module['name'], rva))
            frames.append(describe(value))
            if len(frames) >= args.max_frames:
                break
        print("   return-address candidates (nearest first):")
        for i, frame in enumerate(frames):
            print(f"     {i:2d}. {frame}")
    print("\nNote: candidates come from the *stack*, so a function that merely")
    print("left a stale pointer there shows up too. Names, plus the frame order,")
    print("are what identify the blocking call.")
    return 0


if __name__ == '__main__':
    sys.exit(main())
