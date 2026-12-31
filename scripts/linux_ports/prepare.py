"""Prepare only pinned public build inputs, in a new disposable directory."""
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile

ROOT = Path(__file__).resolve().parents[2]
JUCE = "51a8a6d7aeae7326956d747737ccf1575e61e209"
JUCE_TREE = "6cfbb0e6fc79c37f1e7be0d31e62c7a810ae0737"
VITAL = "errasynth-vital-source-0.4.21.tar.gz"
VITAL_HASH = "c9c2db80bbce2b96e73db0eb1c35b8c5048bb89b6a9a625854aea8d7fd661e1b"
VITAL_TREE = "3b41a7e3aa822f93b11b8305d919dedbbd08158dcb7ad6a760f1f0673157170f"
WASM = {
    "x86_64": (62, 16079004, "23673625780d920fad2d39550b533484c811ae52ed03bdf81d3abc34f68cb7de"),
    "aarch64": (183, 13670280, "175662a9a198dd243b4e5119226ae5fd94d83c497740d7228433dc8f88b6c504"),
}


def require(ok, msg):
    if not ok:
        raise SystemExit(msg)


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def run(*args, **kw):
    subprocess.run(args, check=True, **kw)


def fetch(folder, name, size, digest, release):
    target = folder / name
    run("curl", "-q", "-fsSL", "--proto", "=https", "--retry", "3", "--max-time", "300",
        "--output", target, "https://github.com/" + release + "/" + name)
    require(target.stat().st_size == size and sha(target) == digest, "Bad asset: " + name)
    print("SHA256", digest, name, flush=True)
    return target


def extract(archive, dest, prefix, keep):
    with tarfile.open(archive) as tar:
        for entry in tar:
            if not entry.isfile() or not entry.name.startswith(prefix):
                continue
            path = entry.name[len(prefix):]
            if not keep(path):
                continue
            target = dest / path
            require(target.resolve().is_relative_to(dest.resolve()), "Bad member")
            target.parent.mkdir(parents=True, exist_ok=True)
            with tar.extractfile(entry) as source, target.open("xb") as output:
                shutil.copyfileobj(source, output)


def verify_elf(header, arch):
    require(header[:6] == b"\x7fELF\x02\x01" and int.from_bytes(header[18:20], "little")
            == WASM[arch][0], "Unexpected ELF architecture: expected " + arch)


def verify_library(path, arch):
    count = 0
    length = path.stat().st_size
    with path.open("rb") as f:
        require(f.read(8) == b"!<arch>\n", "Expected static Wasmtime archive")
        while h := f.read(60):
            require(len(h) == 60 and h[58:] == b"`\n", "Bad ar header")
            size = int(h[48:58])
            start = f.tell()
            require(0 <= size <= length - start, "Bad ar size")
            if h[:16].strip() not in (b"/", b"//", b"/SYM64/"):
                require(size >= 20, "Empty member")
                verify_elf(f.read(20), arch)
                count += 1
            f.seek(start + size + size % 2)
        require(count and f.tell() == length, "Empty or incomplete ar")
    print("Wasmtime ELF64", arch, count, "objects", flush=True)


def vital(work):
    archive = fetch(work, VITAL, 9752173, VITAL_HASH, "Erraticer/errasynth/releases/download/v0.4.21")
    src, dst = work / "origin", work / "vital"
    extract(archive, src, "errasynth-vital-source-0.4.21/vital-src/",
            lambda f: f.startswith(("src/", "third_party/json/", "third_party/kissfft/",
                                    "third_party/concurrentqueue/")))
    env = dict(os.environ, VITAL_SRC=str(src), VITAL_DST=str(dst))
    for args in (["--verify-snapshot"], ["--check"], []):
        run("bash", ROOT / "scripts/setup-vital.sh", *args, env=env)
    files = sorted(p.relative_to(dst).as_posix() for p in dst.rglob("*")
                   if p.is_file() and not p.name.endswith(".orig"))
    manifest = "".join(sha(dst / f) + " *" + f + "\n" for f in files)
    digest = hashlib.sha256(manifest.encode()).hexdigest()
    print("Vital patched", len(files), digest, flush=True)
    require(len(files) == 444 and digest == VITAL_TREE, "Unexpected patched engine")
    phaser = (dst / "src/synthesis/filters/phaser_filter.h").read_text()
    require(phaser.count('#include "futils.h"') == 1, "Expected PR #7 exactly once")


def juce(work):
    repo = work / "JUCE"
    run("git", "init", "-q", repo)
    git = ["git", "-C", repo, "-c", "core.autocrlf=false"]
    run(*git, "fetch", "-q", "--depth=1", "--no-tags", "https://github.com/juce-framework/JUCE.git", JUCE)
    run(*git, "checkout", "-q", "--detach", JUCE)
    run(*git, "apply", "--index", "--whitespace=nowarn", ROOT / "patches/juce-errasynth.patch")
    tree = subprocess.check_output([*git, "write-tree"], text=True).strip()
    require(tree == JUCE_TREE, "Unexpected JUCE tree")
    print("JUCE patched", tree, flush=True)


def wasmtime(work, arch):
    name = "wasmtime-v49.0.1-" + arch + "-linux-c-api.tar.xz"
    _, size, digest = WASM[arch]
    archive = fetch(work, name, size, digest, "bytecodealliance/wasmtime/releases/download/v49.0.1")
    dest = work / "wasmtime"
    extract(archive, dest, name[:-7] + "/", lambda f: f.startswith("include/") or f == "lib/libwasmtime.a")
    require("#define WASMTIME_FEATURE_CRANELIFT" in (dest / "include/wasmtime/conf.h").read_text(),
            "Full Wasmtime required")
    verify_library(dest / "lib/libwasmtime.a", arch)


if __name__ == "__main__":
    arch = sys.argv[1]
    require(arch in WASM and os.uname().sysname == "Linux" and os.uname().machine == arch, "Not native")
    work = Path(sys.argv[2]).resolve()
    work.mkdir()
    vital(work)
    juce(work)
    wasmtime(work, arch)
