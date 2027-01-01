"""Pair a verified Linux build with Git-tracked input and patched source archives."""
import gzip
import hashlib
import io
import json
from pathlib import Path
import re
import subprocess as sp
import sys
import tarfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(HERE))
from linux_smoke import require, VERSION
sys.path.insert(0, str(HERE.parent))
import linux_first as build


def git(base, *args):
    return sp.check_output(["git", "-C", base, *args])


def tracked(root):
    return sorted(p.decode() for p in git(root, "ls-files", "-z").split(b"\0") if p)


def project_file(name):
    if name in {"CMakeLists.txt", "LICENSE", "LICENSE-AGPL-3.0.txt", "NOTICE.md",
                "resources/branding/ErraSynth.png", "resources/presets/Default.errasynth",
                "third_party/wasmtime/LICENSE", "scripts/linux_first.py", ".github/workflows/linux-first.yml",
                "docs/LINUX_FIRST.md", "docs/LINUX_ZH.md", "docs/LINUX_NOTICES.md",
                "tools/pack_agent_bridge.py", "docs/AGENT_QUICKSTART_ZH.md"}:
        return True
    if name.startswith("resources/fonts/"):
        return Path(name).suffix in (".ttf", ".otf", ".txt") and "MiSans" not in name
    if name.startswith("resources/icons/"):
        return not name.startswith("resources/icons/vital_")
    if name.startswith("tools/"):
        return name.endswith((".cpp", ".h")) or Path(name).name in {
            "pack_module_kit.py", "test_module_kit.py", "gen_agent_embedded.py", "validate_agent_docs.py",
            "param_coverage.py", "errasynth_mcp.py", "errasynth_client.py", "agent_feedback.py", "agent_draft.py"}
    return name.startswith(("cmake/", "Source/", "faust/", "installer/Skins/", "patches/",
                            "resources/skins/", "resources/tunings/", "scripts/linux_smoke/"))


def digest(data):
    return hashlib.sha256(data).hexdigest()


def collect(base, names, prefix=""):
    for name in names:
        p = base / name
        require(p.is_file() and p.resolve() == p and not p.is_symlink(), "bad_source_member")
        require(not name.lower().endswith((".dll", ".exe", ".dylib", ".so", ".lib", ".a", ".tgz", ".onnx",
                                          ".zip", ".wav", ".mp3", ".pyc", ".pem", ".key")), "unexpected_binary")
        data = p.read_bytes()
        require(not re.search(rb"(?i)(?:github_pat_[0-9a-z_]{20}|gh[pousr]_[0-9a-z]{32}|-----BEGIN [A-Z ]*PRIVATE KEY-----)", data),
                "unexpected_private_input")
        require(str(base).encode() not in data, "local_build_path_in_source")
        yield prefix + name, data


def pack(directory, stem, items, revision):
    inventory = {}
    target = directory / (stem + ".tar.gz")
    with target.open("xb") as raw, gzip.GzipFile(filename="", mode="wb", fileobj=raw, mtime=0, compresslevel=5) as gz, \
            tarfile.open(fileobj=gz, mode="w|") as archive:
        def add(path, data):
            require(path not in inventory and not set(path.split("/")) & {"", ".", ".."}, "unsafe_path")
            entry = tarfile.TarInfo(stem + "/" + path)
            entry.size = len(data)
            entry.mode = 0o644
            archive.addfile(entry, io.BytesIO(data))
            inventory[path] = digest(data)
        for path, data in items:
            add(path, data)
        add("SOURCE_REVISION", (revision + "\n").encode())
        add("SHA256SUMS", "".join(inventory[key] + "  " + key + "\n" for key in sorted(inventory)).encode())
    with tarfile.open(target) as archive:
        for entry in archive:
            filename = entry.name.split("/", 1)[1]
            require(entry.isfile() and digest(archive.extractfile(entry).read()) == inventory.pop(filename), "readback")
    require(not inventory, "source_missing")
    return target


def dependencies(work):
    juce = work / "JUCE"
    require(git(juce, "rev-parse", "HEAD").decode().strip() == build.JUCE, "JUCE revision")
    files = [p for p in tracked(juce) if p in ("CMakeLists.txt", "LICENSE.md")
             or p.startswith(("modules/", "extras/Build/"))]
    changed = git(juce, "diff", "--name-only", "HEAD").decode().splitlines()
    require(len(changed) == 3 and all(p in files for p in changed), "JUCE edits")
    yield from collect(juce, files, "JUCE/")
    vital = work / "vital"
    files = sorted(p.relative_to(vital).as_posix() for d in ("src", "third_party")
                   for p in (vital / d).rglob("*") if p.is_file())
    state = {name: build.sha(vital / name) for name in files}
    require(digest(json.dumps(state, sort_keys=True, separators=(",", ":")).encode()) ==
            "32dce940be2a8e7fb3e56cd82dd0bfa92675c9a067c7bbfcc5b098b9feb76da5", "Vital changes")
    yield from collect(vital, files + ["LICENSE", "README.md"], "vital/")
    yield from collect(work / "wasmtime", ["LICENSE"], "wasmtime/")
    yield from collect(ROOT, ["LICENSE", "LICENSE-AGPL-3.0.txt", "docs/LINUX_NOTICES.md", "docs/LINUX_FIRST.md",
                              "docs/LINUX_ZH.md", "scripts/linux_first.py"])
    yield from collect(ROOT, ["patches/" + p + ".patch" for p in build.PATCHES])


def assemble(work, root, revision):
    require(git(ROOT, "rev-parse", "HEAD").decode().strip() == revision, "revision")
    require(not git(ROOT, "status", "--porcelain", "--untracked-files=no"), "tracked file modified")
    prefix = "ErraSynth-" + VERSION + "-Linux-x86_64-pilot-" + revision[:10]
    names = [n for n in tracked(ROOT) if project_file(n)]
    project = pack(root, prefix + "-project-source", collect(ROOT, names), revision)
    deps = pack(root, prefix + "-patched-source", dependencies(work), revision)
    return project, deps


if __name__ == "__main__":
    working = Path(sys.argv[1]).resolve()
    revision = sys.argv[2]
    result = working / "review"
    result.mkdir()
    work, = working.glob("erra-linux-*")
    portable = json.loads((working / "runtime/portable.json").read_bytes())
    binary, = (working / "deliver").glob("*.tar.gz")
    require(portable["status"] == "passed" and portable["source_build_inaccessible"]
            and build.sha(binary) == portable["archive_sha256"], "unverified build")
    files = assemble(work, result, revision)
    import shutil
    shutil.copyfile(binary, result / binary.name)
    require(build.sha(result / binary.name) == portable["archive_sha256"], "candidate copy")
    hashes = "".join(build.sha(path) + "  " + path.name + "\n" for path in (result / binary.name, *files))
    (result / "SHA256SUMS").write_text(hashes, encoding="ascii")
    print(hashes, end="")
