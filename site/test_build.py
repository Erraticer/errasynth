"""Offline checks for the website's Windows installer metadata and templates."""
import contextlib
import hashlib
import io
import json
from pathlib import Path
import tempfile
import re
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
        self.sources = []
        for name in self.facts["source_assets"]:
            data = name.encode()
            (self.files / name).write_bytes(data)
            self.sources.append(f"{hashlib.sha256(data).hexdigest()}  {name}\n")
        self.manifest.write_text("".join(self.entries + self.sources), encoding="utf8")
        self.template = self.root / "index.template.html"
        self.template.write_bytes((site / self.template.name).read_bytes())
        for route in ("showcase/index.html", "zh/showcase/index.html",
                      "release-history.json", "development-history.json", "platform-history.json", "_releases.template.html",
                      "windows-zip.json"):
            (self.root / route).parent.mkdir(parents=True, exist_ok=True)
            (self.root / route).write_bytes((site / route).read_bytes())

        for name in ("_native-panel.html", *(f"version-{k}.json" for k in self.facts.get("native_channels", {}))):
            (self.root / name).write_bytes((site / name).read_bytes())

        # Keep the isolated release archive in sync with the tiny installer fixtures.
        history = self.root / "release-history.json"
        records = json.loads(history.read_text("utf8"))
        current = next(r for r in records if r["tag"] == self.facts["release_tag"])
        for entry in self.entries + self.sources:
            digest, name = entry.strip().split("  ")
            item = next(t for t in current["files"] if t["name"] == name)
            item.update(bytes=(self.files / name).stat().st_size, sha256=digest)
        history.write_text(json.dumps(records), encoding="utf8")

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

    def test_factory_copy_is_platform_neutral(self):
        site = Path(build.SITE)
        total = json.loads((site / "facts.json").read_text("utf8"))["windows_sessions"]["total"]
        for path in ("index.template.html", "index.html", "og.html", "guide/index.html", "zh/guide/index.html"):
            text = (site / path).read_text("utf8")
            self.assertNotIn("Windows 版可选装", text)
            self.assertNotIn("The Windows synth offers", text)
            self.assertNotIn("Windows 可选音色库", text)
            self.assertNotIn("optional Windows library", text)
        page = (site / "index.html").read_text("utf8")
        hero = page.split('<section class="hero"', 1)[1].split('</section>', 1)[0]
        self.assertIn(f"{total:,} 个原厂预设可免费下载", hero)
        self.assertIn(f"Download {total:,} factory presets for free", hero)
        self.assertNotRegex(hero.split('<div class="actions">')[0], r"Windows|[↓↘]")
        head = page.split("</head>", 1)[0]
        self.assertIn("Windows、macOS 和 Linux", head)
        self.assertIn("Windows, macOS and Linux", head)
        self.assertIn(f"免费下载 {total:,} 个原厂预设", (site / "og.html").read_text("utf8"))

    def test_mac_beta_has_separate_links_and_visible_warning(self):
        page = (Path(build.SITE) / "index.html").read_text(encoding="utf8")
        win, mac = page.split('<section id="macos"', 1)
        beta = self.facts["mac_prerelease"]
        mac = mac.split("</section>", 1)[0]
        before, after = mac.split('id="mac-download"')
        if "macos-arm64" in self.facts.get("native_channels", {}):
            import native_channels
            root = Path(build.SITE)
            current = json.loads((root / "facts.json").read_text("utf8"))
            row = native_channels.load(root, current)[native_channels.APPLE]
            self.assertIn(native_channels.panel(root, native_channels.APPLE, row), mac)
            # The active panel must link to its own prerelease tag. It must not
            # accidentally link to the other architecture's package.
            self.assertIn(beta["tag"], mac)
            self.assertNotIn("<details", before)
            for word in ("Apple Silicon", "VST3", "AU", "临时签名", "未经 Apple 公证",
                         "拦截", "DAW", "空白工程", "备份", "not notarized", "may block"):
                self.assertIn(word, before)
        else:
            self.assertNotIn("<details", before)
            for word in ("Apple Silicon", "Intel", "VST3", "AU", "独立版", "临时签名",
                         "未经 Apple 公证", "拦截", "DAW", "空白工程", "备份", "重要工程",
                         "not notarized", "may block", "Back up", "blank project"):
                self.assertIn(word, before)
            self.assertIn("Experimental Mac ZIP", after)
            self.assertIn("下载 Mac 实验版", after)
            prefix = self.facts["repo_url"] + "/releases/download/" + beta["tag"] + "/"
            for name in (beta["name"], beta["source"], "README-macOS.md", "SHA256SUMS.txt"):
                self.assertIn(f'href="{prefix}{name}"', after)
            self.assertIn(beta["sha256"], after)
        self.assertNotRegex(mac, r"(?i)[.]exe|windows|mirror|data-href|VST2|invite.only|暂无公开")
        self.assertNotIn(beta["tag"], win)
        self.assertNotRegex(page, r"(?i)mac-fixture|offline test|离线测试|data-status=")
        self.assertEqual(page.count('data-href-zh='), 4 + page.count('class="zip-download"'))
        self.assertIn(f'data-copy="{self.facts["beta"]["group"]}"', page)

    def test_mac_pins_are_independent_of_stable(self):
        pin = self.facts["mac_prerelease"]
        for key, value in (("tag", self.facts["release_tag"]), ("bytes", 0),
                           ("name", self.pins["synth"]["name"]), ("source", "../bad"),
                           ("sha256", "bad")):
            with self.subTest(key=key):
                original = pin[key]
                pin[key] = value
                self.assertEqual(self.render(), 1)
                pin[key] = original

    def test_mac_guide_and_source_must_match_manifest(self):
        extras = ("README-macOS.md", self.facts["mac_prerelease"]["source"])
        for name in extras:
            data = name.encode()
            (self.files / name).write_bytes(data)
            self.entries.append(f"{hashlib.sha256(data).hexdigest()}  {name}\n")
        self.manifest.write_text("".join(self.entries), encoding="utf8")
        build.verify_installers(self.files, [], extras)
        (self.files / extras[0]).write_bytes(b"different")
        with self.assertRaises(ValueError):
            build.verify_installers(self.files, [], extras)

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
                self.manifest.write_text(data + "".join(self.sources), encoding="utf8")
                self.assertEqual(self.render(), 1)

    def test_windows_package_and_content_split(self):
        self.assertEqual(self.render(), 0)
        html = (self.root / "index.html").read_text("utf8")
        windows = html.split('<section id="windows"', 1)[1].split("</section>", 1)[0]
        self.assertNotIn("VST3 / VST2", windows)
        self.assertIn("Standalone / VST3", windows)
        self.assertIn("VST2", windows)
        self.assertIn("不会自动转换", windows)
        module = html.split('<section id="sessions"', 1)[1].split("</section>", 1)[0]
        for n in self.facts["windows_sessions"].values():
            self.assertIn(f"{n:,}", module)
        for item in self.facts["source_assets"]:
            self.assertIn(f'/download/{self.facts["release_tag"]}/{item}"', windows)
        pilot = self.facts["linux_pilot"]
        self.assertIn(f'/download/{pilot["tag"]}/{pilot["wasmtime"]}"', windows)
        self.facts["windows_sessions"]["preview"] += 1
        self.assertEqual(self.render(), 1)

    def test_windows_rejects_missing_or_changed_sources(self):
        kit = self.files / self.facts["source_assets"][2]
        kit.unlink()
        self.assertEqual(self.render(), 1)
        kit.write_bytes(b"changed")
        self.assertEqual(self.render(), 1)
        kit.write_bytes(kit.name.encode())
        self.facts["source_assets"][2] = "wrong.zip"
        self.assertEqual(self.render(), 1)

    def test_reject_windows_vst2_claim(self):
        self.facts["formats"].append("VST2")
        self.assertEqual(self.render(), 1)

    def test_reject_changed_installer_even_at_same_size(self):
        (self.files / self.pins["synth"]["name"]).write_bytes(b"other")
        self.assertEqual(self.render(), 1)

    def test_reject_unknown_numeric_placeholder(self):
        self.template.write_text("{{WRONG_SHA256}}", encoding="utf8")
        self.assertEqual(self.render(), 1)


class LinuxAndChangelogTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.site = Path(build.SITE)
        cls.facts = json.loads((cls.site / "facts.json").read_text("utf8"))
        cls.rows = json.loads((cls.site / "release-history.json").read_text("utf8"))
        cls.pin = cls.facts["linux_pilot"]
        cls.html = (cls.site / "index.html").read_text("utf8")

    def test_download_source_is_shared_and_static_links_are_official(self):
        page = self.html
        prefix = next(iter(self.facts.get("download_mirrors", [])), "")
        self.assertIn(f'id="channel" data-mirror="{prefix}"', page)
        self.assertEqual(page.count('data-zh="下载慢可换下载源"'), 2)
        self.assertNotIn('data-zh="下载渠道"', page)
        self.assertLess(page.index('id="channel"'), page.index('<section id="windows"'))
        self.assertLess(page.index('id="sessions-channel"'), page.index('id="sessions-download"'))
        for element in ("channel", "sessions-channel"):
            options = page.split(f'<select id="{element}"', 1)[1].split("</select>", 1)[0]
            self.assertEqual(re.findall(r'<option value="([^"]+)"', options),
                             ["auto", "github", "mirror"])
        assets = re.findall(r' href="([^"]+/releases/download/[^"]+)"', page)
        self.assertTrue(assets)
        for url in assets:
            self.assertTrue(url.startswith(self.facts["repo_url"] + "/releases/download/"), url)
        self.assertNotIn("cdn-cgi/trace", page)
        script = (self.site / "assets/studio.js").read_text("utf8")
        self.assertIn("fetch('/cdn-cgi/trace'", script)
        translate = script.split("function translate(lang)", 1)[1].split("let language", 1)[0]
        self.assertNotIn("channel", translate.lower())
        self.assertNotIn("mirror", translate.lower())

    def test_linux_is_separate_from_windows_and_mac(self):
        import release_pages
        self.assertNotIn("linux", self.facts["platforms_unavailable"].lower())
        self.assertTrue(release_pages.validate(self.rows, self.facts))
        panel = self.html.split('<section id="linux"', 1)[1].split('</section>', 1)[0]
        before, after = panel.split('id="linux-download"')
        if "linux-x86_64" in self.facts.get("native_channels", {}):
            import native_channels
            row = native_channels.load(self.site, self.facts)[native_channels.LINUX]
            self.assertIn(native_channels.panel(self.site, native_channels.LINUX, row), panel)
            self.assertIn(self.pin["tag"], panel)
            for label in ("Ubuntu 24.04", "x86_64", "未签名", "Unsigned", "VST3", "无安装器"):
                self.assertIn(label, before)
            for label in ("/issues/1", "sha256sum -c -", "/tree/" + row["build"]):
                self.assertIn(label, after)
        else:
            for label in ("Ubuntu 24.04", "x86_64", "未签名", "Unsigned", "VST3", "无安装器", "No installer"):
                self.assertIn(label, before)
            files = self.facts["repo_url"] + "/releases/download/" + self.pin["tag"] + "/"
            stem = self.pin["name"].removesuffix(".tar.gz")
            for name in (self.pin["name"], "SHA256SUMS", self.pin["wasmtime"],
                         stem + "-project-source.tar.gz", stem + "-patched-source.tar.gz"):
                self.assertEqual(panel.count('href="' + files + name + '"'), 1)
            for item in ("/blob/main/docs/LINUX.md", "/issues/1", "/tree/" + self.pin["commit"],
                         "XWayland", "ALSA", "DAW", self.pin["sha256"], "sha256sum -c -"):
                self.assertIn(item, after)
        self.assertNotRegex(panel, r"(?i)actions/runs|[.]exe|[.]zip|data-href-zh|SHA256SUMS[.]txt")
        self.assertEqual(self.html.count('data-href-zh='), 4 + self.html.count('class="zip-download"'))
        self.assertIn('aria-controls="windows macos linux"', self.html)

    def test_rendered_history_matches_public_records(self):
        import release_pages
        _, live, pages = release_pages.prepare(self.site, self.facts)
        self.assertTrue(live)
        for path, html in pages.items():
            self.assertEqual((self.site / path).read_text("utf8"), html)
            self.assertEqual(html.count('data-os="'), len(self.rows))
            self.assertIn('hreflang="en"', html)
            self.assertIn('hreflang="zh-Hans"', html)
            self.assertIn('href="/' + path.removesuffix("index.html") + '"', self.html)
            for row in self.rows:
                self.assertEqual(html.count('href="' + row["url"] + '"'), 1)

    def test_release_details(self):
        import release_pages
        top = next(r for r in self.rows if r["tag"] == self.facts["release_tag"])
        for detail in ({"zh": "缺译"}, {"zh": "图", "en": "Image", "image": "../file"}):
            rows = [dict(r, details=[detail]) if r is top else r for r in self.rows]
            with self.assertRaises(ValueError):
                release_pages.validate(rows, self.facts)
        for row in self.rows:
            for detail in row.get("details", []):
                if "image" in detail:
                    import note_archive
                    path = self.site / "assets" / "notes" / row["tag"] / note_archive.name_for(detail["image"])
                    self.assertTrue(path.is_file())

    def test_invalid_pilot_and_history(self):
        import release_pages
        for k, v in (("name", "setup.exe"), ("sha256", "bad"), ("commit", "main"),
                     ("tag", self.facts["release_tag"]), ("wasmtime", "../other"), ("bytes", 0)):
            with self.subTest(k=k), self.assertRaises(ValueError):
                release_pages.linux_fields(dict(self.pin, **{k: v}), self.facts["repo_url"])
        pilot = next(r for r in self.rows if r["tag"] == self.pin["tag"])
        without = [r for r in self.rows if r != pilot]
        self.assertFalse(release_pages.validate(without, self.facts))
        unpublished = release_pages.linux_links((self.site / "index.template.html").read_text("utf8"), False)
        self.assertNotIn('id="linux-download"', unpublished)
        self.assertNotIn("{{LINUX_FILES}}", unpublished)
        for change in ({"draft": True}, {"url": "https://invalid.example"}, {"prerelease": False},
                       {"platform": "Windows x64"}, {"tag": "v99.0.0"}):
            with self.subTest(change=change), self.assertRaises(ValueError):
                release_pages.validate([dict(r, **change) if r == pilot else r for r in self.rows], self.facts)
        with self.assertRaises(ValueError):
            release_pages.validate([pilot] + self.rows, self.facts)


