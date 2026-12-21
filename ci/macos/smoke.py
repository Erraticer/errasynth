"""Pinned ErraSynth macOS test. Vital release and application versions are independent."""
import hashlib
import json
import os
import platform
import shutil
import subprocess
import sys
import tarfile
from pathlib import Path

VERSION = "0.4.16"
BASE = "bfee248953017f0d08dc971a3c29dc9bf813bf88"
JUCE = "51a8a6d7aeae7326956d747737ccf1575e61e209"
PATCH = "ec2963c613104c4caff26e16e5fdbf5d8489dbda5740d47f6ef1eb55c6097653"
VITAL = ("https://github.com/Erraticer/errasynth/releases/download/v0.4.15/errasynth-vital-source-0.4.15.tar.gz",
         9743863, "5dc413210b08af546e1b7ead03400aac5f99edd416eafc1c510e9647a6153434")
ARM = ("https://github.com/bytecodealliance/wasmtime/releases/download/v49.0.1/wasmtime-v49.0.1-aarch64-macos-c-api.tar.xz",
       13008128, "5dd2eb69091572ff7d6cda38810dc63abd779e7de00025978541578931056de3")
MODES = {"solo": [], "both": ["--fx"], "both-probes": ["--fx", "--probes"]}
EXPECTED = "214265bb42f9d0a661ce340cb24849233870b257ae767397bd79a1d51141ba00"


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
        check((meta["base"], meta["juce"], meta["version"]) == (BASE, JUCE, VERSION), "metadata")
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
    class_ids = set()
    for product in products:
        for fmt in formats:
            name = mac.PRODUCTS[product][0] + "." + mac.FORMATS[fmt]
            bundle = run / "build" / (product + "_artefacts") / "Release" / fmt / name
            binary = mac.check_info(bundle, product, fmt, VERSION)
            if fmt == "VST3":
                cid = mac.vst3_audio_class(bundle)["CID"].upper()
                check(cid not in class_ids, "instrument and effect share the same VST3 class")
                code = mac.PRODUCTS[product][3]
                check(cid == "ABCDEF019182FAEB" + ("Erra" + code).encode().hex().upper(), "changed VST3 class")
                class_ids.add(cid)
            check(subprocess.check_output(["lipo", "-archs", binary]).split() == [b"arm64"], "architecture")


def set_frame(session, value):
    session.set("osc_1_wave_frame", value)
    check(abs(session.get("osc_1_wave_frame") - value) < 0.001, "OSC 1 test value was not applied")


def reload_preset(session, path, expected):
    set_frame(session, 193)
    report = session.import_preset(str(path))
    check(report.get("imported") is True and report.get("file") == path.name, "wrong preset imported")
    for key in ("missing", "dropped", "ambiguous"):
        check(report.get(key) == [], f"preset reload reported {key} resources")
    check(abs(session.get("osc_1_wave_frame") - expected) < 0.001, "preset did not restore OSC 1")


