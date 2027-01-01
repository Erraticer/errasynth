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


def unpack(work, mac):
    archive = work / "internal.zip"
    origin = work / "internal"
    expected = {name + "." + ext for name, *_ in mac.PRODUCTS.values() for ext in mac.FORMATS.values()}
    need({p.name for p in origin.iterdir()} == expected | {"licences", "VERSION.txt", "README.txt"},
         "Staged inventory mismatch")
    contents = inventory(origin, mac)
    with zipfile.ZipFile(archive) as z:
        names = [i.filename for i in z.infolist() if not i.is_dir()]
        need(len(names) == len(contents) and set(names) == {"internal/" + f for f in contents},
             "Unexpected zip members")
    folder = work / "独立测试 Mac"
    folder.mkdir()
    sp.run(["ditto", "-x", "-k", archive, folder], check=True, capture_output=True)
    extracted = folder / "internal"
    need(inventory(extracted, mac) == contents, "Extracted files changed")
    for product, (name, *_) in mac.PRODUCTS.items():
        for ext in mac.FORMATS.values():
            bundle = extracted / (name + "." + ext)
            resources = bundle / "Contents/Resources"
            need(all((resources / f).is_dir() for f in ("ModuleKit", "Modules", "mascots")),
                 "Missing bundle resources")
            with contextlib.redirect_stdout(io.StringIO()):
                mac.bridge(bundle, product, check=True)
            sp.run(["codesign", "--verify", "--strict", bundle], check=True, capture_output=True)
    return extracted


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


def collect(kit, work, dest, arch, lock, mac, fetch):
    dest.mkdir()
    stem = "ErraSynth-0.4.30-macOS-" + arch + "-experiment"
    binary = dest / (stem + ".zip")
    shutil.copyfile(work / "internal.zip", binary)
    need(mac.sha(work / "internal.zip") == mac.sha(binary), "Candidate changed")
    source(kit, dest / (stem + "-source.tar.gz"), lock)
    # Fixed upstream vendored source of the static runtime. No local dependency cache.
    vendor = fetch(work, None, "https://github.com/bytecodealliance/wasmtime/releases/download/v49.0.1/",
                   "wasmtime-v49.0.1-src.tar.gz", 201445354,
                   "147eef284463082a854138e294df5cd48aef46ee3d9b6b5adb8de482127377c3")
    shutil.copyfile(vendor, dest / vendor.name)
    lines = "".join(mac.sha(p) + "  " + p.name + "\n" for p in sorted(dest.iterdir()))
    (dest / "SHA256SUMS").write_text(lines, encoding="ascii")
    print(lines, flush=True)
