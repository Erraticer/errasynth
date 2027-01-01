"""Verify this build's tar in a new read-only location. Run via pilot.sh."""
import hashlib
import json
import os
from pathlib import Path
import re
import stat
import subprocess as sp
import sys
import tarfile
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import linux_smoke as smoke
from linux_smoke import require


def sha(file):
    with file.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def unpack(delivery, dest):
    tar, = delivery.glob("*.tar.gz")
    digest = sha(tar)
    require((delivery / "SHA256SUMS").read_text().strip() == digest + "  " + tar.name, "archive_sha")
    base = tar.name[:-7]
    require(re.fullmatch("ErraSynth-" + re.escape(smoke.VERSION) + r"-Linux-x86_64-pilot-[a-f0-9]{10}", base), "archive_name")
    dest.mkdir()
    with tarfile.open(tar) as bundle:
        for member in bundle:
            name = member.name
            require(name.startswith(base + "/") and member.isfile() and "\\" not in name
                    and not set(name.split("/")) & {"", ".", ".."}, "archive_member")
            exe = name.endswith(("/Standalone/ErraSynth", "/ErraSynth.so"))
            require(member.mode == (0o755 if exe else 0o644), "archive_mode")
            require(not name.lower().endswith((".dll", ".exe", ".onnx", ".ttf", ".otf", ".errasynth",
                                               ".fxp", ".vital", ".tgz")), "extra_payload")
            bundle.extract(member, dest, filter="data")
            require(stat.S_IMODE((dest / name).stat().st_mode) == (0o755 if exe else 0o644), "extracted_mode")
    root = dest / base
    files = {p.relative_to(root).as_posix(): sha(p) for p in root.rglob("*") if p.is_file()}
    files.pop("SHA256SUMS")
    expected = "".join(value + "  " + key + "\n" for key, value in sorted(files.items()))
    require(expected == (root / "SHA256SUMS").read_text(), "contents_sha")
    require(all("licences/" + k in files for k in (
        "LICENSE", "LICENSE-AGPL-3.0.txt", "JUCE/LICENSE.md", "vital/LICENSE",
        "VST3_SDK/LICENSE.txt", "third_party/wasmtime/LICENSE", "resources/fonts/OFL.txt",
        "resources/fonts/Apache-2.0.txt")), "licences")
    resources = "VST3/ErraSynth.vst3/Contents/Resources/"
    for prefix, count in [("Modules/", 21), ("AgentBridge/", 5)]:
        def group(top):
            return {k[len(top):]: v for k, v in files.items() if k.startswith(top + prefix)}
        a, b = group("Standalone/"), group(resources)
        require(a == b and len(a) == count, "format_resources")
    return root, {"archive_sha256": digest, "payload_files": len(files), "modules_per_format": 21,
                  "bridge_files_per_format": 5, "skins": 4, "font_files_embedded": 6}


def elf(path):
    def read(*args):
        return sp.check_output(args, env=dict(os.environ, LC_ALL="C"), text=True)
    linked = read("ldd", path)
    dynamic = read("readelf", "-d", path)
    require("not found" not in linked and "/home/" not in linked and "/tmp/" not in linked
            and "RPATH" not in dynamic and "RUNPATH" not in dynamic, "non_system_dependencies")
    require("Shared library: [libcurl.so.4]" in dynamic, "curl_not_linked")
    symbols = read("readelf", "--wide", "--dyn-syms", path)
    require("curl_easy_init" in symbols and "curl_easy_setopt" in symbols, "curl_not_compiled")
    versions = read("readelf", "--version-info", path)
    tags = {}
    for kind in ("GLIBC", "GLIBCXX", "CXXABI"):
        found = re.findall(r"\b" + kind + r"_([0-9]+(?:\.[0-9]+)+)", versions)
        tags[kind] = max(found, key=lambda v: tuple(map(int, v.split("."))), default=None)
    isa = re.findall(r"x86 ISA needed: ([a-zA-Z0-9_, -]+)", read("readelf", "-n", path))
    return dict(curl_linked=True, needed=re.findall(r"\(NEEDED\).*?\[(.*?)\]", dynamic), max_version=tags, isa_note=isa,
                sha256=sha(path))


def main():
    require(os.geteuid() != 0, "use_unprivileged_user")
    for hidden in sys.argv[2:]:
        require(not os.access(hidden, os.X_OK), "development_directory_visible")
    os.environ.update(ERRA_SMOKE_NULL_PCM="1", LIBGL_ALWAYS_SOFTWARE="1",
                      ERRA_SMOKE_HOST=str(HERE / "player"))
    def mark(name):
        print("portable", name, flush=True)
    mark("extract")
    root, report = unpack(Path(sys.argv[1]), HERE / "解压 pilot")
    report["source_build_inaccessible"] = len(sys.argv) == 4
    for p in [*root.rglob("*"), root]:
        p.chmod(p.stat().st_mode & ~0o222)
        require(not os.access(p, os.W_OK), "writable_install")
    for name, rel in smoke.ARTIFACTS.items():
        path = root / rel.relative_to(smoke.RELEASE)
        mark(name)
        report[name] = elf(path)
        with tempfile.TemporaryDirectory(prefix="测试 HOME ", dir=HERE) as tmp, \
                (HERE / (name + ".log")).open("w+b") as log:
            home = Path(tmp)
            env = smoke.environment(home)
            if name == "Standalone":
                result = smoke.standalone(path, path.parent/"AgentBridge", home, env, log, mark, installed=True)
            else:
                result = smoke.vst3(path, None, home, env, log, mark)
                modules = path.parents[1] / "Resources/Modules"
                sp.run([HERE/"tide", modules], cwd=home, env=env, check=True, timeout=120)
                result["module_dsp"] = "TideCheck_from_bundle"
            report[name].update(result)
    mark("packaged_session_reopen")
    import sessions
    report["sessions"] = sessions.exercise(root, smoke)
    sp.run(["sha256sum", "-c", "--quiet", "SHA256SUMS"], cwd=root, check=True)
    report.update(status="passed", read_only=True, display="Xvfb", physical_audio="pending",
                  real_daw="pending", native_wayland="not_tested")
    print(json.dumps(report, sort_keys=True), flush=True)
    (HERE / "portable.json").write_text(json.dumps(report, indent=2) + "\n")


if __name__ == "__main__":
    main()
