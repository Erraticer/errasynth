"""Offline release checks. All mutations are confined to temporary copies or mocks."""
import contextlib
import io
import shutil
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import check_release as release
import check_surface


class ReleaseTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        for name in ("CMakeLists.txt", "docs/product_facts.json", "docs/PRODUCT_BRIEF.md",
                     "latest.json", "site/facts.json", "site/version.json"):
            dest = self.root / name
            dest.parent.mkdir(exist_ok=True)
            shutil.copyfile(release.ROOT / name, dest)
        root = patch.object(release, "ROOT", self.root)
        root.start()
        self.addCleanup(root.stop)
        self.dev, self.site = release.check_facts()

    def change(self, name, old, new):
        text = release.read(name)
        self.assertIn(old, text)
        (self.root / name).write_text(text.replace(old, new), encoding="utf-8")

    def test_development_can_advance(self):
        new = self.dev.rsplit(".", 1)[0] + "." + str(int(self.dev.split(".")[-1]) + 1)
        for name, prefix in (("CMakeLists.txt", "project(ErraSynth VERSION "),
                             ("docs/product_facts.json", '"development_version": "'),
                             ("docs/PRODUCT_BRIEF.md", "当前开发版为 **v"),
                             ("docs/PRODUCT_BRIEF.md", "| 版本 | 开发版 **")):
            self.change(name, prefix + self.dev, prefix + new)
        self.assertEqual(release.check_facts(), (new, self.site))

    def test_stale_brief(self):
        self.change("docs/PRODUCT_BRIEF.md", "公开版为 **v" + self.site["version"], "公开版为 **v0.0.0")
        with self.assertRaisesRegex(ValueError, "PRODUCT_BRIEF.md public"):
            release.check_facts()

    def test_stale_product_json(self):
        self.change("docs/product_facts.json", self.dev, "0.0.0")
        with self.assertRaisesRegex(ValueError, "development_version"):
            release.check_facts()

    def test_stale_feed(self):
        self.change("site/version.json", self.site["version"], "0.0.0")
        with self.assertRaisesRegex(ValueError, "site/version.json version"):
            release.check_facts()

    def test_stale_build(self):
        header = self.root / "generated/erra_build_stamp.h"
        header.parent.mkdir()
        header.write_text(f'#define ERRA_VERSION "{self.dev}"\n#define ERRA_GIT_COMMIT "abcdef0"\n')
        with self.assertRaisesRegex(ValueError, "Reconfigure"):
            release.check_build(self.root, self.dev, "1234567")

    def test_dirty_binary_cannot_pass_as_clean(self):
        header = self.root / "generated/erra_build_stamp.h"
        header.parent.mkdir()
        header.write_text(f'#define ERRA_VERSION "{self.dev}"\n#define ERRA_GIT_COMMIT "abcdef0"\n'
                          '#define ERRA_GIT_DIRTY 1\n')
        with self.assertRaisesRegex(ValueError, "dirty flag"):
            release.check_build(self.root, self.dev, "abcdef0", False)
        with header.open("a", encoding="utf-8") as stamp:
            stamp.write("#define ERRA_HAS_FRAME_REUSE_SOURCE 1\n")
        with self.assertRaisesRegex(ValueError, "slot writes"):
            release.check_build(self.root, self.dev, "abcdef0", True)
        with header.open("a", encoding="utf-8") as stamp:
            stamp.write("#define ERRA_HAS_SLOT_WRITES_SOURCE 1\n")
        release.check_build(self.root, self.dev, "abcdef0", True)

    def test_old_external_oscillator_rejected_on_windows(self):
        header = self.root / "generated/erra_build_stamp.h"
        header.parent.mkdir()
        identity = (f'#define ERRA_VERSION "{self.dev}"\n#define ERRA_GIT_COMMIT "abcdef0"\n'
                    '#define ERRA_GIT_DIRTY 0\n')
        for marker in ("", "#define ERRA_HAS_FRAME_REUSE_SOURCE 0\n"):
            header.write_text(identity + "#define ERRA_HAS_SLOT_WRITES_SOURCE 1\n" + marker, encoding="utf-8")
            with patch.object(release.sys, "platform", "win32"), self.assertRaisesRegex(ValueError, "VITAL_SRC"):
                release.check_build(self.root, self.dev, "abcdef0", False)
            with patch.object(release.sys, "platform", "linux"):
                release.check_build(self.root, self.dev, "abcdef0", False)

    def test_package_identity_and_bridge(self):
        package = self.root / f"ErraSynth_v{self.dev}_abcdef0_2026-12-18"
        package.mkdir()
        stamp = package / "VERSION.txt"
        stamp.write_text(f"version: {self.dev}\ngit commit: 1234567\n")
        with self.assertRaisesRegex(ValueError, "identity mismatch"):
            release.check_package(package, self.dev)
        stamp.write_text(f"version: {self.dev}\ngit commit: abcdef0\n")
        (package / "SOURCE.md").write_text("source")
        with self.assertRaisesRegex(ValueError, "ErraSynthBridge.exe"):
            release.check_package(package, self.dev)
        self.assertEqual(release.check_package(package, self.dev, fx_only=True), "abcdef0")

    def test_missing_registrations(self):
        output = io.StringIO()
        with patch.dict(check_surface.COVERAGE), patch("sys.argv", ["check_surface.py"]), \
                contextlib.redirect_stdout(output):
            del check_surface.COVERAGE["performance"], check_surface.COVERAGE["setManyStrict"]
            self.assertEqual(check_surface.main(), 1)
        self.assertIn("performance", output.getvalue())
        self.assertIn("setManyStrict", output.getvalue())


if __name__ == "__main__":
    unittest.main()
