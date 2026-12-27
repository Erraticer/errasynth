"""Offline checks for archived releases, development records and the two generated indexes."""
from copy import deepcopy
import json
from pathlib import Path
import unittest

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

    def test_repository_index_matches_both_languages(self):
        for name, result in archive_docs.generate().items():
            self.assertEqual((archive_docs.DOCS / name).read_text(encoding="utf8"), result, name)
        for page in self.pages.values():
            for text in ("file://", "AppData", "WorkBuddy", "localhost", "127.0.0.1", "actions/runs/"):
                self.assertNotIn(text, page)


if __name__ == "__main__":
    unittest.main()
