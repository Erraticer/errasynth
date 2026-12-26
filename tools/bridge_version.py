"""Generate PyInstaller version information using the checkout's CMake version."""
import re
from pathlib import Path


def write_version(root: Path, folder: Path) -> Path:
    text = (root / "CMakeLists.txt").read_text(encoding="utf-8")
    version, = re.findall(r"^project\(ErraSynth VERSION (\d+\.\d+\.\d+)\)$", text, re.M)
    parts = tuple(map(int, version.split("."))) + (0,)
    if max(parts) > 65535:
        raise ValueError("Version component out of range")
    fields = dict(CompanyName="Erraticer", FileDescription="ErraSynth Agent Bridge",
                  FileVersion=version, InternalName="ErraSynthBridge",
                  OriginalFilename="ErraSynthBridge.exe", ProductName="ErraSynth",
                  ProductVersion=version)
    strings = ", ".join(f"StringStruct({k!r}, {v!r})" for k, v in fields.items())
    output = folder / "bridge-version.txt"
    output.write_text(
        f"VSVersionInfo(ffi=FixedFileInfo(filevers={parts}, prodvers={parts}, "
        "mask=63, flags=0, OS=262148, fileType=1, subtype=0, date=(0,0)), "
        f"kids=[StringFileInfo([StringTable('040904B0', [{strings}])]), "
        "VarFileInfo([VarStruct('Translation', [1033, 1200])])])", encoding="utf-8")
    return output
