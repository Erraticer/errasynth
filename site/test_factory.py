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
            self.assertLess(text.index('<section id="listen"'), text.index('id="pages"'))
            self.assertLess(text.index("assets/solo/catalog.js"), text.index("assets/solo/solo.js"))
            self.assertIn('id="showcase-link" href="#showcase"', text)
            self.assertIn(media.CATALOG + "?v=" + media.MANIFEST[:12], text)
            part = text.split('<section id="listen"', 1)[1].split("</section>", 1)[0]
            for title in ("Factory presets", "原厂预设试听", "随机听", "1,616", "1,196", 'id="solo-search"'):
                self.assertIn(title, part)
            self.assertNotRegex(part, r"\b(?:autoplay|download|src|preload|href)\b")

    def test_unknown_inputs_rejected(self):
        with tempfile.TemporaryDirectory() as d:
            folder = Path(d)
            (folder / "manifest.json").write_text("[]", encoding="utf8")
            with self.assertRaises(ValueError):
                media.load(folder)

    def test_one_public_file_per_row(self):
        with tempfile.TemporaryDirectory() as d:
            source, dest = Path(d) / "source", Path(d) / "dest"
            audio = source / "audio"
            audio.mkdir(parents=True)
            rows = []
            proofs = {}
            for i in range(13):
                file = f"factory-sound-{i}-solo.mp3"
                data = str(i).encode()
                (audio / file).write_bytes(data)
                rows.append(dict(name=f"Sound {i}", bpm=120, duration=3.0,
                                 type="Keys", style="House", file=file, wave=[50]*120))
                proofs[file] = dict(bytes=len(data), sha256=hashlib.sha256(data).hexdigest())
            (audio / "exclude.mp3").write_bytes(b"unlisted")
            with patch.object(media, "load", return_value=(rows, proofs)):
                result = media.stage(source, dest)
                self.assertEqual(len(result), 15)
                self.assertEqual({p.name for p in (dest / "audio").iterdir()}, set(proofs))
                load = (dest / "catalog.js").read_text(encoding="utf8").split("=", 1)[1].strip()[:-1]
                self.assertEqual(len(json.loads(load)["first"]), 12)
                (audio / rows[0]["file"]).write_bytes(b"!")
                with self.assertRaises(ValueError):
                    media.stage(source, Path(d) / "other")
                (audio / rows[0]["file"]).unlink()
                with self.assertRaises(OSError):
                    media.stage(source, Path(d) / "missing")


if __name__ == "__main__":
    unittest.main()
