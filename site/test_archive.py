"""Offline checks for archived releases, development records and the two generated indexes."""
from copy import deepcopy
import json
from pathlib import Path
import unittest
import re
import platform_timeline

import archive_docs
import note_archive
import release_pages

SITE = Path(__file__).resolve().parent


def load(name):
    return json.loads((SITE / name).read_text(encoding="utf8"))


class ArchiveTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.rows = load("release-history.json")
        cls.by_tag = {row["tag"]: row for row in cls.rows}
        cls.facts = load("facts.json")
        cls.dev = load("development-history.json")
        _, _, cls.pages = release_pages.prepare(SITE, cls.facts)

    def test_public_attachments_and_program_revision(self):
        row = self.by_tag["v0.4.1"]
        self.assertTrue(row["build"].startswith("0ee938d"))
        self.assertEqual(sum(f["name"].endswith("_0ee938d.exe") for f in row["files"]), 2)
        self.assertNotIn("build", self.by_tag["v0.4.15-macos-beta.1"])
        for page in self.pages.values():
            self.assertEqual(page.count('class="note"'), len(self.rows))
            self.assertEqual(page.count('class="file"'), sum(len(row["files"]) for row in self.rows))
            for r in self.rows:
                for f in r["files"]:
                    link = f'{self.facts["repo_url"]}/releases/download/{r["tag"]}/{f["name"]}'
                    self.assertEqual(page.count('href="' + link + '"'), 1)
                    self.assertIn(f'<code>{f["sha256"]}</code>', page)
            self.assertIn("/v0.4.25/ErraSynth-ModuleKit-Windows-source-0.4.24.zip", page)
            self.assertNotIn("/releases/download/v0.4.14/", page)

    def test_fails_closed_on_ambiguous_or_stale_files(self):
        for issue in ["duplicate", "missing", "digest", "wrong_build", "candidate",
                      "version", "link", "empty_details", "current_bytes", "captions"]:
            with self.subTest(issue=issue):
                rows = deepcopy(self.rows)
                r = next(x for x in rows if x["tag"] == self.facts["release_tag"])
                f = next(x for x in r["files"] if x["name"].endswith(".exe"))
                if issue == "duplicate":
                    r["files"].append(f)
                if issue == "missing":
                    r["files"].pop()
                if issue == "digest":
                    f["sha256"] = "cafe"
                if issue == "wrong_build":
                    r["build"] = "0" * 40
                if issue == "candidate":
                    f["name"] = f["name"].replace(".exe", "_dirty.exe")
                if issue == "version":
                    f["name"] = f["name"].replace(r["tag"], "v0.0.1")
                if issue == "link":
                    f["name"] = "../" + f["name"]
                if issue == "empty_details":
                    r["details"] = []
                if issue == "current_bytes":
                    f["bytes"] += 1
                if issue == "captions":
                    r["details"][0]["caption"] = {"zh": "缺少英文"}
                with self.assertRaises(ValueError):
                    release_pages.validate(rows, self.facts)

    def test_development_entries_have_no_downloads(self):
        note_archive.check_development(self.dev, self.rows)
        for page in self.pages.values():
            early = page.split('id="timeline">', 1)[1]
            self.assertNotIn("/releases/download/", early)
            self.assertNotIn("data-os=", early)
            for group in self.dev.values():
                for item in group:
                    self.assertEqual(early.count(f'id="c-{item["commit"][:7]}"'), 1)
                    self.assertIn("/commit/" + item["commit"], early)
        for change in ({"tag": "v0.4.5"}, {"url": "/file"}, {"date": "2099-05-01"},
                       {"zh": ""}, {"commit": "first"}, {"en": " "}, {"screens": []}):
            data = deepcopy(self.dev)
            data["early"][0].update(change)
            with self.assertRaises(ValueError):
                note_archive.check_development(data, self.rows)
        data = deepcopy(self.dev)
        data["early"].insert(0, data["early"][0])
        with self.assertRaises(ValueError):
            note_archive.check_development(data, self.rows)

    def test_reconstructed_screens_are_identified_and_in_the_right_revision(self):
        shots = [s for item in self.dev["early"] for s in item.get("screens", [])]
        for shot in shots:
            path = SITE / "assets" / "notes" / "early" / note_archive.name_for(shot["image"])
            self.assertTrue(path.is_file(), path.name)
            if "-rebuilt" in path.name:
                self.assertIn("重建", shot["zh"])
                self.assertIn("rebuilt", shot["en"].lower())
        data = deepcopy(self.dev)
        shot = next(d for d in data["early"] if "screens" in d)["screens"][0]
        shot["image"] = "2026-10-01-aabbccd-mislabeled"
        with self.assertRaises(ValueError):
            note_archive.check_development(data, self.rows)

    def test_local_receipt_import(self):
        for r in self.rows:
            tag = r["tag"]
            receipt = dict(tag_name=tag, published_at=r["date"] + "T23:00:00Z", draft=False,
                           prerelease=r["prerelease"], html_url=r["url"], assets=[])
            for f in r["files"]:
                receipt["assets"].append(dict(name=f["name"], size=f["bytes"], state="uploaded",
                    browser_download_url=f'{self.facts["repo_url"]}/releases/download/{tag}/{f["name"]}',
                    digest="sha256:" + f["sha256"]))
            actual = archive_docs.from_receipt(receipt, r.get("build"), self.facts)
            self.assertEqual(actual, {k: v for k, v in r.items() if k not in ("zh", "en", "details")})
            for change in ({"draft": True}, {"html_url": "https://example.com"}, {"assets": []},
                           {"prerelease": not r["prerelease"]}):
                with self.assertRaises(ValueError):
                    archive_docs.from_receipt({**receipt, **change}, r.get("build"), self.facts)
            for change in ({"digest": None}, {"state": "new"}, {"browser_download_url": "https://example.com"}):
                broken = deepcopy(receipt)
                broken["assets"][0].update(change)
                with self.assertRaises(ValueError):
                    archive_docs.from_receipt(broken, r.get("build"), self.facts)

    def test_shared_library_and_windows_packages_are_separate(self):
        release = self.by_tag[self.facts["sessions_tag"]]
        fields = release_pages.sessions_fields(self.rows, self.facts)
        self.assertEqual(len(release["files"]), 11)
        self.assertEqual(len(self.facts["source_assets"]), 3)
        self.assertIn("ErraSynth-ModuleKit-Windows-source-0.4.24.zip",
                      {item["name"] for item in release["files"]})
        self.assertIn("/" + self.facts["sessions_tag"] + "/", fields["SESSIONS_URL"])
        self.assertTrue(fields["SESSIONS_SUMS"].endswith("/SHA256SUMS-Sessions.txt"))
        for platform in ("linux_pilot", "mac_prerelease"):
            self.assertNotIn(self.facts[platform]["tag"], fields["SESSIONS_URL"])
        content = (SITE / "index.html").read_text("utf8")
        for key in ("SESSIONS_URL", "SESSIONS_SUMS"):
            self.assertEqual(content.count('href="' + fields[key] + '"'), 1)
        self.assertNotIn("data-sessions-slot", content)
        self.assertEqual(content.count('id="sessions-download"'), 1)
        if "macos-arm64" in self.facts.get("native_channels", {}):
            self.assertNotIn("此版应用包不含 Agent Bridge", content)
            self.assertIn("0.4.15 Beta 1", (SITE / "zh/guide/index.html").read_text("utf8"))
        else:
            self.assertIn("另存会丢失示范 MIDI 和标签", content)
        for route in ("guide", "zh/guide"):
            guide = (SITE / route / "index.html").read_text("utf8")
            for step in ("#sessions", "PRESETS → REFRESH", "Refresh library",
                         "ErraSynth Sessions", "SETTINGS → CONTENT", "Acrylic Racket"):
                self.assertIn(step, guide)

    def test_sessions_has_one_static_destination_across_platforms(self):
        page = (SITE / "index.html").read_text("utf8")
        self.assertEqual(page.count('id="sessions"'), 1)
        header = page.split("</header>", 1)[0]
        self.assertIn('href="#sessions"', header)
        for anchor in ("windows", "macos", "linux", "listen"):
            panel = page.split(f'<section id="{anchor}"', 1)[1].split("</section>", 1)[0]
            self.assertEqual(panel.count('href="#sessions"'), 1, anchor)
            self.assertNotIn('id="sessions-download"', panel)
        module = page.split('<section id="sessions"', 1)[1].split("</section>", 1)[0]
        for name in ("sessions-download", "sessions-sums"):
            self.assertEqual(module.count(f'id="{name}"'), 1)
        self.assertNotIn("data-href-zh", module)
        self.assertIn('href="/guide/#sessions"', module)
        self.assertIn('href="/zh/guide/#sessions"', module)
        self.assertIn("Windows · macOS · Linux", module)

    def test_archive_rejects_foreign_zips_missing_files_and_wrong_bank_checksum(self):
        current = self.by_tag[self.facts["sessions_tag"]]
        for item in current["files"]:
            with self.subTest(name=item["name"]):
                for change in (None, item["name"] + ".bak"):
                    row = deepcopy(current)
                    entry = next(f for f in row["files"] if f["name"] == item["name"])
                    if change is None:
                        row["files"].remove(entry)
                    else:
                        entry["name"] = change
                    with self.assertRaises(ValueError):
                        note_archive.check_downloads(row, release_pages.TAG.fullmatch(row["tag"]), self.facts)
        for prefix in ("ErraSynth-Sessions-", "SHA256SUMS-Sessions"):
            row = deepcopy(current)
            item = next(f for f in row["files"] if f["name"].startswith(prefix))
            item["sha256"] = "a" * 64
            with self.assertRaises(ValueError):
                note_archive.check_downloads(row, release_pages.TAG.fullmatch(row["tag"]), self.facts)
        with self.assertRaises(ValueError):
            release_pages.sessions_fields(self.rows, dict(self.facts, sessions_tag="v0.4.27"))

    def test_28_and_29_retain_distinct_libraries_and_complete_package_groups(self):
        for tag, size in (("v0.4.28", 160716849), ("v0.4.29", 157769107)):
            row = self.by_tag[tag]
            bank = note_archive.sessions_name(tag, 1616)
            files = {item["name"]: item for item in row["files"]}
            self.assertEqual(files[bank]["bytes"], size)
            self.assertEqual(len(files), 11)
            self.assertIn("ErraSynth-ModuleKit-Windows-source-0.4.24.zip", files)
            for page in self.pages.values():
                self.assertIn(f'/{tag}/{bank}', page)
            for group in ({bank, note_archive.SESSIONS_SUMS},
                          {n for n in files if "_Windows_x64_" in n} | {note_archive.WINDOWS_SUMS}):
                incomplete = dict(row, files=[v for k, v in files.items() if k not in group])
                with self.subTest(tag=tag, omitted=group), self.assertRaises(ValueError):
                    note_archive.check_downloads(incomplete, release_pages.TAG.fullmatch(tag), self.facts)

    def test_windows_instrument_and_guide_do_not_offer_optional_bridge(self):
        page = (SITE / "index.html").read_text("utf8")
        self.assertEqual(page.count('id="windows-start"'), 1)
        for step in ("按系统提示授权", "Run as administrator", "无需先卸载", "install scope and folder"):
            self.assertIn(step, page)
        self.assertNotIn("均可取消", page)
        self.assertNotIn("opt out of the instrument’s Agent Bridge", page)
        self.assertIn("个人 Skill 注册可取消", page)
        self.assertIn("VST3-only installs", page)
        for route in ("guide", "zh/guide"):
            guide = (SITE / route / "index.html").read_text("utf8")
            self.assertNotIn("选上 Agent Bridge", guide)
            instructions = (("自己的 Windows 桌面", "按系统提示授权", "原安装范围和目录", "无需先卸载")
                            if route == "zh/guide" else
                            ("usual Windows desktop", "when Windows asks", "original scope and folder",
                             "uninstall first"))
            for step in instructions:
                self.assertIn(step, guide)
            for step in ("Open presets folder", "TEST CONNECTION", "COPY PROMPT"):
                self.assertIn(step, guide)

    def test_archive_and_current_zip_pins_must_agree(self):
        import windows_zip
        row = deepcopy(self.by_tag[self.facts["release_tag"]])
        for item in row["files"]:
            if "_Windows_x64_" in item["name"] or item["name"] == windows_zip.SUMS:
                for key, value in (("sha256", "f" * 64), ("bytes", item["bytes"] + 1)):
                    with self.subTest(name=item["name"], key=key):
                        original = item[key]
                        item[key] = value
                        with self.assertRaises(ValueError):
                            windows_zip.check_archive(SITE, self.facts, row)
                        item[key] = original

    def test_agent_routes_match_each_visible_platform(self):
        home = (SITE / "index.html").read_text(encoding="utf8")
        for prefix in ("/", "/zh/"):
            guide = (SITE / prefix.lstrip("/") / "guide/index.html").read_text(encoding="utf8")
            for platform in ("windows", "macos", "linux"):
                section = home.split(f'<section id="{platform}"', 1)[1].split("</section>", 1)[0]
                self.assertIn(f'href="{prefix}guide/#agent-{platform}"', section)
                self.assertEqual(guide.count(f'id="agent-{platform}"'), 1)
            self.assertIn('href="#agent"', guide)
            self.assertIn('tools/errasynth_mcp.py', guide)
            self.assertIn('Standalone/AgentBridge', guide)
            self.assertIn('Contents/Resources/AgentBridge', guide)
            if self.facts["release_tag"] == "v0.4.30":
                for target in (home, guide):
                    self.assertIn("CHECK &amp; COPY", target)
                    self.assertIn("COPY MCP CONFIG", target)
                    self.assertIn("1.15.2", target)
                self.assertIn("乐器必装 Agent Bridge 1.15.2", home)
                self.assertIn("always installs Agent Bridge 1.15.2", home)
                self.assertIn('id="agent-question"', guide)
                self.assertIn('id="agent-copy"', guide)
            for platform in ("linux", "macos"):
                if any(k.startswith(platform + "-") for k in self.facts.get("native_channels", {})):
                    topic = guide.split(f'id="agent-{platform}"', 1)[1].split("</details>", 1)[0]
                    for text in ("COPY PROMPT", "Python Bridge", "3.10+", "pluginKind", "1.15.2"):
                        self.assertIn(text, topic)
                    for text in ("TEST CONNECTION", "CHECK &amp; COPY", "检查并复制"):
                        self.assertNotIn(text, topic)
            if "linux-x86_64" in self.facts.get("native_channels", {}):
                self.assertIn("Python 3.10+", guide)
                self.assertIn("/docs/LINUX_ZH.md", home)
                self.assertIn("/docs/LINUX_FIRST.md", home)

    def test_platform_links_target_real_bilingual_sections(self):
        docs = archive_docs.generate()
        origin = self.facts["site_url"].rstrip("/")
        for name, text in docs.items():
            self.assertNotIn(origin + "https:", text, name)
            for url in re.findall(r"\]\((https://errasynth[.]pages[.]dev[^)]*)\)", text):
                path, _, key = url[len(origin):].partition("#")
                self.assertIn(path, ["/zh/changelog/", "/changelog/"], url)
                if key:
                    html = self.pages[path[1:] + "index.html"]
                    self.assertEqual(html.count('id="' + key + '"'), 1, url)
        for prefix in ("/zh/changelog/", "/changelog/"):
            for anchor in ("macos", "linux", "windows", "platform-work"):
                self.assertIn("(" + origin + prefix + "#" + anchor + ")", docs["README.md"])

    def test_repository_index_matches_both_languages(self):
        for name, result in archive_docs.generate().items():
            self.assertEqual((archive_docs.DOCS / name).read_text(encoding="utf8"), result, name)
        for page in self.pages.values():
            # Workflow links are evidence. They are never binary, source or checksum downloads.
            history = platform_timeline.load(SITE, self.rows)
            expected = sorted(platform_timeline.evidence(row) for row in history if "run" in row)
            self.assertEqual(sorted(re.findall(r'href="([^"]+/actions/runs/[0-9]+)"', page)), expected)
            for group in re.findall(r'<details class="files">.*?</details>', page, re.S):
                self.assertNotIn("actions/runs/", group)
            for text in ("file://", "AppData", "WorkBuddy", "localhost", "127.0.0.1", "/artifacts/"):
                self.assertNotIn(text, page)


if __name__ == "__main__":
    unittest.main()
