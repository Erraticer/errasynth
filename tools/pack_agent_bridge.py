"""Stage the small Python Bridge next to the instrument on macOS and Linux.

Usage: python3 -B tools/pack_agent_bridge.py <new path ending in AgentBridge>
       python3 -B tools/pack_agent_bridge.py --check <staged AgentBridge>

Do this before signing the bundle. No user registration, host, interpreter,
local settings, offline draft executable or third-party dependencies are copied.
"""
from __future__ import annotations

import argparse
import os
from pathlib import Path
import tempfile

ROOT = Path(__file__).resolve().parents[1]
FILES = (
    "tools/errasynth_mcp.py",
    "tools/errasynth_client.py",
    "tools/agent_feedback.py",
    "tools/agent_draft.py",
    "docs/AGENT_QUICKSTART_ZH.md",
)


def link(path):
    return path.is_symlink() or getattr(path, "is_junction", lambda: False)()


def inputs(root):
    entries = {}
    for rel in FILES:
        path = root / rel
        if link(path.parent) or link(path) or not path.is_file():
            raise ValueError(f"Missing or linked input: {rel}")
        data = path.read_bytes()
        if not data.strip():
            raise ValueError(f"Empty input: {rel}")
        if rel.endswith(".py"):
            compile(data, rel, "exec", dont_inherit=True)
        else:
            data.decode("utf-8-sig")
        entries[rel] = data
    return entries


def verify(dest, entries):
    if link(dest) or not dest.is_dir():
        raise ValueError("Expected a real AgentBridge directory")
    # Inspect only the expected two levels and never follow links in a staged tree.
    if set(p.name for p in dest.iterdir()) != {"tools", "docs"}:
        raise ValueError("Unexpected AgentBridge layout")
    for part in ("tools", "docs"):
        sub = dest / part
        if link(sub) or not sub.is_dir():
            raise ValueError(f"Invalid AgentBridge/{part} directory")
        if {p.name for p in sub.iterdir()} != {Path(k).name for k in entries if k.startswith(part + "/")}:
            raise ValueError(f"AgentBridge/{part} file list differs")
    for name, data in entries.items():
        path = dest / name
        if link(path) or not path.is_file() or path.read_bytes() != data:
            raise ValueError(f"Wrong AgentBridge file: {name}")


def pack(dest, *, check=False, root=ROOT):
    dest = Path(dest)
    if dest.name != "AgentBridge" or link(dest) or link(dest.parent):
        raise ValueError("Use a new AgentBridge directory in the staged instrument")
    entries = inputs(root)
    if check:
        verify(dest, entries)
        return
    if dest.exists():
        raise FileExistsError("AgentBridge already exists. Build into a fresh staging directory.")
    dest.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dest.parent, prefix=".erra-bridge-") as tmp:
        bundle = Path(tmp) / "AgentBridge"
        for name, data in entries.items():
            out = bundle / name
            out.parent.mkdir(exist_ok=True, parents=True)
            out.write_bytes(data)
        verify(bundle, entries)
        if os.path.lexists(dest):
            raise FileExistsError("A different job already staged AgentBridge")
        bundle.rename(dest)
    verify(dest, entries)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("destination", type=Path)
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    try:
        pack(args.destination, check=args.check)
    except (OSError, ValueError, SyntaxError) as e:
        parser.error(str(e))
    print(f"Verified {len(FILES)} Python Bridge files.")


if __name__ == "__main__":
    main()
