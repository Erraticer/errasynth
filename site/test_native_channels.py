"""Offline fixtures for architecture-pinned update feeds. Never shipped by deploy.py."""
import hashlib
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

import native_channels as native

HERE = Path(__file__).resolve().parent


def read_json(folder, name):
    return json.loads((folder / name).read_text("utf8"))


def save_json(folder, name, value):
    (folder / name).write_text(json.dumps(value), encoding="utf8")


def fixture(folder, platform, version, day, run):
    """Build tiny isolated inputs. Exercise one native run for both Mac architectures."""
    linux = platform == "Ubuntu 24.04 x86_64"
    keys = (native.LINUX,) if linux else native.MAC_CPUS[platform]
    tag = f'v{version}-{"linux-pilot" if linux else "macos-beta"}.1'
    build = hashlib.sha256((tag + platform).encode()).hexdigest()[:40]
    directory = folder / tag
    directory.mkdir()
    files, lines, jobs = [], [], []

    def add(name, data):
        digest = hashlib.sha256(data).hexdigest()
        files.append(dict(name=name, bytes=len(data), sha256=digest))
        (directory / name).write_bytes(data)
        lines.append(f"{digest}  {name}\n")

    add(native.WASMTIME, b"source")
    for key in keys:
        binary, sources = native.package(key, version, build)
        for name in [binary, *sources]:
            add(name, name.encode("ascii"))
        jobs.append(dict(target=key, commit=build, run=run, tag=tag, date=day, en="Check", zh="核对"))
    add("SHA256SUMS", "".join(lines).encode("ascii"))
    if linux:
        full = native.with_sessions(binary)
        add(full, full.encode("ascii"))
        add(native.LINUX_SUMS, lines[-1].encode("ascii"))
    row = dict(platform=platform, tag=tag, url=native.REPO + "/releases/tag/" + tag,
               build=build, files=files, date=day, prerelease=True,
               en="Build", zh="构建", details=[dict(en="Check", zh="核对")])
    for key in keys:
        save_json(folder, f"version-{key}.json", native.feed(key, row))
    return row, jobs


