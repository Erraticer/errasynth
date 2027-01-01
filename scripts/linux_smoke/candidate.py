"""Package only the two Linux instrument binaries that passed the isolated tests."""
import hashlib
import io
import json
import math
import re
import subprocess
import sys
import tarfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
SRC = HERE.parents[1]
sys.path.insert(0, str(HERE))
import linux_smoke as check


def sha(data):
    return hashlib.sha256(data).hexdigest()


def verify_skins(data):
    for name in ("NeuLight", "Graphite", "Mist", "Porcelain"):
        folder = "resources/skins" if name == "NeuLight" else "installer/Skins"
        theme = (SRC / folder / (name + ".erratheme")).read_bytes()
        check.require(len(theme) > 32 and theme in data, "missing embedded skin: " + name)


def factory(root):
    # Restrict the validation archive to the public release's six named modules.
    data = {}
    for name in ("color_machine", "duck_shape", "glitch_crush", "lofi_tape", "Tidefold", "tide_teeth"):
        files = [name + ext for ext in (".wasm", ".json", ".ui.json")]
        if name in ("color_machine", "glitch_crush"):
            files.append(name + ".png")
        if name == "Tidefold":
            files.append("wet.png")
        directory = root / name
        check.require(name in {f.name for f in root.iterdir()} and directory.resolve() == directory,
                      "module directory spelling or link: " + name)
        for leaf in files:
            src = directory / leaf
            check.require(leaf in {p.name for p in directory.iterdir()} and src.is_file()
                          and src.resolve() == src, "missing module file: " + leaf)
            blob = src.read_bytes()
            if leaf.endswith(".wasm"):
                check.require(blob.startswith(b"\x00asm\x01\x00\x00\x00"), "invalid module: " + name)
            elif leaf.endswith(".png"):
                check.require(blob.startswith(b"\x89PNG\r\n\x1a\n"), "invalid image: " + leaf)
            else:
                meta = json.loads(blob.decode("utf-8-sig"))
                if leaf.endswith(".ui.json") and name in ("Tidefold", "tide_teeth"):
                    panel = meta["erraPanel"]
                    style = "dynamics3" if name == "Tidefold" else "combSpectrum"
                    check.require(panel["version"] == 1 and panel["style"] == style, "wrong panel: " + name)
            data[name + "/" + leaf] = blob
    return data


