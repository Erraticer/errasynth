"""Run with a packaged Bridge. All writes stay in disposable user profiles."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def test(exe, home):
    env = dict(os.environ, USERPROFILE=str(home), CODEX_HOME=str(home / ".codex"))
    folder = home / ".agents" / "skills" / "errasynth"
    path = folder / "SKILL.md"

    def skill(action, expected):
        r = subprocess.run([exe, "--skill", action], env=env, capture_output=True,
                           text=True, encoding="utf-8", timeout=15)
        data = json.loads(r.stdout)
        assert data["ok"] == bool(expected) and r.returncode == (0 if expected else 2), data
        if expected:
            assert data["status"] == expected, data

    skill("status", "absent")
    skill("install", "installed")
    skill("install", "unchanged")
    skill("status", "registered")
    original = path.read_bytes()
    assert json.dumps(str(exe), ensure_ascii=False) in original.decode("utf8")
    # A selected installer task may repair the old generated registration
    # when the Bridge moved. Never claim a live or unverified installation.
    receipt = folder / ".errasynth-install.json"
    other_exe = home / "FL Plugins" / "ErraSynth" / "ErraSynth" / "AgentBridge" / exe.name
    other_exe.parent.mkdir(parents=True)
    other_exe.write_bytes(b"fixture only")
    def register_other(owner, *, mismatch=False):
        previous = original.replace(json.dumps(str(exe), ensure_ascii=False).encode(),
                                    json.dumps(str(owner), ensure_ascii=False).encode())
        path.write_bytes(previous)
        rec = json.dumps(dict(bridge=str(other_exe if mismatch else owner),
                              sha256=hashlib.sha256(previous).hexdigest())).encode()
        receipt.write_bytes(rec)
        return previous, rec

    def preserved(expected, *actions):
        for action in actions:
            skill(action, None)
            assert (path.read_bytes(), receipt.read_bytes()) == expected

    previous = register_other(other_exe)
    preserved(previous, "status", "install", "remove")
    other_exe.unlink()
    preserved(previous, "status", "remove")
    preserved(register_other(other_exe.parent / "other.exe"), "install")
    preserved(register_other("relative/AgentBridge/ErraSynthBridge.exe"), "install")
    preserved(register_other(other_exe.with_name("unknown.exe"), mismatch=True), "install")
    previous = register_other(other_exe)
    path.write_bytes(previous[0] + b"\nlocal edits")
    preserved((path.read_bytes(), previous[1]), "install")
    register_other(other_exe)
    skill("install", "updated")
    assert path.read_bytes() == original
    skill("status", "registered")
    skill("install", "unchanged")
    print("PASS moved Bridge registration, surviving installations and user edits")
    path.write_bytes(original + b"\nlocal edit")
    for action in ("install", "remove"):
        skill(action, None)
        assert path.read_bytes() == original + b"\nlocal edit"
    path.write_bytes(original)
    (folder / "notes.txt").write_text("keep")
    skill("remove", "removed")
    assert not path.exists() and (folder / "notes.txt").is_file()
    path.write_text("independent skill")
    skill("install", None)
    skill("remove", None)
    assert path.read_text() == "independent skill"
    other = home / ".codex" / "skills" / "errasynth"
    other.mkdir(parents=True)
    folder.rename(home / "saved")
    skill("install", None)
    assert not folder.exists()
    print("PASS registration, repeat, local edits, removal, unmanaged files and legacy collision")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        test(Path(sys.argv[1]).resolve(), Path(tmp))
