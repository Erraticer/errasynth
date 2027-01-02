"""Only create artifacts from a verified kit and a successful native validation."""
import hashlib
import io
import contextlib
import json
import os
from pathlib import Path
import shutil
import subprocess as sp
import tarfile
import zipfile


def need(value, reason):
    if not value:
        raise SystemExit(reason)


def inventory(folder, mac):
    rows = {}
    for path in folder.rglob("*"):
        rel = path.relative_to(folder).as_posix()
        need(not path.is_symlink() and (path.is_dir() or path.is_file()), "Unsupported bundle member")
        need(not any(s.startswith(".") or s in ("__pycache__", "instances", "report") for s in Path(rel).parts)
             and not rel.lower().endswith((".log", ".pyc", ".exe", ".dll", ".p12", ".key", ".pem", ".env")),
             "Unexpected staged file")
        if path.is_file():
            rows[rel] = mac.sha(path)
    return rows


def unpack(work, mac, arch, lock):
    stem = mac.package_name("0.4.32", [arch])
    archive = work / (stem + ".zip")
    before = mac.sha(archive)
    origin = work / stem
    expected = {name + "." + ext for name, *_ in mac.PRODUCTS.values() for ext in mac.FORMATS.values()}
    need({p.name for p in origin.iterdir()} == expected | {"licences", "VERSION.txt", "README.txt"},
         "Staged inventory mismatch")
    contents = inventory(origin, mac)
    with zipfile.ZipFile(archive) as z:
        names = [i.filename for i in z.infolist() if not i.is_dir()]
        need(len(names) == len(contents) and set(names) == {stem + "/" + f for f in contents},
             "Unexpected zip members")
    folder = work / "独立测试 Mac"
    folder.mkdir()
    sp.run(["ditto", "-x", "-k", archive, folder], check=True, capture_output=True)
    extracted = folder / stem
    need(inventory(extracted, mac) == contents, "Extracted files changed")
    version = (extracted / "VERSION.txt").read_text(encoding="utf8")
    need(version.startswith("ErraSynth 0.4.32 macOS experimental preview / 实验版\n") and
         "Base: 999d48beaf11354d5b67d21aeb8072294ba9ea2a\n" in version and
         "Product tree: 7729dbc069c7abc317f866f310c0e863ea7c3a3e\n" in version and
         "Ad hoc signed, not notarized." in version, "Wrong release or signing notice")
    need("Manifest SHA256: " + lock in version and "Architecture: " + arch in version and
         "Build commit: " + os.environ.get("ERRA_VERIFIED_MAC_COMMIT", "local source kit") in version and
         "experimental preview" in version, "Wrong package provenance")
    for product, (name, *_) in mac.PRODUCTS.items():
        for ext in mac.FORMATS.values():
            bundle = extracted / (name + "." + ext)
            resources = bundle / "Contents/Resources"
            need(all((resources / f).is_dir() for f in ("ModuleKit", "Modules", "mascots")),
                 "Missing bundle resources")
            with contextlib.redirect_stdout(io.StringIO()):
                mac.bridge(bundle, product, check=True)
            sp.run(["codesign", "--verify", "--strict", bundle], check=True, capture_output=True)
    need(mac.sha(archive) == before, 'Archive changed while extracting')
    return extracted, before


def source(kit, dest, lock):
    raw = (kit / "manifest.json").read_bytes()
    need(hashlib.sha256(raw).hexdigest() == lock, "Manifest changed")
    files = dict(json.loads(raw)["source"], **{"manifest.json": lock})
    with tarfile.open(dest, "x:gz", compresslevel=5) as tar:
        for key, digest in sorted(files.items()):
            path = kit / key
            need(path.resolve().is_relative_to(kit.resolve()) and not path.is_symlink(), "Unexpected source path")
            data = path.read_bytes()
            need(hashlib.sha256(data).hexdigest() == digest, "Source changed: " + key)
            info = tarfile.TarInfo("ErraSynth-source/" + key)
            info.size = len(data)
            info.mode = 0o755 if key.endswith(".sh") else 0o644
            tar.addfile(info, io.BytesIO(data))
    with tarfile.open(dest) as tar:
        for item in tar:
            need(item.isfile() and item.name.startswith("ErraSynth-source/") and
                 hashlib.sha256(tar.extractfile(item).read()).hexdigest() == files.pop(item.name.split("/", 1)[1], None),
                 "Source readback mismatch")
    need(not files, "Source incomplete")


def collect(kit, work, dest, arch, lock, mac, tested):
    dest.mkdir()
    stem = mac.package_name("0.4.32", [arch])
    candidate = stem + "-experiment"
    binary = dest / (candidate + ".zip")
    shutil.copyfile(work / (stem + ".zip"), binary)
    need(mac.sha(work / (stem + ".zip")) == mac.sha(binary) == tested, "Candidate changed")
    source(kit, dest / (candidate + "-source.tar.gz"), lock)
    lines = "".join(mac.sha(p) + "  " + p.name + "\n" for p in sorted(dest.iterdir()))
    (dest / "SHA256SUMS").write_text(lines, encoding="ascii")
    need(len(list(dest.iterdir())) == 3, "Unexpected artifact contents")
    print(lines, flush=True)
