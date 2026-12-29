"""No network or real release ZIPs needed. Check the release binding and optional controls."""
import contextlib
import copy
import hashlib
import io
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import zipfile

import build
import deploy
import factory_media as media
import windows_zip as wz


class WindowsZipTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.path = Path(temp.name)
        self.facts = json.loads((wz.SITE / "facts.json").read_text(encoding="utf8"))
        self.facts["windows_sessions"]["total"] = 1
        self.tag = self.facts["release_tag"]
        self.commit = self.facts["installer_override"]["commit"]
        self.base = self.facts["repo_url"] + "/releases/"
        self.names = wz.names(self.facts)
        for key, product in (("synth", "ErraSynth"), ("fx", "ErraSynth FX")):
            top = product.replace(" ", "-") + "-" + self.facts["version"] + "/"
            with zipfile.ZipFile(self.path / self.names[key], "w") as archive:
                archive.writestr(top + "VERSION.txt", f"{product} {self.facts['version']} · Windows x64 ZIP\n"
                                 + "Revision " + self.commit.ljust(40, "0") + "\nStandalone + VST3")
                archive.writestr(top + "Standalone/ModuleKit/START_HERE.html", b"test")
                archive.writestr(top + f"Standalone/{product}.exe", b"test")
                archive.writestr(top + f"VST3/{product}.vst3/Contents/x86_64-win/{product}.vst3", b"test")
                if key == "synth":
                    for name in ("Sessions/AddSessions.exe", "Sessions/Presets/Test.errasynth",
                                 "Standalone/AgentBridge/README.txt"):
                        archive.writestr(top + name, b"test")
        assets = [self.asset(n) for n in self.names.values()]
        sums = "".join(a["digest"][7:] + "  " + a["name"] + "\n" for a in assets)
        (self.path / wz.SUMS).write_bytes(sums.encode())
        self.release = dict(tag_name=self.tag, html_url=self.base + "tag/" + self.tag,
                            published_at="2026-12-28T17:17:24Z", draft=False, prerelease=False,
                            assets=assets + [self.asset(wz.SUMS)])
        self.pin = wz.validated_pin(self.facts, self.release, self.path)
        self.empty = {"SYNTH_ZIP": "", "FX_ZIP": ""}

    def asset(self, filename):
        data = (self.path / filename).read_bytes()
        return dict(name=filename, size=len(data), state="uploaded",
                    digest="sha256:" + hashlib.sha256(data).hexdigest(),
                    browser_download_url=self.base + "download/" + self.tag + "/" + filename)

    def render(self, pin):
        (self.path / wz.PIN).write_text(json.dumps(pin), encoding="utf8")
        return wz.render(self.path, self.facts, build.human)

    def test_controls_use_verified_pair_and_separate_sums(self):
        html = self.render(self.pin)
        for k in wz.KINDS:
            panel = html[k.upper() + "_ZIP"]
            link = self.base + "download/" + self.tag + "/" + self.names[k]
            self.assertIn(f'href="{link}"', panel)
            self.assertIn(f'data-href-zh="{self.facts["download_mirrors"][0]}{link}"', panel)
            self.assertIn(self.asset(self.names[k])["digest"][7:], panel)
            self.assertIn(wz.SUMS, panel)
            self.assertNotIn("SHA256SUMS.txt", panel)
            self.assertLess(panel.index("未签名"), panel.index('class="zip-download"'))
            self.assertIn("免安装 ZIP", panel)
            self.assertNotIn("{{", panel)
        self.assertIn("Standalone\\ErraSynth.exe", html["SYNTH_ZIP"])
        self.assertIn("Sessions\\AddSessions.exe", html["SYNTH_ZIP"])
        self.assertIn("Standalone\\ErraSynth FX.exe", html["FX_ZIP"])
        self.assertNotIn("AddSessions", html["FX_ZIP"])
        self.assertIn("解压不会自动导入音色", html["SYNTH_ZIP"])
        self.assertIn("Extraction does not import presets", html["SYNTH_ZIP"])
        self.assertIn("VST3\\ErraSynth FX.vst3", html["FX_ZIP"])
        self.assertIn("VST3\\ErraSynth.vst3", html["SYNTH_ZIP"])

    def test_absent_or_unverified_unsafe_or_stale_pins_hide_both(self):
        self.assertEqual(wz.render(self.path, self.facts, build.human), self.empty)
        (self.path / wz.PIN).write_text("{", encoding="utf8")
        self.assertEqual(wz.render(self.path, self.facts, build.human), self.empty)
        for change in (dict(draft=True), dict(prerelease=True), dict(published_at=""),
                       dict(tag_name="v0.4.27-rc.1"), dict(html_url="https://example.com/fork"),
                       dict(checksum_text=""), dict(assets=[]), dict(assets=None)):
            with self.subTest(field=list(change)):
                self.assertEqual(self.render({**self.pin, **change}), self.empty)
        self.assertEqual(self.render(self.release), self.empty)
        self.facts["installer_override"]["commit"] = "deadbee"
        self.assertEqual(self.render(self.pin), self.empty)

    def test_missing_similar_duplicate_and_incomplete_assets_hide_both(self):
        for i in range(3):
            for change in (dict(name=self.pin["assets"][i]["name"] + ".bak"), dict(state="new"),
                           dict(size=0), dict(size=True), dict(digest="sha256:" + "b"*64),
                           dict(browser_download_url=self.base + "actions/runs/1")):
                with self.subTest(asset=i, field=list(change)):
                    pin = copy.deepcopy(self.pin)
                    pin["assets"][i].update(change)
                    self.assertEqual(self.render(pin), self.empty)
            pin = copy.deepcopy(self.pin)
            pin["assets"].append(pin["assets"][i])
            self.assertEqual(self.render(pin), self.empty)
            pin = copy.deepcopy(self.pin)
            del pin["assets"][i]
            self.assertEqual(self.render(pin), self.empty)

    def test_checked_in_downloads_match_the_gate(self):
        facts = json.loads((wz.SITE / "facts.json").read_text(encoding="utf8"))
        pair = wz.render(wz.SITE, facts, build.human)
        page = (wz.SITE / "index.html").read_text(encoding="utf8")
        for key, panel in pair.items():
            if panel:
                self.assertEqual(page.count(panel), 1, key)
        count = 2 if all(pair.values()) else 0
        self.assertEqual(page.count('class="zip-download"'), count)
        self.assertEqual(page.count('class="zip-package"'), count)
        self.assertEqual(page.count(wz.SUMS), count)
        self.assertEqual(page.count('data-href-zh='), 4 + count)

    def test_public_import_rejects_unreleased_or_wrong_destinations(self):
        for change in (dict(draft=True), dict(prerelease=True), dict(published_at=""),
                       dict(tag_name=self.tag + "-rc"), dict(html_url=self.base + "tag/v0.0.0")):
            with self.subTest(release=change), self.assertRaises(ValueError):
                wz.validated_pin(self.facts, {**self.release, **change}, self.path)
        for i in range(3):
            for change in (dict(state="new"), dict(browser_download_url="https://example.org/asset")):
                bad = copy.deepcopy(self.release)
                bad["assets"][i].update(change)
                with self.subTest(index=i, asset=change), self.assertRaises(ValueError):
                    wz.validated_pin(self.facts, bad, self.path)

    def test_stale_links_cannot_survive_packaging_without_a_pin(self):
        index = (wz.SITE / "index.html").read_text(encoding="utf8")
        if 'class="zip-package"' not in index:
            index = index.replace("</article>", self.render(self.pin)["SYNTH_ZIP"] + "</article>", 1)
            (self.path / wz.PIN).unlink()
        (self.path / "index.html").write_text(index, encoding="utf8")
        (self.path / "facts.json").write_text(json.dumps(self.facts), encoding="utf8")
        log = io.StringIO()
        with patch.object(deploy, "SITE", str(self.path)), patch.object(deploy, "DIST", str(self.path / "dist")), \
                contextlib.redirect_stderr(log), contextlib.redirect_stdout(log):
            self.assertEqual(deploy.stage("release"), 1)
        self.assertIn("Stale Windows ZIP links", log.getvalue())

    def test_binary_and_checksum_tampering_rejected(self):
        for name in (*self.names.values(), wz.SUMS):
            p = self.path / name
            buf = p.read_bytes()
            p.write_bytes(bytes([buf[0] ^ 1]) + buf[1:])
            with self.assertRaises(ValueError):
                wz.validated_pin(self.facts, self.release, self.path)
            p.unlink()
            with self.assertRaises(ValueError):
                wz.validated_pin(self.facts, self.release, self.path)
            p.write_bytes(buf)
        lines = self.pin["checksum_text"].splitlines()
        for subset in ([lines[0]], [lines[0], lines[0]], lines + lines[:1],
                       [lines[0], lines[1] + ".bak"]):
            (self.path / wz.SUMS).write_text("\n".join(subset), encoding="utf8")
            bad = copy.deepcopy(self.release)
            bad["assets"][-1] = self.asset(wz.SUMS)
            with self.assertRaises(ValueError):
                wz.validated_pin(self.facts, bad, self.path)

    def test_wrong_product_or_library_layout_rejected(self):
        with self.assertRaises(ValueError):
            wz.check_layout(self.path / self.names["synth"], "fx", self.facts)
        self.facts["windows_sessions"]["total"] += 1
        with self.assertRaises(ValueError):
            wz.check_layout(self.path / self.names["synth"], "synth", self.facts)


