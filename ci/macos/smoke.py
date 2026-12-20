"""Public, pinned ErraSynth 0.4.15 macOS smoke test. No checkout action or artifacts."""
import hashlib
import json
import os
import platform
import shutil
import subprocess
import sys
import tarfile
from pathlib import Path

BASE = "f877c0d6b1e190b5e8f37360b784ccb8b6e3f45b"
JUCE = "51a8a6d7aeae7326956d747737ccf1575e61e209"
PATCH = "7afa2317521249f2d53dd74eae2181edd0dce9a3e14749fb8501b7bcc68b9bb7"
VITAL = ("https://github.com/Erraticer/errasynth/releases/download/v0.4.15/errasynth-vital-source-0.4.15.tar.gz",
         9743863, "5dc413210b08af546e1b7ead03400aac5f99edd416eafc1c510e9647a6153434")
ARM = ("https://github.com/bytecodealliance/wasmtime/releases/download/v49.0.1/wasmtime-v49.0.1-aarch64-macos-c-api.tar.xz",
       13008128, "5dd2eb69091572ff7d6cda38810dc63abd779e7de00025978541578931056de3")
MODES = {"solo": [], "both": ["--fx"], "both-probes": ["--fx", "--probes"]}
EXPECTED = "ac5f4dae816919d2fb17b4164f1919126013193e3a4c313280ed60e0e1dfeb7e"


def check(ok, reason):
    if not ok:
        raise RuntimeError(reason)


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def cmd(*args):
    subprocess.run(args, check=True, timeout=10800)


def fetch_tree(folder, repo, rev):
    cmd("git", "init", "-q", folder)
    git = ["git", "-C", folder, "-c", "core.autocrlf=false"]
    cmd(*git, "fetch", "--no-tags", "--depth=1", "https://github.com/" + repo + ".git", rev)
    cmd(*git, "checkout", "-q", "--detach", rev)
    check(subprocess.check_output([*git, "rev-parse", "HEAD"]).decode().strip() == rev, "revision")


def download(dest, spec):
    url, size, digest = spec
    cmd("curl", "-q", "-fsSL", "--proto", "=https", "--proto-redir", "=https",
        "--max-time", "600", "--retry", "2", "--output", dest, url)
    check(dest.stat().st_size == size and sha(dest) == digest, "release asset")


def extract_vital(archive, dst, patch):
    prefix = "errasynth-vital-source-0.4.15/"
    with tarfile.open(archive, "r:gz") as tf:
        released = tf.extractfile(prefix + "patches/vital-errasynth.patch").read()
        check(released == patch.read_bytes(), "release patch mismatch")
        for item in tf:
            if not item.name.startswith(prefix + "vital-src/") or item.isdir():
                continue
            rel = item.name[len(prefix + "vital-src/"):]
            if not (rel.startswith(("src/", "third_party/json/", "third_party/concurrentqueue/",
                                    "third_party/kissfft/")) or rel in ("LICENSE", "README.md")):
                continue
            check(item.isfile() and ".." not in rel.split("/") and "\\" not in rel, "archive entry")
            target = dst / rel
            target.parent.mkdir(parents=True, exist_ok=True)
            with tf.extractfile(item) as src, target.open("xb") as out:
                shutil.copyfileobj(src, out)


def no_signing(juce):
    # JUCE's VST3 helper may otherwise repair a failed check by running codesign -s -.
    # Keep verification, fail instead of modifying the bundle. Use Ninja, never Xcode signing.
    p = juce / "extras/Build/CMake/checkBundleSigning.cmake"
    check(sha(p) == "0388684cd93a80496a22de048b1c43ee815438cce4922d9531f4c7b416a940fd", "sign check drift")
    original = p.read_bytes()
    start = original.index(b"if(result)")
    p.write_bytes(original[:start] + b'if(result)\n    message(FATAL_ERROR "Bundle verification failed. CI will not sign it.")\nendif()\n')


def patch_tree(tree, patch):
    for flags in (["--check"], []):
        cmd("git", "-C", tree, "-c", "core.autocrlf=false", "apply", *flags, patch)


