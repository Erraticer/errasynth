"""Run with a packaged Bridge. All writes stay in disposable user profiles."""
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
