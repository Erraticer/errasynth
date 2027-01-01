"""Offline tests for the Python Bridge payload. No live instance or user registration."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import pack_agent_bridge as packer


class PythonBridge(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix="Erra tool's 空 格 ")
        self.addCleanup(tmp.cleanup)
        self.dir = Path(tmp.name)
        self.dest = self.dir / "Example.app/Contents/Resources/AgentBridge"

    def bridge(self, *args, success=True):
        env = {k: os.environ[k] for k in ("SystemRoot", "WINDIR", "PATH") if k in os.environ}
        for k in ("HOME", "USERPROFILE", "APPDATA", "LOCALAPPDATA", "XDG_CONFIG_HOME", "TMP", "TEMP"):
            env[k] = str(self.dir)
        cmd = [sys.executable, "-I", "-B", "-X", "utf8", str(self.dest / "tools/errasynth_mcp.py")]
        cp = subprocess.run(cmd + list(args), cwd=self.dir, env=env, capture_output=True,
                            encoding="utf8", stdin=subprocess.DEVNULL, timeout=12)
        self.assertEqual(cp.returncode, 0 if success else 2, cp.stderr)
        self.assertNotIn("Traceback", cp.stderr)
        return cp.stdout

    def test_isolated_script_and_files(self):
        packer.pack(self.dest)
        self.assertRegex(json.loads(self.bridge("--version"))["bridgeVersion"], r"^\d+\.\d+\.\d+$")
        text = self.bridge("--help")
        self.assertIn("--session", text)
        self.assertNotIn("--skill", text)
        self.assertNotIn("--draft", text)
        self.assertFalse(json.loads(self.bridge("--skill", "status", success=False))["ok"])
        self.assertFalse((self.dir / ".codex").exists())
        packer.pack(self.dest, check=True)
        self.assertEqual({f.relative_to(self.dest).as_posix() for f in self.dest.rglob("*") if f.is_file()},
                         {"tools/errasynth_mcp.py", "tools/errasynth_client.py", "tools/agent_draft.py",
                          "tools/agent_feedback.py", "docs/AGENT_QUICKSTART_ZH.md"})

    def test_existing_contents_untouched(self):
        self.dest.mkdir(parents=True)
        marker = self.dest / "personal.txt"
        marker.write_bytes(b"stay")
        with self.assertRaises(FileExistsError):
            packer.pack(self.dest)
        self.assertEqual(list(self.dest.iterdir()), [marker])
        self.assertEqual(marker.read_bytes(), b"stay")

    def test_bad_inputs_leave_no_tree(self):
        root = self.dir / "source"
        for name in packer.FILES:
            p = root / name
            p.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(packer.ROOT / name, p)
        for name in packer.FILES:
            with self.subTest(missing=name):
                path = root / name
                path.unlink()
                with self.assertRaises(ValueError):
                    packer.pack(self.dest, root=root)
                self.assertFalse(self.dest.exists())
                shutil.copyfile(packer.ROOT / name, path)
        (root / "tools/agent_feedback.py").write_bytes(b"! broken\n")
        with self.assertRaises(SyntaxError):
            packer.pack(self.dest, root=root)
        self.assertFalse(self.dest.exists())
        (root / "docs/AGENT_QUICKSTART_ZH.md").write_bytes(b"")
        (root / "tools/agent_feedback.py").write_bytes(b"pass\n")
        with self.assertRaises(ValueError):
            packer.pack(self.dest, root=root)
        self.assertFalse(self.dest.exists())

    def test_no_partial_on_failed_write(self):
        with patch.object(Path, "write_bytes", side_effect=OSError("write refused")):
            with self.assertRaises(OSError):
                packer.pack(self.dest)
        self.assertFalse(self.dest.exists())
        self.assertEqual(list(self.dest.parent.iterdir()), [])

    def test_different_missing_and_extra(self):
        packer.pack(self.dest)
        path = self.dest / "tools/agent_draft.py"
        original = path.read_bytes()
        path.write_bytes(b"# wrong version\n")
        with self.assertRaises(ValueError):
            packer.pack(self.dest, check=True)
        path.unlink()
        with self.assertRaises(ValueError):
            packer.pack(self.dest, check=True)
        path.write_bytes(original)
        (self.dest / "tools/extra").mkdir()
        with self.assertRaises(ValueError):
            packer.pack(self.dest, check=True)

    def test_layout_and_link_refusal(self):
        with self.assertRaises(ValueError):
            packer.pack(self.dir / "Wrong")
        # Exercise link refusal even on machines without permission to create symlinks.
        with patch.object(packer, "link", side_effect=lambda p: p.name == "Resources"):
            with self.assertRaises(ValueError):
                packer.pack(self.dest)
        self.assertFalse(self.dest.exists())


if __name__ == "__main__":
    unittest.main()