def prepare(work, mark):
    src = work / "opensynth"
    juce = work / "JUCE"
    mark("release-git")
    fetch_tree(src, "Erraticer/errasynth", BASE)
    overlay = Path(__file__).resolve().with_name("erra-mac.patch")
    check(sha(overlay) == PATCH, "overlay")
    mark("mac-patch")
    patch_tree(src, overlay)
    mark("juce")
    fetch_tree(juce, "juce-framework/JUCE", JUCE)
    patch_tree(juce, src / "patches/juce-errasynth.patch")
    no_signing(juce)
    mark("vital")
    snapshot = work / "vital.tar.gz"
    download(snapshot, VITAL)
    extract_vital(snapshot, work / "vital-src", src / "patches/vital-errasynth.patch")
    mark("source-kit")
    archive = work / "public.tar.gz"
    cmd(sys.executable, "-B", src / "scripts/mac_pack.py", archive)
    with tarfile.open(archive) as tf:
        manifest = tf.extractfile("ErraSynth-Mac/manifest.json").read()
        meta = json.loads(manifest)
        check((meta["base"], meta["juce"], meta["version"]) == (BASE, JUCE, "0.4.15"), "metadata")
        check(hashlib.sha256(manifest).hexdigest() == EXPECTED, "public manifest")
        for item in tf:
            check(item.isfile() and item.name.startswith("ErraSynth-Mac/") and
                  ".." not in item.name.split("/") and "\\" not in item.name, "kit member")
            target = work / item.name
            target.parent.mkdir(parents=True, exist_ok=True)
            with tf.extractfile(item) as handle, target.open("xb") as out:
                shutil.copyfileobj(handle, out)
    root = work / "ErraSynth-Mac"
    mark("wasmtime")
    (root / "deps").mkdir()
    download(root / "deps" / ARM[0].split("/")[-1], ARM)
    return root


def inspect(root, run, variant):
    sys.path.insert(0, str(root / "opensynth/scripts"))
    import mac_build as mac
    products = ["ErraSynth"] if variant == "solo" else list(mac.PRODUCTS)
    formats = ["Standalone"] if variant == "solo" else list(mac.FORMATS)
    for product in products:
        for fmt in formats:
            name = mac.PRODUCTS[product][0] + "." + mac.FORMATS[fmt]
            bundle = run / "build" / (product + "_artefacts") / "Release" / fmt / name
            binary = mac.check_info(bundle, product, fmt, "0.4.15")
            check(subprocess.check_output(["lipo", "-archs", binary]).split() == [b"arm64"], "architecture")
    if variant == "both-probes":
        text = (run / "report/build.log").read_text(encoding="utf8", errors="replace")
        check("PASS 4 factory modules x 3 sample rates x 3 block sizes" in text, "WASM probe")


def build(root, variant, mark):
    mark("build-entry")
    args = ["bash", "build-macos.sh", "--jobs", "1", "--config", "Release", "--build-only", *MODES[variant]]
    result = subprocess.run(args, cwd=root, timeout=10800)
    run, = (root / "runs").glob("mac-*")
    info = json.loads((run / "report/summary.json").read_bytes())
    phase = info.get("failed_stage")
    if phase and info.get("target"):
        print("Failed target:", info["target"])
    if phase in ("bootstrap", "manifest", "toolchain", "source", "simd", "dependency", "configure", "build", "probes"):
        mark(phase)
    check(result.returncode == 0 and info["result"] == "passed" and info["stages"]["build"] == "passed",
          "build or probe failure")
    check(info["stages"]["staging"] == "not_run" and info["stages"]["auval"] == "not_run", "unexpected steps")
    if variant == "both-probes":
        check(info["stages"]["probes"] == "passed", "probes not run")
    mark("bundle-inspection")
    inspect(root, run, variant)


def main():
    variant = os.environ["VARIANT"]
    check(variant in MODES, "variant")
    work = Path.cwd()
    def mark(stage):
        (work / "phase").write_text(stage, encoding="ascii")
        print("phase", stage, flush=True)
    mark("toolchain")
    check(sys.platform == "darwin" and platform.machine() == "arm64", "requires native Apple Silicon")
    check(sys.version_info >= (3, 9), "Python 3.9+")
    for exe in ("git", "curl", "bash", "cmake", "ninja", "xcrun", "lipo"):
        check(shutil.which(exe), "tool missing")
    cmd("xcrun", "--sdk", "macosx", "--show-sdk-version")
    cmd("cmake", "--version")
    cmd("ninja", "--version")
    build(prepare(work, mark), variant, mark)
    mark("passed")


if __name__ == "__main__":
    main()
