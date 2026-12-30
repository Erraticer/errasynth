"""Offline checks for the opt-in Sessions collection. No release audio required."""
import hashlib
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import deploy
import factory_media as media


class FactoryTests(unittest.TestCase):
    def test_order_and_controls(self):
        for name in ("index.template.html", "index.html"):
            text = (Path(deploy.SITE) / name).read_text(encoding="utf-8")
            self.assertLess(text.index('id="showcase"'), text.index('id="sound-player"'))
            self.assertLess(text.index('id="sound-player"'), text.index('<section id="listen"'))
            self.assertLess(text.index('<section id="listen"'), text.index('<section id="sessions"'))
            self.assertLess(text.index('<section id="sessions"'), text.index('id="pages"'))
            self.assertLess(text.index("assets/solo/catalog.js"), text.index("assets/solo/solo.js"))
            self.assertIn('id="showcase-link" href="#showcase"', text)
            version = "{{FACTORY_REV}}" if name.endswith(".template.html") else media.catalog_revision()
            self.assertIn(media.CATALOG + "?v=" + version, text)
            self.assertIn("assets/solo/solo.js?v=sessions4", text)
            part = text.split('<section id="listen"', 1)[1].split("</section>", 1)[0]
            counts = ("{{SESSION_TOTAL}}", "{{SESSION_PREVIEW}}") if name.endswith(".template.html") else ("1,616", "1,196")
            for title in ("Factory presets", "原厂预设试听", "随机听", *counts, 'id="solo-search"'):
                self.assertIn(title, part)
            self.assertEqual(part.count('href="#sessions"'), 1)
            self.assertNotRegex(part.replace('href="#sessions"', ''), r"\b(?:autoplay|download|src|preload|href)\b")
            self.assertNotIn("optional Windows library", part)
            self.assertNotIn("Windows 可选音色库", part)

    def test_clip_format_and_source_range(self):
        proof = dict(start_frame=24000, stop_frame=120000, source_frames=144000,
                     frames=96000, channels=2, kbps=128, sample_rate=48000)
        self.assertEqual(media.RATE_COUNTS, {128: 1611, 192: 5})
        for rate in (128, 192):
            media.check_clip(dict(proof, kbps=rate))
            media.check_clip(dict(proof, kbps=rate, start_frame=0, frames=120000,
                                  source_frames=120000))
        for override in (dict(start_frame=-1), dict(start_frame=24000.0),
                         dict(stop_frame=24000, frames=0), dict(stop_frame=120001),
                         dict(start_frame=120000), dict(source_frames=119999),
                         dict(kbps=160), dict(channels=1), dict(sample_rate=44100)):
            with self.subTest(override=override), self.assertRaises(ValueError):
                media.check_clip({**proof, **override})

    def test_unknown_inputs_rejected(self):
        with tempfile.TemporaryDirectory() as d:
            folder = Path(d)
            (folder / "manifest.json").write_text("[]", encoding="utf8")
            with self.assertRaises(ValueError):
                media.load(folder)

    @patch.object(media, "REVISED", {"factory-sound-0-solo.mp3", "factory-sound-12-solo.mp3"})
    def test_one_public_file_per_row(self):
        with tempfile.TemporaryDirectory() as d:
            source, dest = Path(d) / "source", Path(d) / "dest"
            audio = source / "audio"
            audio.mkdir(parents=True)
            rows = []
            proofs = {}
            for i in range(73):
                file = f"factory-sound-{i}-solo.mp3"
                data = str(i).encode()
                (audio / file).write_bytes(data)
                rows.append(dict(name=f"Sound {i}", bpm=120, duration=3.0,
                                 type="Keys", style="House", file=file, wave=[50]*120))
                proofs[file] = dict(bytes=len(data), sha256=hashlib.sha256(data).hexdigest())
            (audio / "exclude.mp3").write_bytes(b"unlisted")
            names = [rows[i]["name"] for i in (72, 12, 4, 0, 1, 2, 3, 5, 6, 7, 8, 9)]
            with patch.object(media, "load", return_value=(rows, proofs)), patch.object(media, "read_picks", return_value=names):
                result = media.stage(source, dest)
                self.assertEqual(len(result), 76)
                self.assertEqual({p.name for p in (dest / "audio").iterdir()}, set(proofs))
                load = (dest / "catalog.js").read_text(encoding="utf8").split("=", 1)[1].strip()[:-1]
                data = json.loads(load)
                self.assertEqual(len(data["first"]), 12)
                self.assertEqual([r[0] for r in data["rows"]], [r["name"] for r in rows])
                self.assertEqual(data["picks"][:3], [[72, rows[72]["wave"]], [12, rows[12]["wave"]], [4]])
                self.assertEqual([rows[i[0]]["name"] for i in data["picks"]], names)
                wave = dest / "waves" / (data["waveBase"] + "-0.js")
                self.assertEqual(data["versions"], {
                    rows[0]["file"]: proofs[rows[0]["file"]]["sha256"][:12],
                    rows[12]["file"]: proofs[rows[12]["file"]]["sha256"][:12],
                    wave.name: hashlib.sha256(wave.read_bytes()).hexdigest()[:12],
                })
                (audio / rows[0]["file"]).write_bytes(b"!")
                with self.assertRaises(ValueError):
                    media.stage(source, Path(d) / "other")
                (audio / rows[0]["file"]).unlink()
                with self.assertRaises(OSError):
                    media.stage(source, Path(d) / "missing")


if __name__ == "__main__":
    unittest.main()
