"""Offline release checks. All mutations are confined to temporary copies or mocks."""
import contextlib
import copy
import hashlib
import io
import json
import shutil
import tempfile
import unittest
import urllib.error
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
                     "latest.json", "site/facts.json", "site/version.json",
                     "site/release-history.json", "site/windows-zip.json"):
            dest = self.root / name
            dest.parent.mkdir(exist_ok=True)
            shutil.copyfile(release.ROOT / name, dest)
        root = patch.object(release, "ROOT", self.root)
        root.start()
        self.addCleanup(root.stop)
        self.dev, self.site = release.check_facts()
        self.history = json.loads(release.read("site/release-history.json"))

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

    def fixture(self, version="0.4.28", zip_pair=True):
        """Synthetic bytes with the real archived names, no network or installed files."""
        tag = "v" + version
        row, = [r.copy() for r in self.history if r["tag"] == tag]
        site = copy.deepcopy(self.site)
        build = row["build"][:7]
        site.update(version=version, release_tag=tag)
        installers = site["installer_override"]
        installers.update(version=version, commit=build)
        groups = {"SHA256SUMS.txt": []}
        for item in row["files"]:
            name = item["name"]
            if name.startswith("SHA256SUMS"):
                continue
            if "_Windows_x64_" in name:
                if zip_pair:
                    groups.setdefault("SHA256SUMS-Windows-ZIP.txt", []).append(name)
            elif name.startswith("ErraSynth-Sessions-"):
                groups["SHA256SUMS-Sessions.txt"] = [name]
            else:
                groups["SHA256SUMS.txt"].append(name)
        if version == "0.4.27" and zip_pair:
            groups["SHA256SUMS-Windows-ZIP.txt"] = [
                f"{prefix}_Windows_x64_{tag}_{build}.zip" for prefix in ("ErraSynth", "ErraSynth_FX")]
        site["source_assets"] = groups["SHA256SUMS.txt"][2:]
        assets = {}
        row["files"] = []

        def add(name, data):
            (self.root / name).write_bytes(data)
            h = hashlib.sha256(data).hexdigest()
            pin = dict(name=name, bytes=len(data), sha256=h)
            row["files"].append(pin)
            if name.endswith(".exe"):
                installers["fx" if "_FX_" in name else "synth"] = pin.copy()
            assets[name] = dict(name=name, size=len(data), digest="sha256:" + h, state="uploaded",
                                browser_download_url=f"{site['repo_url']}/releases/download/{tag}/{name}")
            return f"{h}  {name}\n"

        for manifest, names in groups.items():
            add(manifest, "".join(add(n, n.encode()) for n in names).encode())
        published = dict(draft=False, prerelease=False, tag_name=tag, html_url=release.GITHUB + tag,
                         published_at=row["date"] + "T00:00:00Z", assets=list(assets.values()))
        if version == "0.4.27":
            row["files"] = row["files"][:6]
        (self.root / "site/release-history.json").write_text(json.dumps([row]), encoding="utf8")
        sums = "SHA256SUMS-Windows-ZIP.txt"
        if sums in groups:
            pin = dict(published, assets=[assets[n] for n in groups[sums] + [sums]],
                       checksum_text=release.read(sums))
            (self.root / "site/windows-zip.json").write_text(json.dumps(pin), encoding="utf8")
        return site, published, groups

    def test_previous_release_shapes(self):
        for version, pair, count in [("0.4.26", False, 6), ("0.4.27", False, 6),
                                     ("0.4.27", True, 9), ("0.4.28", True, 11)]:
            with self.subTest(version=version, pair=pair):
                site, obj, _ = self.fixture(version, pair)
                self.assertEqual(release.check_assets(site, obj, self.root), count)

    def test_published_and_offline_are_distinct(self):
        site, obj, groups = self.fixture()
        feeds = [json.loads(release.read(f)) for f in ("site/version.json", "latest.json")]
        replies = [io.BytesIO((self.root / m).read_bytes()) for m in groups]
        with contextlib.redirect_stdout(io.StringIO()), \
                patch.object(release, "fetch", side_effect=[obj, *feeds]), \
                patch("urllib.request.urlopen", side_effect=replies):
            release.check_published(site, None)
        feeds[1]["version"] = "0.0.0"
        with patch.object(release, "fetch", side_effect=[obj, *feeds]), self.assertRaises(ValueError):
            release.check_published(site, self.root)
        cached = self.root / "snapshot.json"
        cached.write_text(json.dumps(obj), encoding="utf8")
        forbidden = urllib.error.HTTPError(release.API, 403, "Forbidden", None, None)
        with patch("urllib.request.urlopen", side_effect=forbidden) as request:
            with self.assertRaises(urllib.error.HTTPError):
                release.check_published(site, self.root)
            with patch("sys.argv", ["check_release.py", "--snapshot", str(cached),
                                    "--downloads", str(self.root)]), patch("subprocess.run"), \
                    patch.object(release, "check_facts", return_value=(self.dev, site)), \
                    contextlib.redirect_stdout(io.StringIO()) as out:
                release.main()
            self.assertIn("offline snapshot", out.getvalue())
            self.assertEqual(request.call_count, 1)

    def test_each_group_rejects_wrong_assets(self):
        site, obj, groups = self.fixture()
        for manifest, names in groups.items():
            for name in names + [manifest]:
                asset = next(a for a in obj["assets"] if a["name"] == name)
                rest = [a for a in obj["assets"] if a is not asset]
                for fault in (None, "duplicate", {"state": "starter"}, {"size": 0},
                              {"digest": "sha256:" + "0" * 64}, {"browser_download_url": "old"}):
                    with self.subTest(name=name, fault=fault), self.assertRaises(ValueError):
                        tail = [] if fault is None else ([asset, asset] if fault == "duplicate"
                                                         else [dict(asset, **fault)])
                        release.check_assets(site, dict(obj, assets=rest + tail), self.root)
                path = self.root / name
                data = path.read_bytes()
                path.write_bytes(data + b"!")
                with self.subTest(corrupt=name), self.assertRaises(ValueError):
                    release.check_assets(site, obj, self.root)
                path.write_bytes(data)

    def test_exact_manifest_members(self):
        _, _, groups = self.fixture()
        for manifest, names in groups.items():
            rows = (self.root / manifest).read_bytes().splitlines(True)
            expected = {n: hashlib.sha256(n.encode()).hexdigest() for n in names}
            other = next(m for m in groups if m != manifest)
            for data in (b"".join(rows[1:]), b"".join(rows + rows[:1]),
                         (self.root / other).read_bytes(), b"".join(rows) + b"bad line",
                         b"0" * 64 + b"".join(rows)[64:]):
                with self.subTest(manifest=manifest, data=data[:8]), self.assertRaises(ValueError):
                    release.check_manifest(manifest, data, expected)

    def test_stale_zip_pin_and_modulekit(self):
        site, obj, _ = self.fixture()
        self.change("site/windows-zip.json", "0.4.28", "0.4.27")
        with self.assertRaises(ValueError):
            release.check_assets(site, obj, self.root)
        site, obj, _ = self.fixture()
        site["source_assets"][-1] = "ErraSynth-ModuleKit-Windows-source-0.4.28.zip"
        with self.assertRaises(ValueError):
            release.check_assets(site, obj, self.root)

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