class GuideTests(unittest.TestCase):
    def stage(self, mode):
        import deploy
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        dist = Path(tmp.name) / "dist"
        with patch.object(deploy, "DIST", str(dist)), patch.object(deploy, "ZIP", str(dist)+".zip"), contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(deploy.stage(mode), 0)
        return dist

    def test_sessions_download_without_preview_media(self):
        dist = self.stage("release")
        for route, label in (("index.html", "Download presets"), ("zh/index.html", "下载音色库")):
            page = (dist / route).read_text("utf8")
            self.assertNotIn('<section id="listen"', page)
            self.assertLess(page.index('<section id="sessions"'), page.index('<section id="download"'))
            module = page.split('<section id="sessions"', 1)[1].split("</section>", 1)[0]
            self.assertIn(f">{label}</span>", module)
            self.assertIn('id="sessions-download" href="https://github.com/', module)
            self.assertIn('id="sessions-sums" href="https://github.com/', module)
            self.assertIn("SHA256SUMS-Sessions.txt", module)
            self.assertIn("ErraSynth Sessions", module)
            self.assertIn("Presets", module)

    def test_release_routes_and_audio_pair(self):
        import xml.etree.ElementTree as ET
        import wave
        dist = self.stage("release")
        origin = json.loads((Path(build.SITE) / "facts.json").read_text("utf8"))["site_url"].rstrip("/")
        self.assertIn(f"Sitemap: {origin}/sitemap.xml", (dist / "robots.txt").read_text("utf8"))
        locations = [x.text for x in ET.parse(dist / "sitemap.xml").iterfind(".//{*}loc")]
        self.assertEqual(locations, [origin + path for path in ("/", "/guide/", "/zh/guide/", "/showcase/", "/zh/showcase/", "/changelog/", "/zh/changelog/")])
        for route in ("guide", "zh/guide"):
            page = (dist / route / "index.html").read_text("utf8")
            self.assertIn(f'rel="canonical" href="{origin}/{route}/"', page)
            for lang in ("zh-Hans", "en"):
                self.assertIn(f'hreflang="{lang}"', page)
            for name in ("default", "soft"):
                for suffix in ("wav", "svg", "errasynth"):
                    self.assertIn(f'/assets/attack/{name}.{suffix}', page)
        patches = []
        folder = dist / "assets" / "attack"
        for name in ("default", "soft"):
            patches.append(json.loads((folder / (name+".errasynth")).read_text("utf8"))["settings"])
            with wave.open(str(folder / (name+".wav"))) as clip:
                self.assertEqual((clip.getframerate(), clip.getnchannels(), clip.getnframes()), (48000, 2, 64800))
        self.assertEqual(set(patches[0]), set(patches[1]))
        self.assertEqual([k for k in patches[0] if patches[0][k] != patches[1][k]], ["env_1_attack"])
        self.assertLess(patches[0]["env_1_attack"], patches[1]["env_1_attack"])

    def test_home_player(self):
        page = (Path(build.SITE) / "index.html").read_text("utf8")
        self.assertIn('id="showcase-link" href="#showcase"', page)
        self.assertLess(page.index('id="what"'), page.index('id="showcase"'))
        self.assertLess(page.index('id="showcase"'), page.index('id="pages"'))
        self.assertEqual(page.count("<h1"), 1)
        for lang in ("en", "zh"):
            body = build.showcase_markup(lang)
            self.assertIn(body, page)
            self.assertIn('id="toggle"', body)
            self.assertIn('id="archiveTab"', body)
            self.assertNotIn("<iframe", body)

    def test_showcase_variants_and_downloads(self):
        import zipfile
        dist = self.stage("release")
        for lang in ("", "zh"):
            page = (dist / lang / "showcase/index.html").read_text("utf8")
            for forbidden in ("file://", "Desktop", "待发视频", "data:audio/"):
                self.assertNotIn(forbidden, page)
            self.assertIn('id="name">Skywire<', page)
        media = dist / "assets/showcase/01"
        data = (media / "tracks.js").read_text("utf8")
        tracks = json.loads(data.removeprefix("const tracks = ").strip().removesuffix(";"))
        self.assertEqual([t["n"] for t in tracks],
                         ["Skywire", "Afterglow", "Low Tide", "Porcelain", "Rift", "Ferrite"])
        with zipfile.ZipFile(media / "ErraSynth-Showcase-01.zip") as z:
            for i, t in enumerate(tracks, 1):
                key = t["id"]
                self.assertEqual(z.read("MIDI/" + t["n"] + ".mid"), (media / (key + ".mid")).read_bytes())
                self.assertEqual(len(t["ab"]), 2)
                for side, clip in zip("ab", t["ab"]):
                    preset = (media / f"{key}-{side}.errasynth").read_bytes()
                    self.assertEqual(preset, z.read("Presets/" + clip["filename"]))
                    self.assertEqual(json.loads(preset)["settings"]["macro_control_1"], 0)
                    self.assertEqual((media / f"{key}-{side}.ogg").read_bytes()[:4], b"OggS")
                    self.assertEqual((media / f"{key}-{side}.wav").read_bytes()[:4], b"RIFF")
                    self.assertEqual((media / f"case-{i:02}{side}.mp4").read_bytes()[4:8], b"ftyp")

    def test_chinese_home_uses_root_assets(self):
        dist = self.stage("release")
        page = (dist / "zh/index.html").read_text("utf8")
        self.assertNotRegex(page, r'(?:src|href)="assets/')
        self.assertIn('src="/assets/studio.js?entry=zh&amp;', page)
        self.assertIn('href="#showcase"', page)
        self.assertIn('href="#windows"', page)
        self.assertIn('href="/zh/changelog/"', page)
        self.assertIn('<html lang="zh-Hans"', page)
        self.assertIn("<title>ErraSynth · 免费开源波表合成器</title>", page)
        self.assertIn('<meta name="description" content="ErraSynth 是免费开源的波表合成器', page)
        self.assertIn('data-en="Three wavetable oscillators', page)
        summary = page.split('<p class="hero-summary">', 1)[1].split("</p>", 1)[0]
        self.assertEqual(summary.count("<span"), 2)
        self.assertIn(">三个波表振荡器，十种效果器。</span>", summary)
        self.assertIn(">另有 1,616 个原厂预设可免费下载。</span>", summary)
        self.assertEqual(page.count('>下载慢可换下载源</label>'), 2)
        self.assertNotIn('>下载渠道</label>', page)
        self.assertIn('id="guide-link" href="/zh/guide/"', page)
        self.assertNotIn("Windows 版可选装", page)
        self.assertNotIn("The Windows synth offers", page)
        self.assertNotIn('<section id="listen"', page)
        self.assertFalse((dist / "zh/assets").exists())

    def test_private_stage_excludes_guides(self):
        dist = self.stage("beta")
        self.assertIn("Disallow: /", (dist / "robots.txt").read_text("utf8"))
        for path in ("guide", "zh", "assets/attack", "showcase", "assets/showcase", "changelog", "assets/releases.js", "assets/releases.css", "sitemap.xml"):
            self.assertFalse((dist / path).exists())
