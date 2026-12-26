"""Exercise a clean, writable Faust kit. Node.js 18+ and npm required."""
import argparse
from pathlib import Path
from html.parser import HTMLParser
import json
import shutil
import subprocess
import tempfile
from zipfile import ZipFile
from pack_module_kit import pack


class Links(HTMLParser):
    def __init__(self, root):
        super().__init__()
        self.root = root

    def handle_starttag(self, tag, attrs):
        link = dict(attrs).get("href")
        if link and not link.startswith("https://"):
            assert (self.root / link).exists(), link


def check_examples(faust):
    names = {"color_machine", "glitch_crush", "lofi_tape", "duck_shape", "Tidefold", "tide_teeth"}
    art = {"Tidefold/wet.png", "color_machine/color_machine.png", "glitch_crush/glitch_crush.png"}
    expected = {f"{n}/{n}{ext}" for n in names for ext in (".json", ".wasm", ".ui.json")} | art
    out = faust / "out"
    assert {p.name for p in (faust / "src").iterdir()} == {n + ".dsp" for n in names}
    assert {p.relative_to(out).as_posix() for p in out.rglob("*") if p.is_file()} == expected
    for name, style in (("Tidefold", "dynamics3"), ("tide_teeth", "combSpectrum")):
        ui = json.loads((out / name / (name + ".ui.json")).read_bytes())
        panel = ui["erraPanel"]
        assert panel["version"] == 1 and panel["style"] == style
        assert any(i.get("style") == style and i.get("viz") for i in panel["canvas"]["items"])
        items = ui["canvas"]["items"]
        assert items
        if name == "Tidefold":
            assert any(i.get("image") == "wet.png" for i in items)
            assert (out / name / "wet.png").read_bytes().startswith(b"\x89PNG\r\n\x1a\n")
    print("PASS six examples, native layouts, fallback canvases and artwork")


def test(offline_cache=None):
    with tempfile.TemporaryDirectory(prefix="Erra Faust 测试 ") as tmp:
        archive = Path(tmp) / "kit.zip"
        pack(archive, archive=True, offline_cache=offline_cache)
        with ZipFile(archive) as z:
            assert z.testzip() is None
            assert not any("/work/" in n or "/node_modules/" in n for n in z.namelist())
            z.extractall(tmp)
        root = Path(tmp) / "ModuleKit"
        Links(root).feed((root / "START_HERE.html").read_text(encoding="utf-8"))
        faust = root / "faust"
        check_examples(faust)
        work = faust / "work"
        assert (faust / "offline").is_dir() == bool(offline_cache)

        def check(*args):
            subprocess.run(args, cwd=faust, timeout=120, check=True)

        def call(action, name, success=True):
            result = subprocess.run(["node", "module.mjs", action, name], cwd=faust, timeout=100,
                                    capture_output=True, encoding="utf-8")
            obj = json.loads(result.stdout)
            assert obj["ok"] == success and (result.returncode == 0) == success, (name, result.stderr)
            print("PASS", action, name, "built" if success else "refused")
            return obj

        npm = [shutil.which("npm.cmd") or shutil.which("npm"), "ci", "--ignore-scripts", "--no-audit", "--no-fund"]
        if offline_cache:
            # An empty cache and an unreachable registry rule out a warm-cache pass.
            npm.extend(["--offline", "--cache", str(Path(tmp) / "empty cache"),
                        "--registry", "http://127.0.0.1:1"])
            lock = json.loads((faust / "package-lock.json").read_text(encoding="utf-8"))
            for name, entry in lock["packages"].items():
                if name:
                    assert entry["resolved"].startswith("file:offline/")
                    assert (faust / entry["resolved"][5:]).is_file()
            call("new", "no_deps")
            assert "--offline" in call("build", "no_deps", False)["error"]
        check(*npm)
        check("node", "build.mjs", "--check")
        check("node", "tools/render_check.mjs", "--all")
        for name in ("../outside", "con", "Glitch_Crush", "Tidefold", "tidefold", "TIDE_TEETH", "two words"):
            call("new", name, False)
        first = Path(call("new", "test_drive")["source"])
        assert first == work / "test_drive.dsp"
        assert not (faust / "src/test_drive.dsp").exists()
        original = first.read_bytes()
        call("new", "test_drive", False)
        assert first.read_bytes() == original
        a = call("build", "test_drive")
        previous = Path(a["wasm"]).read_bytes()
        assert a["installed"] is False and Path(a["metadata"]).is_file()
        b = call("build", "test_drive")
        assert a["folder"] != b["folder"]
        assert not (faust / "out/test_drive").exists()
        folders = set(work.iterdir())
        for code in ("process = ;", "process = _ <: _,_;", "process = _,*(100);",
                     "process = _,*(0.0/0.0);", "process = *(0);"):
            first.write_text(code, encoding="utf-8")
            call("build", "test_drive", False)
            assert set(work.iterdir()) == folders
            assert Path(a["wasm"]).read_bytes() == previous
        print("PASS clean kit, links, stereo checks, error handling, previous outputs preserved")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--offline-cache", type=Path, help="Exercise a bundled kit using a populated npm cache as packaging input")
    test(parser.parse_args().offline_cache)
