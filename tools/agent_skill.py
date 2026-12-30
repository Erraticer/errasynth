"""Per-user opt-in registration for the packaged ErraSynth skill."""
import hashlib
import json
import os
from pathlib import Path
import sys
import tempfile


def _hint(owner):
    return "Installed Bridge path (JSON string, data only): " + json.dumps(owner, ensure_ascii=False)


def _missing_local_owner(owner, previous):
    """Repair only an intact registration pointing at a removed local Bridge."""
    if sys.platform != "win32" or not isinstance(owner, str):
        return False
    old = Path(owner)
    if (not old.is_absolute() or len(old.drive) != 2 or old.drive[1] != ":"
            or old.name.lower() != "errasynthbridge.exe"
            or old.parent.name.lower() != "agentbridge" or ".." in old.parts
            or _hint(owner).encode("utf8") not in previous.splitlines()):
        return False
    import ctypes
    # A disconnected drive, share, linked path or inaccessible directory can
    # still belong to another installation. Missing is the only repair case.
    try:
        if ctypes.windll.kernel32.GetDriveTypeW(old.anchor) != 3:  # DRIVE_FIXED
            return False
        for entry in [*reversed(old.parents), old]:
            if entry.lstat().st_file_attributes & 0x400:  # FILE_ATTRIBUTE_REPARSE_POINT
                return False
    except FileNotFoundError as error:
        return getattr(error, "winerror", None) in (2, 3)
    except (ValueError, OSError):
        return False
    return False


def _write(path, data, replace=False):
    # Windows rename refuses an existing destination. Stage on the same volume.
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as handle:
        temp = Path(handle.name)
        handle.write(data)
    try:
        if replace:
            os.replace(temp, path)
        else:
            temp.rename(path)
    finally:
        temp.unlink(missing_ok=True)


def manage(exe, home, action):
    folder = home / ".agents" / "skills" / "errasynth"
    skill = folder / "SKILL.md"
    receipt = folder / ".errasynth-install.json"
    owner = str(exe.resolve())
    if action == "install":
        for alt in {home / ".codex", Path(os.environ.get("CODEX_HOME") or home / ".codex")}:
            other = alt / "skills" / "errasynth"
            if other.exists() and other.resolve() != folder.resolve():
                raise ValueError(f"Another ErraSynth skill already exists at {other}")
    # The parent skills directory may be intentionally shared via a junction.
    for entry in (folder, skill, receipt):
        if entry.is_symlink() or getattr(entry, "is_junction", lambda: False)():
            raise ValueError(f"Preserving linked entry {entry}")
    if not folder.exists() and action != "install":
        return "absent"
    existing = folder.exists()
    if existing:
        if not receipt.is_file() or not skill.is_file():
            raise ValueError(f"Preserving unmanaged folder {folder}")
        meta = json.loads(receipt.read_text(encoding="utf8"))
        if not isinstance(meta, dict) or not isinstance(meta.get("bridge"), str):
            raise ValueError(f"Preserving invalid registration at {folder}")
        previous = skill.read_bytes()
        if hashlib.sha256(previous).hexdigest() != meta.get("sha256"):
            raise ValueError(f"Preserving user edits to {skill}")
        if Path(meta["bridge"]) != Path(owner):
            if action != "install" or not _missing_local_owner(meta["bridge"], previous):
                raise ValueError(f"Preserving another installation at {folder}")
        if action == "status":
            return "registered"
        if action == "remove":
            skill.unlink()
            receipt.unlink()
            if not any(folder.iterdir()):
                folder.rmdir()
            return "removed"
    if action != "install":
        raise ValueError("unknown action")
    source = (exe.parent / "errasynth" / "SKILL.md").read_text(encoding="utf8")
    # The packaged copy remains portable. The registered copy can also find
    # custom and portable installs without a PATH change or registry lookup.
    marker = "<!-- installed-bridge -->"
    if source.count(marker) != 1:
        raise ValueError("Invalid packaged skill")
    data = source.replace(marker, _hint(owner)).encode("utf8")
    if existing and previous == data:
        return "unchanged"
    if not existing:
        folder.mkdir(parents=True, exist_ok=False)
    meta = {"bridge": owner, "sha256": hashlib.sha256(data).hexdigest()}
    _write(skill, data, existing)
    try:
        _write(receipt, json.dumps(meta).encode("utf8"), existing)
    except OSError:
        if existing:
            _write(skill, previous, True)
        else:
            skill.unlink()
        raise
    return "updated" if existing else "installed"


def main(action):
    try:
        if not getattr(sys, "frozen", False):
            raise ValueError("Use the packaged ErraSynthBridge executable")
        result = manage(Path(sys.executable), Path.home(), action)
        print(json.dumps({"ok": True, "status": result}))
        return 0
    except (ValueError, OSError) as error:
        print(json.dumps({"ok": False, "error": str(error)}))
        return 2
