"""Reject mixed/stale Windows staging trees before compiling either installer."""
import os
import sys
from pathlib import Path

FORBIDDEN = {"errasynth.dll", "errasynth fx.dll", "aeffect.h", "aeffectx.h", "vstfxstore.h"}
CRT = {"msvcp140.dll", "vcruntime140.dll", "vcruntime140_1.dll"}


def check(root):
    formats = [line.split(":", 1)[1].split()
               for line in (root / "VERSION.txt").read_text(encoding="utf-8-sig").splitlines()
               if line.startswith("formats:")]
    if formats != [["Standalone", "VST3"]]:
        raise ValueError("Expected a Standalone + VST3 payload")
    for folder, dirs, files in os.walk(root, onerror=fail):
        for name in dirs + files:
            path = Path(folder) / name
            key = name.casefold()
            if (key in FORBIDDEN | {"vst", "vst2"} or path.is_symlink()
                    or getattr(path.lstat(), "st_file_attributes", 0) & 0x400):
                raise ValueError(f"Unexpected legacy file, folder or link: {path}")
            if path.relative_to(root).parts[0].casefold() in ("standalone", "vst3"):
                if key.endswith(".dll") and key not in CRT | {"onnxruntime.dll"}:
                    raise ValueError(f"Unexpected plug-in runtime: {path}")
    for directory in [root / "Standalone", *root.glob("VST3/*.vst3/Contents/x86_64-win")]:
        for name in CRT:
            if not (directory / name).is_file():
                raise ValueError(f"Missing runtime: {directory / name}")
    print("PASS Standalone + VST3 payload")


def fail(error):
    raise error


if __name__ == "__main__":
    try:
        check(Path(sys.argv[1]))
    except (OSError, ValueError) as exc:
        sys.exit(str(exc))
