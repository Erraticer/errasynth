"""Offline checks for the website's Windows installer metadata and templates."""
import contextlib
import hashlib
import io
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import build


class InstallerTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.files = self.root / "releases"
        self.files.mkdir()
        site = Path(build.SITE)
        self.facts = json.loads((site / "facts.json").read_text(encoding="utf8"))
        self.pins = self.facts["installer_override"]
        self.manifest = self.files / "SHA256SUMS.txt"
        self.entries = []
        for key in ("synth", "fx"):
            item = self.pins[key]
            data = key.encode()
            (self.files / item["name"]).write_bytes(data)
            digest = hashlib.sha256(data).hexdigest()
            item.update(sha256=digest, size="0.0 MB", bytes=str(len(data)))
            self.entries.append(f"{digest}  {item['name']}\n")
        self.manifest.write_text("".join(self.entries), encoding="utf8")
        self.template = self.root / "index.template.html"
        self.template.write_bytes((site / self.template.name).read_bytes())

    def render(self):
        (self.root / "facts.json").write_text(json.dumps(self.facts), encoding="utf8")
        with patch.object(build, "SITE", str(self.root)), patch.object(build, "ROOT", str(self.root)), \
                patch.object(build, "git_commit", return_value=self.pins["commit"]), \
                contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
            return build.build(False, self.files)

    def test_render_pins_and_local_fallback(self):
        for pinned in (True, False):
            with self.subTest(pinned=pinned):
                if not pinned:
                    del self.facts["installer_override"]
                self.assertEqual(self.render(), 0)
                html = (self.root / "index.html").read_text(encoding="utf8")
                for name in ("synth", "fx"):
                    item = self.pins[name]
                    self.assertIn(f'{item["name"]}<br><code>{item["sha256"]}</code>', html)
                self.assertNotRegex(html, r"(?i)md5|gatekeeper|[.]dmg|[.]pkg|[{][{]")

    def test_checked_in_pages_match_release_facts(self):
        site = Path(build.SITE)
        facts = json.loads((site / "facts.json").read_text(encoding="utf8"))
        html = (site / "index.html").read_text(encoding="utf8")
        beta = (site / "wip.html").read_text(encoding="utf8")
        for key in ("synth", "fx"):
            item = facts["installer_override"][key]
            self.assertRegex(item["sha256"], r"^[0-9a-f]{64}$")
            self.assertIn(f'{item["name"]}<br><code>{item["sha256"]}</code>', html)
            self.assertNotIn(item["name"], beta)
            self.assertNotIn(item["sha256"], beta)
        self.assertIn("SHA256SUMS.txt", html)
        self.assertNotRegex(html + beta, r"(?i)md5|gatekeeper|[.]dmg|[.]pkg")

    def test_mac_beta_is_invitation_only(self):
        page = (Path(build.SITE) / "index.html").read_text(encoding="utf8")
        invite = page.split('<aside id="mac-beta"', 1)[1].split('</aside>', 1)[0]
        group = self.facts["beta"]["group"]
        for text in ("Apple Silicon", "暂无公开 Mac 下载", "No public Mac download",
                     "Mac 内测", "Mac beta", "macOS", "QQ", f'data-copy="{group}"'):
            self.assertIn(text, invite)
        self.assertNotRegex(invite, r'(?i)href=|<a\b|https?:|data-status=|fixture')
        self.assertNotRegex(page, r'(?i)macos[.](js|css)|mac-info|mac-fixture|offline test|离线测试')
        self.assertEqual(page.count(f'data-copy="{group}"'), 2)
        self.assertEqual(page.count('data-href-zh='), 4)

    def test_reject_legacy_or_truncated_digest(self):
        item = self.pins["fx"]
        item["md5"] = item.pop("sha256")[:32]
        self.assertEqual(self.render(), 1)
        item["sha256"] = item["md5"]
        self.assertEqual(self.render(), 1)

    def test_reject_wrong_manifest_entries(self):
        synth, fx = self.entries
        swapped = synth[:64] + fx[64:] + fx[:64] + synth[64:]
        for data in (synth, fx, synth + fx + fx, swapped):
            with self.subTest(data=data):
                self.manifest.write_text(data, encoding="utf8")
                self.assertEqual(self.render(), 1)

    def test_reject_changed_installer_even_at_same_size(self):
        (self.files / self.pins["synth"]["name"]).write_bytes(b"other")
        self.assertEqual(self.render(), 1)

    def test_reject_unknown_numeric_placeholder(self):
        self.template.write_text("{{WRONG_SHA256}}", encoding="utf8")
        self.assertEqual(self.render(), 1)
