"""Offline release checks. All mutations are confined to temporary copies or mocks."""
import contextlib
import hashlib
import io
import json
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

    def test_modulekit_source_is_required_and_ordered(self):
        for sources in (self.site["source_assets"][:2], list(reversed(self.site["source_assets"]))):
            path = self.root / "site/facts.json"
            path.write_text(json.dumps({**self.site, "source_assets": sources}), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "source assets"):
                release.check_facts()

    def test_windows_sessions_and_formats(self):
        for field, value in (("formats", ["Standalone", "VST3", "VST2"]),
                             ("windows_sessions", {**self.site["windows_sessions"], "preview": 1})):
            path = self.root / "site/facts.json"
            path.write_text(json.dumps({**self.site, field: value}), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "Windows"):
                release.check_facts()

    def test_published_assets_and_manifest(self):
        installers = self.site["installer_override"]
        names = [installers[key]["name"] for key in ("synth", "fx")] + self.site["source_assets"]
        assets = []

        def add(name, content):
            (self.root / name).write_bytes(content)
            digest = hashlib.sha256(content).hexdigest()
            assets.append(dict(name=name, size=len(content), digest="sha256:" + digest, state="uploaded"))
            return digest

        rows = []
        for name in names:
            payload = name.encode()
            digest = add(name, payload)
            rows.append(f"{digest}  {name}\n")
            for key in ("synth", "fx"):
                if installers[key]["name"] == name:
                    installers[key].update(bytes=len(payload), sha256=digest)
        manifest = "".join(rows).encode()
        add("SHA256SUMS.txt", manifest)
        tag = self.site["release_tag"]
        published = dict(draft=False, prerelease=False, tag_name=tag, html_url=release.GITHUB + tag,
                         assets=assets)

        def check():
            feeds = [json.loads(release.read(f)) for f in ("site/version.json", "latest.json")]
            with patch.object(release, "fetch", side_effect=[published, *feeds]):
                release.check_published(self.site, self.root)

        check()
        kit = assets.pop(-2)
        with self.assertRaisesRegex(ValueError, "missing GitHub asset .*ModuleKit"):
            check()
        assets.insert(-1, kit)
        for lines in (rows[:-1], [*rows, rows[-1]]):
            assets.pop()
            add("SHA256SUMS.txt", "".join(lines).encode())
            with self.assertRaisesRegex(ValueError, "SHA256SUMS.txt entry for .*ModuleKit"):
                check()
        assets.pop()
        add("SHA256SUMS.txt", manifest)
        installers["synth"]["sha256"] = "0" * 64
        with self.assertRaisesRegex(ValueError, "installer digest mismatch"):
            check()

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
