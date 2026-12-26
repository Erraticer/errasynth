"""Build the Windows stdio bridge with an isolated Python + PyInstaller."""
import argparse
from bridge_version import write_version
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def build(dest, worker=None):
    if sys.platform != "win32" or sys.maxsize <= 2**32:
        raise SystemExit("Use 64-bit Windows Python for the Agent Bridge")
    root = Path(__file__).resolve().parents[1]
    if dest.exists():
        raise SystemExit(f"Refusing to overwrite {dest}")
    with tempfile.TemporaryDirectory(prefix="erra-agent-") as tmp:
        stage = Path(tmp)
        subprocess.run([
            sys.executable, "-m", "PyInstaller", "--onedir", "--console", "--noupx",
            "--version-file", str(write_version(root, stage)),
            "--name", "ErraSynthBridge", "--log-level", "WARN",
            "--distpath", str(stage), "--workpath", str(stage / "work"),
            "--specpath", str(stage), "--icon", str(root / "resources/branding/ErraSynth.ico"),
            str(root / "tools/errasynth_mcp.py"),
        ], cwd=stage, check=True)
        bridge = stage / "ErraSynthBridge"
        for name in ("docs/AGENT_QUICKSTART_ZH.md", "errasynth/SKILL.md"):
            src = root / name if name.startswith("docs/") else root / "tools/skills" / name
            (bridge / name).parent.mkdir(exist_ok=True)
            shutil.copyfile(src, bridge / name)
        shutil.copyfile(root / "tools/monitor_errasynth.ps1", bridge / "monitor_errasynth.ps1")
        shutil.copyfile(Path(sys.base_prefix) / "LICENSE.txt", bridge / "Python-LICENSE.txt")
        if worker is not None:
            shutil.copyfile(worker, bridge / "ErraDraft.exe")
        shutil.copytree(bridge, dest)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("destination", type=Path)
    parser.add_argument("--draft-worker", type=Path, help="Include the experimental Windows ErraDraft build")
    args = parser.parse_args()
    build(args.destination.resolve(), args.draft_worker)
