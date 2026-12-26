"""Prepare a versioned private helper or recheck a staged Sessions bank."""
import argparse
import base64
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import unicodedata

SRC = Path(__file__).resolve().parents[1]
PREFIX = "Presets/ErraSynth Sessions/"
ORIGINAL = "f093d0408116845d8480cb7160fdf51b6b25c1fc606adc3729899a39e1ce2a98"


def require(ok, message):
    if not ok:
        raise SystemExit(message)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def key(name):
    return unicodedata.normalize("NFC", name).casefold()


def regular(path):
    require(not path.is_symlink() and not getattr(path.lstat(), "st_file_attributes", 0) & 0x400,
            f"link: {path}")


def scan(root, count, catalog, pin):
    for path in [root, *root.absolute().parents]:
        regular(path)
    require(root.is_dir(), "missing bank")
    rows = {}
    if catalog or pin:
        require(catalog and pin, "need both catalogue and trusted SHA256")
        data = catalog.read_bytes()
        require(sha(data) == pin.lower(), "catalogue SHA256 mismatch")
        doc = json.loads(data)
        rows = {row["patch"]: row for row in doc["instruments"]}
        require(len(rows) == len(doc["instruments"]) == doc["count"] == count, "catalogue count")
    else:
        require(count == 420, "expanded bank requires pinned catalogue")
    old = Path(__file__).with_name("sessions-420.sha256").read_text(encoding="utf8").splitlines()
    require(sha(("\r\n".join(old) + "\r\n").encode()) == ORIGINAL, "historical manifest")
    entries = {}
    seen = set()

    def visit(folder):
        for path in folder.iterdir():
            regular(path)
            name = PREFIX + path.relative_to(root).as_posix()
            require(key(name) not in seen and ".." not in path.name and
                    not re.search(r'[<>:"\\|?*\x00-\x1f]|[. ]$', path.name) and
                    not re.match(r"(?i)^(con|prn|aux|nul|com[1-9]|lpt[1-9])(\.|$)", path.name),
                    f"ambiguous path: {name}")
            seen.add(key(name))
            if path.is_dir():
                visit(path)
                continue
            require(path.is_file() and path.suffix == ".errasynth", f"extra: {name}")
            data = path.read_bytes()
            entries[name] = sha(data)
            if rows:
                row = rows.get(name)
                require(row and row["sha256"] == entries[name], f"preset mismatch: {name}")
                preset = json.loads(data)
                midi = base64.b64decode(preset["erra_demo"]["smfBase64"], validate=True)
                require(midi.startswith(b"MThd") and sha(midi) == row["smfHash"], f"MIDI: {name}")
    visit(root)
    require(len(entries) == count, "file count")
    for line in old:
        require(entries.get(line[66:]) == line[:64], f"historical mismatch: {line[66:]}")
    return "".join(f"{entries[n]}  {n}\r\n" for n in sorted(entries)).encode()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("helper", type=Path)
    parser.add_argument("--count", default="420")
    parser.add_argument("--catalog", type=Path)
    parser.add_argument("--catalog-sha")
    parser.add_argument("--build", action="store_true", help="create a fresh helper directory")
    args = parser.parse_args()
    require(re.fullmatch("[1-9][0-9]{0,5}", args.count), "invalid count")
    manifest = scan(args.root, int(args.count), args.catalog, args.catalog_sha)
    version = re.search(r"^project\(ErraSynth VERSION (\d+\.\d+\.\d+)\)$",
                        (SRC / "CMakeLists.txt").read_text(encoding="utf8"), re.M)[1]
    marker = f"ErraSynth Sessions {args.count} {sha(manifest)} v{version}"
    helper = args.helper.absolute()
    folder = helper.parent
    if args.build:
        require(helper.name == "AddSessions.exe" and args.root.resolve() not in folder.resolve().parents,
                "use a new directory outside the bank")
        folder.mkdir(parents=True, exist_ok=False)
        listing = folder / "sessions.sha256"
        listing.write_bytes(manifest)
        metadata = folder / "Version.cs"
        metadata.write_text(f'''using System.Reflection;
[assembly: AssemblyTitle("ErraSynth Sessions")]
[assembly: AssemblyCompany("Erraticer")]
[assembly: AssemblyProduct("ErraSynth")]
[assembly: AssemblyDescription("{marker}")]
[assembly: AssemblyVersion("{version}.0")]
[assembly: AssemblyFileVersion("{version}.0")]
[assembly: AssemblyInformationalVersion("{version}")]
internal static class SessionsBuild {{ internal const int Count = {args.count}; }}
''', encoding="ascii")
        compiler = Path(os.environ["SystemRoot"]) / "Microsoft.NET/Framework64/v4.0.30319/csc.exe"
        subprocess.run([compiler, "/nologo", "/target:winexe", "/define:SESSIONS_BUILD",
                        "/r:System.Web.Extensions.dll", "/r:System.Windows.Forms.dll",
                        "/resource:sessions.sha256,sessions", "/out:AddSessions.exe",
                        SRC / "installer/AddSessions.cs", metadata], cwd=folder, check=True)
    regular(helper)
    data = helper.read_bytes()
    require(data.startswith(b"MZ") and manifest in data, "missing matching embedded manifest")
    if args.build or args.catalog or args.count != "420":
        require(marker.encode("utf-16le") in data, "wrong helper version/count/digest")
    receipt = dict(version=version, count=int(args.count), manifest=sha(manifest),
                   catalog=args.catalog_sha, helper=sha(data))
    message = json.dumps(receipt, sort_keys=True)
    if args.build:
        (folder / "CONTENT.json").write_text(message + "\n", encoding="ascii")
    print(message)


if __name__ == "__main__":
    main()