def package(run, report, dest, revision):
    require = check.require
    build = json.loads((run / "status.json").read_bytes())
    smoke = json.loads(report.read_bytes())
    require(re.fullmatch("[0-9a-f]{40}", revision) and build["status"] == "built"
            and build["machine"] == "x86_64" and smoke["result"] == "passed"
            and smoke["full_build_complete"] and smoke["version"] == check.VERSION, "incomplete")
    app, plugin = smoke["Standalone"], smoke["VST3"]
    peaks = plugin["midi_peaks"]
    ratios = plugin.get("five_ratios_44100_2x", [])
    require(isinstance(ratios, list) and len(ratios) == 5
            and all(type(x) in (int, float) and math.isfinite(x) and 0 <= x < 2.0 for x in ratios),
            "missing or failed five-instance audio")
    require(app["utf8_preset"] == "restored" and math.isfinite(app["offline_peak"])
            and app["offline_peak"] > 1e-5 and plugin["cid"] == check.CID
            and len(peaks) == 2 and all(math.isfinite(p) and p > 1e-5 for p in peaks)
            and plugin["macro1_restored"] == 0.625 and 256 <= plugin["state_bytes"] <= 134217728,
            "missing host evidence")
    require(app.get("bridge") == "hello_and_guides", "missing bridge handshake")
    payload = {}
    for folder in ("Standalone", "VST3/ErraSynth.vst3/Contents/Resources"):
        parent = run / "staged" / folder
        parent.mkdir(parents=True)
        bridge = parent / "AgentBridge"
        check.stage(SRC, bridge)
        for f in bridge.rglob("*"):
            if f.is_file():
                payload[folder + "/AgentBridge/" + f.relative_to(bridge).as_posix()] = f.read_bytes()
    modules = factory(SRC / "faust/out")
    for path, blob in modules.items():
        for folder in ("Standalone/Modules/", "VST3/ErraSynth.vst3/Contents/Resources/Modules/"):
            payload[folder + path] = blob
    for kind in check.ARTIFACTS:
        binary = check.artifact(run, build, kind)
        data = binary.read_bytes()
        verify_skins(data)
        for face in ("Lato-Regular.ttf", "Lato-Bold.ttf", "Lato-Light.ttf", "Montserrat-Light.otf",
                     "Montserrat-Regular.ttf", "DroidSansMono.ttf"):
            require((SRC / "resources/fonts" / face).read_bytes() in data, "missing font: " + face)
        require(b"MiSansLatin" not in data and b"MiSans-LICENSE" not in data, "unexpected legacy font")
        require(smoke[kind]["result"] == "passed" and sha(data) == smoke[kind]["sha256"], "binary changed")
        payload[binary.relative_to(run / check.RELEASE).as_posix()] = data
        if kind == "VST3":
            check.metadata(binary)
            info = binary.parents[1] / "Resources/moduleinfo.json"
            require(info.resolve() == info, "unexpected metadata path")
            payload[info.relative_to(run / check.RELEASE).as_posix()] = info.read_bytes()
    for name in ("LICENSE", "LICENSE-AGPL-3.0.txt", "NOTICE.md", "resources/fonts/OFL.txt",
                 "resources/fonts/Apache-2.0.txt",
                 "third_party/wasmtime/LICENSE", "Source/third_party/zstd/LICENSE",
                 "Source/third_party/zstd/ZSTD_LICENSE"):
        payload["licences/" + name] = (SRC / name).read_bytes()
    payload["licences/OFL-1.1.txt"] = payload["licences/resources/fonts/OFL.txt"]
    sdk = "JUCE/modules/juce_audio_processors/format_types/VST3_SDK/"
    for part in ("", "base/", "pluginterfaces/", "public.sdk/"):
        leaf = part + "LICENSE.txt"
        payload["licences/VST3_SDK/" + leaf] = (run / sdk / leaf).read_bytes()
    for name in ("JUCE/LICENSE.md", "vital/LICENSE", "vital/third_party/concurrentqueue/LICENSE.md",
                 "vital/third_party/kissfft/COPYING", "vital/third_party/kissfft/LICENSES/BSD-3-Clause",
                 "vital/third_party/kissfft/LICENSES/Unlicense"):
        payload["licences/" + name] = (run / name).read_bytes()
    # Retain upstream notices alongside the Linux-specific attribution.
    payload["licences/LINUX_NOTICES.md"] = (SRC / "docs/LINUX_NOTICES.md").read_bytes()
    for name in ("STK-4.3.md", "LGPL-2.1.txt", "Faust-exception.txt", "MIT-modules.txt"):
        payload["licences/modules/" + name] = (HERE / "notices" / name).read_bytes()
    text = (run / "vital/third_party/json/json.h").read_bytes().split(b"*/", 1)[0]
    require(b"Permission is hereby" in text and b"SOFTWARE." in text, "JSON notice")
    payload["licences/nlohmann-json-MIT.txt"] = text[2:].strip() + b"\n"
    for entry in ("juce_audio_formats/codecs/flac/Flac Licence.txt",
                  "juce_audio_formats/codecs/oggvorbis/Ogg Vorbis Licence.txt",
                  "juce_audio_formats/codecs/oggvorbis/libvorbis-1.3.7/COPYING",
                  "juce_audio_processors/format_types/LV2_SDK/lv2/COPYING",
                  "juce_graphics/fonts/harfbuzz/COPYING", "juce_graphics/unicode/sheenbidi/LICENSE",
                  "juce_graphics/image_formats/jpglib/README", "juce_graphics/image_formats/pnglib/LICENSE",
                  "juce_core/zip/zlib/README"):
        key = "JUCE/modules/" + entry
        payload["licences/" + key] = (run / key).read_bytes()
    for name in ("TIDE-NOTICE.md", "WASMTIME-SOURCE.md", "WASMTIME-DEPENDENCIES.txt",
                 "WASMTIME-VENDOR.tsv", "rebuild-wasmtime.sh"):
        payload["licences/supplement/" + name] = (HERE / "notices" / "supplement" / name).read_bytes()
    payload["SOURCE_REVISION"] = (revision + "\n").encode()
    payload["README.zh-CN.md"] = (SRC / "docs/LINUX_ZH.md").read_text(encoding="utf8").replace("@REV@", revision).encode()
    payload["SOURCE.md"] = (SRC / "docs/LINUX_FIRST.md").read_text(encoding="utf8").replace("@REV@", revision).encode()
    payload["LINUX_FIRST.md"] = payload["SOURCE.md"]
    payload["LINUX_NOTICES.md"] = payload["licences/LINUX_NOTICES.md"]
    payload["README.md"] = (HERE / "VOLUNTEER.md").read_text(encoding="utf8").replace("@REV@", revision).encode()
    proof = dict(factory_files_per_format=len(modules), embedded_skins=["NeuLight", "Graphite", "Mist", "Porcelain"], commit=revision, version=check.VERSION, midi_peaks=peaks, state_bytes=plugin["state_bytes"],
                 macro1_restored=0.625, standalone_isolated_peak=app["offline_peak"], sample_rate=48000,
                 block_size=512, five_instance=dict(sample_rate=44100, block_size=1024, oversampling=2,
                                                    boundary_ratios=ratios),
                 bridge=app["bridge"], physical_audio="pending", real_daw="pending", native_wayland="pending")
    payload["verification.json"] = json.dumps(proof, indent=2).encode()
    # Fail closed on embedded runner directories, including source, HOME and temporary test roots.
    for blob in payload.values():
        for prefix in (SRC, run.parent, Path.home()):
            require(str(prefix).encode() not in blob, "build_path_in_product")
    payload["SHA256SUMS"] = "".join(sha(data)+"  "+path+"\n" for path,data in sorted(payload.items())).encode()
    name = "ErraSynth-" + check.VERSION + "-Linux-x86_64-pilot-" + revision[:10]
    dest.mkdir()
    archive = dest / (name + ".tar.gz")
    with tarfile.open(archive, "w:gz", compresslevel=5) as tar:
        for path, data in sorted(payload.items()):
            entry = tarfile.TarInfo(name + "/" + path)
            entry.size = len(data)
            entry.mode = 0o755 if path == "Standalone/ErraSynth" or path.endswith(".so") else 0o644
            tar.addfile(entry, io.BytesIO(data))
    with tarfile.open(archive) as tar:
        for entry in tar:
            key = entry.name[len(name)+1:]
            require(entry.isfile() and tar.extractfile(entry).read() == payload.pop(key), "archive mismatch")
            if key == "Standalone/ErraSynth" or key.endswith(".so"):
                require(entry.mode == 0o755, "missing executable permission")
        require(not payload, "missing archive entries")
    digest = sha(archive.read_bytes())
    (dest / "SHA256SUMS").write_text(digest + "  " + archive.name + "\n", encoding="ascii")
    print("Linux candidate SHA256", digest, archive.name)
    print(json.dumps(proof))


if __name__ == "__main__":
    root = Path(sys.argv[1]).resolve()
    revision = (subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=SRC, text=True).strip()
                if (SRC / ".git").exists() else (SRC / "SOURCE_REVISION").read_text().strip())
    check.require(revision == sys.argv[2], "wrong revision")
    run, = root.glob("erra-linux-*/status.json")
    report, = root.glob("linux-smoke-*/summary.json")
    package(run.parent, report, root / "deliver", revision)