class NativeTests(unittest.TestCase):
    def setUp(self):
        temp = TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = root = Path(temp.name)
        facts = self.facts = read_json(HERE, "facts.json")
        facts["native_channels"] = {}
        current_tags = {facts["release_tag"], facts["mac_prerelease"]["tag"],
                        facts["linux_pilot"]["tag"]}
        rows = [row for row in read_json(HERE, "release-history.json")
                if not row["prerelease"] or row["tag"] in native.OLDER
                or row["tag"] in current_tags]
        jobs = [e for e in read_json(HERE, "platform-history.json")
                if "tag" not in e or e["tag"] in native.OLDER
                or e["tag"] in current_tags]
        day = max(rows[0]["date"], jobs[0]["date"])
        self.samples = []
        for i, label in enumerate(("macOS arm64 + x86_64", "Ubuntu 24.04 x86_64")):
            # Use a synthetic historical channel version so the real current
            # .31 rows remain in the archive without colliding with fixtures.
            row, checks = fixture(root, label, "0.4.30", day, i + 1)
            rows.insert(0, row)
            jobs[:0] = checks
            self.samples.append(row)
            for job in checks:
                facts["native_channels"][job["target"]] = job["tag"]
        self.rows, self.jobs = rows, jobs
        self.publish()

    def publish(self):
        save_json(self.root, "release-history.json", self.rows)
        save_json(self.root, "platform-history.json", self.jobs)

    def active(self):
        return native.load(self.root, self.facts)

    def test_architecture_has_one_build_and_one_deep_link(self):
        active = self.active()
        self.assertEqual(set(native.CHANNELS), set(active))
        for key, row in active.items():
            feed = read_json(self.root, f"version-{key}.json")
            self.assertEqual(feed, dict(version="0.4.30", platform=key, commit=row["build"],
                                        url="https://errasynth.pages.dev/#" + key))
            native.verify_payload(self.root / row["tag"], row)
            panel = native.panel(HERE, key, row)
            binary, sources = native.package(key, "0.4.30", row["build"])
            for name in [binary, *sources, "SHA256SUMS", native.WASMTIME]:
                self.assertIn(f'/download/{row["tag"]}/{name}"', panel)
            if key != native.LINUX:
                other = "arm64" if key == native.INTEL else "x86_64"
                self.assertNotIn("-macOS-" + other, panel)
                self.assertIn(key.split("-")[1], panel.split('class="primary"')[0])
                self.assertIn("macOS 13 或更高版本", panel.split('class="primary"')[0])
                self.assertIn("macOS 13 or later", panel.split('class="primary"')[0])
                self.assertIn(f"/blob/{row['tag']}/docs/MACOS_BUILD.md", panel)
                self.assertIn("shasum -a 256 -c -", panel)
            else:
                for guide in ("LINUX_ZH.md", "LINUX_FIRST.md"):
                    self.assertIn(f"/blob/{row['tag']}/docs/{guide}", panel)
                self.assertNotIn("/docs/LINUX.md", panel)
            for word in ("Python 3", "AgentBridge", "VST3", "DAW", "备份"):
                self.assertIn(word, panel)
            self.assertNotIn("actions/runs", panel)
            self.assertLess(panel.index('class="notice"'), panel.index('class="primary"'))

    def test_reject_extra_fields_or_other_target(self):
        p = self.root / "version-macos-arm64.json"
        feed = json.loads(p.read_text("utf8"))
        for field, value in (("version", "0.4.29"), ("commit", feed["commit"][:7]),
                             ("platform", native.INTEL), ("url", native.ORIGIN + "/#macos"),
                             ("url", native.ORIGIN + "/zh/#macos-arm64"), ("draft", False),
                             ("tag_name", "v0.4.30"), ("prerelease", False)):
            with self.subTest(field=field, value=value):
                save_json(self.root, p.name, {**feed, field: value})
                with self.assertRaises(ValueError):
                    self.active()
        p.write_text('{"version":"0.4.30",' + json.dumps(feed)[1:], encoding="utf8")
        with self.assertRaisesRegex(ValueError, "Duplicate"):
            self.active()

    def test_no_unselected_or_missing_feeds(self):
        filename = self.root / "version-macos-x86_64.json"
        data = filename.read_bytes()
        filename.unlink()
        with self.assertRaises(ValueError):
            self.active()
        del self.facts["native_channels"][native.INTEL]
        self.assertEqual(set(self.active()), {native.LINUX, native.APPLE})
        filename.write_bytes(data)
        with self.assertRaises(ValueError):
            self.active()
        filename.rename(self.root / "version-linux-arm64.json")
        with self.assertRaises(ValueError):
            self.active()

    def test_legacy_and_non_public_releases_cannot_enable_an_update(self):
        self.facts["release_state"] = "draft"
        with self.assertRaises(ValueError):
            self.active()
        self.facts["release_state"] = "public"
        for tag in [*native.OLDER, self.facts["release_tag"], self.samples[1]["tag"]]:
            self.facts["native_channels"][native.APPLE] = tag
            with self.assertRaises(ValueError):
                self.active()

    def test_each_architecture_requires_its_own_pass(self):
        for i, check in enumerate(self.jobs[:3]):
            with self.subTest(target=check["target"]):
                for wrong in (dict(commit="a" * 40), dict(run=False), dict(target="linux-ports")):
                    self.jobs[i] = {**check, **wrong}
                    self.publish()
                    with self.assertRaises(ValueError):
                        self.active()
                self.jobs[i] = check
                save_json(self.root, "platform-history.json", self.jobs[:i] + self.jobs[i+1:])
                with self.assertRaises(ValueError):
                    self.active()

    def test_missing_source_or_mismatched_architecture(self):
        mac, linux = self.samples
        for row in (mac, linux):
            for i in range(len(row["files"])):
                original = row["files"].pop(i)
                self.publish()
                with self.assertRaises(ValueError):
                    self.active()
                row["files"].insert(i, original)
        for name in ("macOS x86_64", "macOS arm64", "Windows x64"):
            mac["platform"] = name
            self.publish()
            with self.assertRaises(ValueError):
                self.active()

    def test_detect_bad_archive_and_incomplete_sums_even_if_rehashed(self):
        row = self.samples[0]
        folder = self.root / row["tag"]
        binary = folder / row["files"][1]["name"]
        data = binary.read_bytes()
        binary.write_bytes(b"x" * len(data))
        with self.assertRaisesRegex(ValueError, "Checksum mismatch"):
            native.verify_payload(folder, row)
        binary.write_bytes(data)
        sums = folder / "SHA256SUMS"
        lines = sums.read_bytes().splitlines(True)
        for damaged in (lines[:-1], lines + lines[:1], [lines[0].replace(b"  ", b" ../")] + lines[1:],
                        [lines[0].replace(b"  ", b" *")] + lines[1:]):
            payload = b"".join(damaged)
            sums.write_bytes(payload)
            row["files"][-1].update(bytes=len(payload), sha256=hashlib.sha256(payload).hexdigest())
            with self.assertRaises(ValueError):
                native.verify_payload(folder, row)

    def test_linux_bundle_is_primary_with_distinct_checksums(self):
        row = self.samples[1]
        folder = self.root / row["tag"]
        plain, _ = native.package(native.LINUX, "0.4.30", row["build"])
        full = native.with_sessions(plain)
        page = native.panel(HERE, native.LINUX, row)
        self.assertIn(full, page.split('id="linux-download"', 1)[1].split("</a>", 1)[0])
        self.assertIn(plain, page.split('id="linux-light-download"', 1)[1].split("</a>", 1)[0])
        for file, table in ((full, native.LINUX_SUMS), (plain, "SHA256SUMS")):
            self.assertIn(f"grep -F '  {file}' {table} | sha256sum -c -", page)
        self.assertIn("Start-with-Sessions.sh", page)
        self.assertIn("仅下载程序", page)
        self.assertIn("1,616", page)
        manifest = folder / native.LINUX_SUMS
        manifest.write_bytes((folder / "SHA256SUMS").read_bytes())
        row["files"][-1].update(bytes=manifest.stat().st_size,
                                sha256=hashlib.sha256(manifest.read_bytes()).hexdigest())
        with self.assertRaisesRegex(ValueError, "Incorrect file set"):
            native.verify_payload(folder, row)
        self.publish()
        with self.assertRaisesRegex(ValueError, "own matching checksum"):
            self.active()

    def test_withdrawn_and_stale_panels_block_packaging(self):
        original = (HERE / "index.template.html").read_text("utf8")
        active = self.active()
        live = native.render(HERE, original, active)
        self.assertEqual(live, native.render(HERE, live, active, check=True))
        for key in native.CHANNELS:
            withdrawn = {k: v for k, v in active.items() if k != key}
            with self.assertRaisesRegex(ValueError, "withdrawing"):
                native.render(HERE, live, withdrawn, check=True)
            name, _ = native.package(key, "0.4.30", active[key]["build"])
            with self.assertRaisesRegex(ValueError, "Stale"):
                native.render(HERE, live.replace(name, "broken"), active, check=True)
            fallback = native.render(HERE, original, withdrawn)
            self.assertNotIn(name, fallback)
            self.assertEqual(fallback, native.render(HERE, fallback, withdrawn, check=True))


if __name__ == "__main__":
    unittest.main()