def test_standalone(root, staged, work, mark):
    """Run the unzipped app on this ephemeral runner and address only its process."""
    import math
    import time
    sys.path.insert(0, str(root / "opensynth/tools"))
    import errasynth_client as client
    mark("standalone")
    exe = staged / "ErraSynth.app/Contents/MacOS/ErraSynth"
    user = work / "测试 预设"
    env = dict(os.environ, ERRA_SYNTH_SPLASH="0", ERRA_SYNTH_UPDATE_URL=str(work / "offline.json"))
    for var in ("SETTINGS", "CONTENT", "VITAL", "SERUM", "SERUM2"):
        folder = user / var
        folder.mkdir(parents=True)
        env["ERRA_SYNTH_" + var + "_DIR"] = str(folder)
    with subprocess.Popen([exe], cwd=work, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL) as app:
        try:
            deadline = time.monotonic() + 55
            while time.monotonic() < deadline:
                check(app.poll() is None, "Standalone exited during launch")
                own = [c for c in client.discover() if c.pid == app.pid]
                if own:
                    break
                time.sleep(0.4)
            check(len(own) == 1, "Standalone instance unavailable")
            with client.Client(own[0].port) as session:
                session.expected_instance_id = own[0].info["instanceId"]
                identity = session.expected_instance_id
                check(isinstance(identity, str) and len(identity) == 32
                      and all(c in "0123456789abcdefABCDEF" for c in identity)
                      and int(identity, 16) != 0, "invalid instance identity")
                hello = session.hello()
                check(hello["pid"] == app.pid and hello["version"] == VERSION
                      and hello["pluginKind"] == "instrument", "wrong standalone identity")
                check(hello["controls"] == 855, f"unexpected control count {hello['controls']}")
                print("checked: Standalone identity and 855 controls")
                help_items = session.call(cmd="help")["commands"]
                card = next(x["does"] for x in help_items if x.get("cmd") == "hello|info")
                check("~/Library/ErraSynth/instances/" in card and "%APPDATA%" not in card, "Mac discovery hint")
                mark("factory-themes")
                skins = session.skin()["skins"]
                check({"Mist", "Graphite", "NeuLight", "Porcelain"}.issubset(skins), "missing built-in skin")
                print("checked: four factory skins listed")
                mark("osc-read")
                for osc in (1, 2, 3):
                    frame = session.wave_frame(osc, 0)
                    check(frame["oscillator"] == osc and frame["position"] == 0, "wave frame")
                print("checked: OSC 1/2/3 frames")
                mark("unicode-save")
                path = user / "CONTENT/Presets/第一组 测试.errasynth"
                path.parent.mkdir(exist_ok=True)
                set_frame(session, 37)
                check(session.save_preset(str(path)).get("saved") is True, "save failed")
                check(path.stat().st_size > 100, "saved preset")
                reload_preset(session, path, 37)
                print("checked: Unicode preset saved and reloaded")
                mark("unicode-snapshot")
                set_frame(session, 79)
                snapshot = path.with_name(path.stem + " 02.errasynth")
                saved = session.save_preset(str(snapshot), snapshot=True)
                check(saved.get("saved") is True and saved.get("snapshot") is True, "snapshot failed")
                check(snapshot.stat().st_size > 100, "saved snapshot")
                digest = sha(snapshot)
                try:
                    session.save_preset(str(snapshot), snapshot=True)
                except client.ErraSynthError as exc:
                    check(exc.code == "ALREADY_EXISTS", "snapshot collision error")
                else:
                    raise RuntimeError("duplicate snapshot accepted")
                check(sha(snapshot) == digest, "existing snapshot changed")
                reload_preset(session, snapshot, 79)
                print("checked: Unicode snapshot, same-name refusal, reload")
                mark("app-audio")
                for attempt in range(4):
                    try:
                        analysis = session.analyze(seconds=0.5, isolated=True)
                        break
                    except client.ErraSynthError as err:
                        if err.code != "PATCH_BUSY" or attempt == 3:
                            raise
                        time.sleep(0.5)
                check(analysis.get("renderer") == "isolated", "wrong renderer")
                peak = analysis["fullPeak"]
                check(math.isfinite(peak) and peak > 1e-5, "silent or nonfinite standalone render")
                print(f"checked: isolated render peak {peak:.6f}")
        finally:
            if app.poll() is None:
                app.terminate()
                try:
                    app.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    app.kill()
                    app.wait()


def await_audio_units(products):
    """Allow the disposable runner's AU registry to discover the finished bundles."""
    import time
    wanted = {(kind, code, "Erra") for _, _, kind, code, _ in products.values()}
    for attempt in range(16):
        scan = subprocess.run(["/usr/bin/auval", "-a"], capture_output=True, timeout=90)
        found = {tuple(line.split()[:3]) for line in scan.stdout.decode("utf8", "replace").splitlines()}
        if wanted <= found:
            print("checked: both AU identities registered")
            return
        if attempt == 5:
            # Only the current account on a new GitHub-hosted macOS VM.
            check(os.environ.get("ERRA_RUNNER_KIND") == "github-hosted"
                  and os.environ.get("GITHUB_ACTIONS") == "true", "hosted CI only")
            user = subprocess.check_output(["id", "-un"], text=True).strip()
            subprocess.run(["/usr/bin/killall", "-TERM", "-u", user, "AudioComponentRegistrar"],
                           capture_output=True, timeout=15)
        time.sleep(2)
    # Keep auval -v as the decisive test even if the list format changes.
    print("AU discovery missing:", sorted(wanted - found))


