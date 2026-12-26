"""Build the Linux instrument in a new directory. No install or publication."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import shutil
import shlex
import subprocess
import sys
import tarfile
import tempfile

SRC = Path(__file__).resolve().parents[1]
JUCE = "51a8a6d7aeae7326956d747737ccf1575e61e209"
VITAL = "errasynth-vital-source-0.4.21.tar.gz"
WASM = "wasmtime-v49.0.1-x86_64-linux-c-api.tar.xz"
INPUTS = {
    VITAL: ("https://github.com/Erraticer/errasynth/releases/download/v0.4.21/",
            9752173, "c9c2db80bbce2b96e73db0eb1c35b8c5048bb89b6a9a625854aea8d7fd661e1b"),
    WASM: ("https://github.com/bytecodealliance/wasmtime/releases/download/v49.0.1/",
           16079004, "23673625780d920fad2d39550b533484c811ae52ed03bdf81d3abc34f68cb7de"),
}
PATCHES = {
    "juce-errasynth": "4d7795abd477e9298494dabba30592811d891a6a99525c7e1285c11aa2729854",
    "vital-errasynth": "c6f5e68575659fb099d659bb4b717befd61afcbe27cc5f0bdc173bd82e6a969a",
    "vital-linux": "d4830de9a5af9aab20dcae795388a1cfba39458ecfa1a2eed0a4220c61c12bde",
}


def require(ok, reason):
    if not ok:
        raise RuntimeError(reason)


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def run(*args, cwd=SRC):
    print("+", *args, flush=True)
    subprocess.run(args, cwd=cwd, check=True)


def acquire(name, work, cache):
    url, size, digest = INPUTS[name]
    path = (cache or work) / name
    if cache is None:
        curl = ["curl", "-q", "-fsSL", "--proto", "=https", "--proto-redir", "=https",
                "--connect-timeout", "20", "--max-time", "90"]
        result = subprocess.run([*curl, url + name, "-o", path])
        if result.returncode == 28:
            # A slow single stream may time out. Discard partial data and verify every range.
            print("Retrying with HTTP ranges", name, flush=True)
            with path.open("wb") as f:
                for start in range(0, size, 524288):
                    end = min(size, start + 524288) - 1
                    block = work / "download.part"
                    code = subprocess.check_output([*curl, "-r", f"{start}-{end}", "-o", block,
                                                    "-w", "%{http_code}", url + name])
                    require(code == b"206" and block.stat().st_size == end - start + 1,
                            "Invalid range response")
                    f.write(block.read_bytes())
                    block.unlink()
        else:
            result.check_returncode()
    require(path.is_file() and not path.is_symlink() and path.stat().st_size == size
            and sha(path) == digest, "Missing or altered input: " + name)
    print("SHA256", digest, name, flush=True)
    return path


def unpack(archive, dest, prefix, allowed):
    with tarfile.open(archive) as tf:
        for item in tf:
            if item.isdir() or not item.name.startswith(prefix):
                continue
            rel = item.name[len(prefix):]
            if not allowed(rel):
                continue
            require(item.isfile() and not set(rel.split("/")) & {"", ".", ".."}
                    and "\\" not in rel and ":" not in rel, "Unexpected archive entry")
            target = dest / rel
            target.parent.mkdir(parents=True, exist_ok=True)
            with tf.extractfile(item) as src, target.open("xb") as out:
                shutil.copyfileobj(src, out)


def elf64_x86(header):
    return header[:6] == b"\x7fELF\x02\x01" and header[18:20] == b"\x3e\x00"


def verify_static(lib):
    count = 0
    with lib.open("rb") as f:
        require(f.read(8) == b"!<arch>\n", "Expected a static ar archive")
        while header := f.read(60):
            require(len(header) == 60 and header[58:] == b"`\n", "Malformed ar member")
            size = int(header[48:58])
            pos = f.tell()
            require(pos + size <= lib.stat().st_size, "Truncated ar member")
            if header[:16].strip() not in (b"/", b"//", b"/SYM64/"):
                require(size >= 20 and elf64_x86(f.read(20)), "Expected Linux x86_64 object")
                count += 1
            f.seek(pos + size + size % 2)
    require(count, "Empty archive")
    print("ELF64 x86_64 objects", count, flush=True)


def prepare(work, cache, mark):
    patches = {}
    for name, digest in PATCHES.items():
        p = SRC / "patches" / (name + ".patch")
        require(sha(p) == digest, "Patch mismatch: " + name)
        patches[name] = p
    mark("wasmtime")
    wasm = work / "wasmtime"
    unpack(acquire(WASM, work, cache), wasm, WASM[:-7] + "/",
           lambda r: r.startswith("include/") or r in ("lib/libwasmtime.a", "LICENSE"))
    require(b'#define WASMTIME_VERSION "49.0.1"' in (wasm / "include/wasmtime.h").read_bytes()
            and b"#define WASMTIME_FEATURE_CRANELIFT" in (wasm / "include/wasmtime/conf.h").read_bytes(),
            "Expected Wasmtime 49.0.1 with Cranelift")
    verify_static(wasm / "lib/libwasmtime.a")
    require(sha(wasm / "lib/libwasmtime.a") == "37db3d72502a3a17709844415f37e9a690a1c7a57ac2f21a1ac2615925a9d41c",
            "Linux static library mismatch")
    if os.environ.get("ERRA_PATCHED_SOURCE"):
        mark("paired-source")
        supplied = Path(os.environ["ERRA_PATCHED_SOURCE"]).resolve(strict=True)
        require(not (SRC / ".git").exists(), "Use paired extracted sources in a new directory")
        rev = (SRC / "SOURCE_REVISION").read_text().strip()
        require(len(rev) == 40 and (supplied / "SOURCE_REVISION").read_text().strip() == rev,
                "Mismatched project and dependencies")
        for base in (SRC, supplied):
            run("sha256sum", "--check", "--quiet", "SHA256SUMS", cwd=base)
        for folder in ("JUCE", "vital"):
            shutil.copytree(supplied / folder, work / folder)
        return work / "JUCE", work / "vital", wasm
    mark("vital")
    vital = work / "vital"
    unpack(acquire(VITAL, work, cache), vital, "errasynth-vital-source-0.4.21/vital-src/",
           lambda r: r.startswith(("src/", "third_party/json/", "third_party/concurrentqueue/",
                                    "third_party/kissfft/")) or r in ("LICENSE", "README.md"))
    # The release contains original sources plus a separate 0.4.21 patch.
    # Keep the no-op blank line as context so git does not anchor the hunk at EOF.
    delta = patches["vital-errasynth"].read_bytes()
    tail = b'         current_size = upsampled_size;\n       }\n-\n+\n@@ -261,95 +262,822 @@'
    require(delta.count(tail) == 1, "Unexpected Sample patch context")
    delta = delta.replace(tail, tail.replace(b'\n-\n+\n', b'\n \n'))
    run("git", "init", "-q", vital)
    apply = ["git", "-c", "core.autocrlf=false", "apply", "--no-index", "--whitespace=nowarn"]
    subprocess.run([*apply, "-"], input=delta, cwd=vital, check=True)
    run(*apply, patches["vital-linux"], cwd=vital)
    engine = {p.relative_to(vital).as_posix(): sha(p) for sub in ("src", "third_party")
              for p in (vital / sub).rglob("*") if p.is_file()}
    fingerprint = hashlib.sha256(json.dumps(engine, sort_keys=True, separators=(",", ":")).encode()).hexdigest()
    require(fingerprint == "e9af8ff8edf93745833c664fed1c43f9dfea8f8bb906a78fb877597194dfa4e7",
            "Patched Vital inventory mismatch")
    print("Verified", len(engine), "engine files", fingerprint, flush=True)
    mark("juce")
    juce = work / "JUCE"
    origin = cache / "JUCE" if cache else "https://github.com/juce-framework/JUCE.git"
    if cache:
        require(origin.is_dir(), "Offline cache needs a JUCE Git repository")
    run("git", "init", "-q", juce)
    run("git", "-c", "protocol.allow=never", "-c",
        "protocol." + ("file" if cache else "https") + ".allow=always",
        "fetch", "--depth=1", "--no-tags", origin, JUCE, cwd=juce)
    run("git", "-c", "core.autocrlf=false", "checkout", "-q", "--detach", JUCE, cwd=juce)
    run("git", "-c", "core.autocrlf=false", "apply", patches["juce-errasynth"], cwd=juce)
    return juce, vital, wasm


def build(work, deps, args, mark, report):
    juce, vital, wasm = deps
    build_dir = work / "build"
    mark("configure")
    run("cmake", "-S", SRC, "-B", build_dir, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
        "-DJUCE_PATH=" + str(juce), "-DVITAL_SRC=" + str(vital), "-DERRA_WASMTIME_DIR=" + str(wasm),
        "-DCMAKE_CXX_FLAGS=" + " ".join(shlex.quote("-ffile-prefix-map=" + str(path) + "=" + tag)
                                        for path, tag in ((SRC, "/src/ErraSynth"), (work, "/src/build"))),
        "-DPython3_EXECUTABLE=" + sys.executable, "-DERRA_FX_PLUGIN=OFF", "-DERRA_FX_PROBE=OFF")
    for fmt in (["Standalone", "VST3"] if args.vst3 else ["Standalone"]):
        mark("build-" + fmt)
        run("cmake", "--build", build_dir, "--target", "ErraSynth_" + fmt, "--parallel", str(args.jobs))
        mark("inspect-" + fmt)
        directory = build_dir / "ErraSynth_artefacts/Release" / fmt
        path = directory / ("ErraSynth" if fmt == "Standalone" else
                            "ErraSynth.vst3/Contents/x86_64-linux/ErraSynth.so")
        with path.open("rb") as f:
            require(elf64_x86(f.read(20)), "Wrong output architecture")
        if fmt == "Standalone":
            require(os.access(path, os.X_OK), "Not executable")
        dynamic = subprocess.check_output(["readelf", "-d", path], text=True)
        require("libwasmtime.so" not in dynamic and "onnxruntime" not in dynamic, "Unexpected shared runtime")
        report[fmt] = {"path": str(path.relative_to(work)), "sha256": sha(path), "bytes": path.stat().st_size}
        print(fmt, report[fmt], flush=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--cache", type=Path, help="Strictly offline JUCE Git repo and two archives")
    ap.add_argument("--output", type=Path, default=Path.cwd())
    ap.add_argument("--prepare-only", action="store_true")
    ap.add_argument("--vst3", action="store_true", help="Also build VST3 after Standalone")
    ap.add_argument("--jobs", type=int, choices=(1, 2, 3, 4), default=2)
    args = ap.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix="erra-linux-", dir=args.output.resolve()))
    print("Work:", work, flush=True)
    report = {"platform": platform.platform(), "machine": platform.machine(), "status": "failed",
              "display": "not_tested", "audio": "not_tested", "host": "not_tested"}

    def mark(stage):
        report["stage"] = stage
        (work / "status.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
        print("Stage:", stage, flush=True)

    try:
        mark("preflight")
        os.environ.update(GIT_TERMINAL_PROMPT="0", CMAKE_BUILD_PARALLEL_LEVEL=str(args.jobs))
        run("git", "--version")
        if not args.prepare_only:
            require(sys.platform == "linux" and platform.machine() == "x86_64", "Native Linux x86_64 required")
            for tool in ("cmake", "ninja", os.environ.get("CXX", "c++"), "readelf"):
                run(tool, "--version")
            print("Distribution:", platform.freedesktop_os_release().get("PRETTY_NAME"), flush=True)
            run("pkg-config", "--modversion", "alsa", "freetype2", "fontconfig", "gl", "x11",
                "xcomposite", "xcursor", "xext", "xinerama", "xrandr", "xrender")
        mark("patches")
        deps = prepare(work, args.cache.resolve() if args.cache else None, mark)
        if not args.prepare_only:
            build(work, deps, args, mark, report)
        report["status"] = "inputs_verified" if args.prepare_only else "built"
        mark("complete")
    except Exception as error:
        report["error"] = type(error).__name__
        mark(report["stage"])
        raise


if __name__ == "__main__":
    main()