class PickTests(unittest.TestCase):
    def test_order_is_exact_and_independent_of_all_rows(self):
        names = [f"Pick {i}" for i in range(media.FIRST + 3)]
        rows = [dict(name=n, wave=[i]) for i, n in enumerate(names)]
        picks = names[-1:2:-1]
        with patch.object(media, "read_picks", return_value=picks):
            plan = media.pick_order(rows)
            revision = media.catalog_revision()
        self.assertEqual([rows[p[0]]["name"] for p in plan], picks)
        self.assertEqual([r["name"] for r in rows], names)
        self.assertEqual(plan[0], [len(names)-1, [len(names)-1]])
        with patch.object(media, "read_picks", return_value=picks[::-1]):
            self.assertNotEqual(media.catalog_revision(), revision)
        with patch.object(media, "read_picks", return_value=picks[:-1] + ["not in collection"]):
            with self.assertRaises(ValueError):
                media.pick_order(rows)

    def test_list_input_checks(self):
        current = media.read_picks()
        self.assertEqual(len(current), media.FIRST)
        for malformed in (current[:-1], current[1:] + current[1:2], current[1:] + [""],
                          current[1:] + [None], current[1:] + [" extra "], {}, None):
            with patch.object(Path, "read_text", return_value=json.dumps(malformed)):
                with self.assertRaises(ValueError):
                    media.read_picks()


if __name__ == "__main__":
    unittest.main()