def local_smoke(root, run, variant, mark):
    """No upload. Verify ad hoc staging, re-extract and recheck before use."""
    import mac_build as mac
    check(os.environ.get("GITHUB_ACTIONS") == "true" and os.environ.get("ERRA_RUNNER_KIND") == "github-hosted",
          "requires an ephemeral hosted runner")
    mark("unpack")
    result = run / "unpacked"
    cmd("ditto", "-x", "-k", run / "internal.zip", result)
    staged = result / "internal"
    all_products = variant != "solo"
    for product in list(mac.PRODUCTS) if all_products else ["ErraSynth"]:
        for fmt in list(mac.FORMATS) if all_products else ["Standalone"]:
            bundle = staged / (mac.PRODUCTS[product][0] + "." + mac.FORMATS[fmt])
            mac.check_info(bundle, product, fmt, VERSION)
            cmd("codesign", "--verify", "--strict", bundle)
            check(len(list((bundle / "Contents/Resources/Modules").rglob("*.wasm"))) >= 4,
                  "missing factory modules")
    if all_products:
        for sub in ("Components", "VST3"):
            (Path.home() / "Library/Audio/Plug-Ins" / sub).mkdir(parents=True, exist_ok=True)
    app_failure = None
    try:
        test_standalone(root, staged, run, mark)
    except Exception as exc:
        app_failure = exc
        failed_phase = Path("phase").read_text(encoding="ascii")
        print("FAIL Standalone check at", failed_phase, type(exc).__name__)
    if all_products:
        mark("au-check")
        for product, (title, *_) in mac.PRODUCTS.items():
            for fmt, sub in [("VST3", "VST3"), ("AU", "Components")]:
                leaf = title + "." + mac.FORMATS[fmt]
                folder = Path.home() / "Library/Audio/Plug-Ins" / sub
                folder.mkdir(parents=True, exist_ok=True)
                dest = folder / leaf
                check(not dest.exists() and not dest.is_symlink(), "user plug-in already installed")
                # Move a complete bundle into the watched folder in one operation.
                pending = folder.parent / ("ci-" + leaf)
                check(not pending.exists() and not pending.is_symlink(), "unexpected staging path")
                cmd("ditto", staged / leaf, pending)
                pending.rename(dest)
                os.utime(folder, None)
        await_audio_units(mac.PRODUCTS)
        cmd("bash", root / "build-macos.sh", "--installed", staged, "--auval")
        print("checked: both AU validations and installed plug-in copies")
    if app_failure is not None:
        mark(failed_phase)
        raise app_failure


def build(root, variant, mark):
    mark("build-entry")
    args = ["bash", "build-macos.sh", "--jobs", "2", "--config", "Release", *MODES[variant]]
    result = subprocess.run(args, cwd=root, timeout=10800)
    run, = (root / "runs").glob("mac-*")
    info = json.loads((run / "report/summary.json").read_bytes())
    phase = info.get("failed_stage")
    if phase and info.get("target"):
        print("Failed target:", info["target"])
    if phase in ("bootstrap", "manifest", "toolchain", "source", "simd", "dependency", "configure", "build", "staging", "probes"):
        mark(phase)
    check(info["stages"]["build"] == "passed", "build failure")
    check(info["stages"]["staging"] == "passed" and info["stages"]["auval"] == "not_run", "unexpected steps")
    mark("bundle-inspection")
    inspect(root, run, variant)
    local_smoke(root, run, variant, mark)
    if variant == "both-probes":
        mark("probe-results")
        check(info["stages"]["probes"] == "passed", "probes failed or skipped")
        text = (run / "report/build.log").read_text(encoding="utf8", errors="replace")
        check("P0 PASS - audio enters the effect chain" in text, "FX engine probe")
        check("PASS Mac beta update isolation" in text, "update isolation probe")
        check("PASS 4 factory modules x 3 sample rates x 3 block sizes" in text, "WASM probe")
    check(result.returncode == 0 and info["result"] == "passed", "build or probe failure")


def main():
    variant = os.environ["VARIANT"]
    check(variant in MODES, "variant")
    work = Path.cwd()
    def mark(stage):
        (work / "phase").write_text(stage, encoding="ascii")
        print("phase", stage, flush=True)
        with (work / "phases").open("a", encoding="ascii") as f:
            print(stage, file=f)
    mark("toolchain")
    check(os.environ.get("GITHUB_ACTIONS") == "true" and os.environ.get("ERRA_RUNNER_KIND") == "github-hosted", "hosted runner required")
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
