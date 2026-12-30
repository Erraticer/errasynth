"""Optional Windows ZIP pair. All inputs are local; no release or network writes."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import re
import zipfile

SITE = Path(__file__).resolve().parent
SUMS = "SHA256SUMS-Windows-ZIP.txt"
PIN = "windows-zip.json"
KINDS = ("synth", "fx")


def names(facts):
    pin = facts.get("installer_override") or {}
    version = facts["version"]
    tag = facts["release_tag"]
    commit = pin.get("commit")
    if (facts["release_state"] != "public" or facts["repo_url"] != "https://github.com/Erraticer/errasynth"
            or not re.fullmatch(r"\d+\.\d+\.\d+", version) or tag != "v" + version
            or pin.get("version") != version or not re.fullmatch("[0-9a-f]{7,40}", commit or "")):
        raise ValueError("Windows ZIP needs an exact public release and installer build")
    return {key: f"{prefix}_Windows_x64_{tag}_{commit}.zip"
            for key, prefix in zip(KINDS, ("ErraSynth", "ErraSynth_FX"))}


def confirmed(facts, release):
    """Allow exactly one complete matching pair and its own public checksum file."""
    wanted = names(facts)
    repo, tag = facts["repo_url"], facts["release_tag"]
    if (release.get("draft") is not False or release.get("prerelease") is not False
            or not re.fullmatch(r"\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}Z", release.get("published_at") or "")
            or release.get("tag_name") != tag
            or release.get("html_url") != f"{repo}/releases/tag/{tag}"):
        raise ValueError("ZIP release is not the current public Windows release")
    assets = {}
    for key, filename in {**wanted, "checksums": SUMS}.items():
        matches = [item for item in release["assets"] if item["name"] == filename]
        if len(matches) != 1:
            raise ValueError(f"Expected one public asset named {filename}")
        asset = matches[0]
        if (asset["state"] != "uploaded" or type(asset["size"]) is not int or asset["size"] <= 0
                or asset["browser_download_url"] != f"{repo}/releases/download/{tag}/{filename}"
                or not re.fullmatch("sha256:[0-9a-f]{64}", asset["digest"])):
            raise ValueError(f"Invalid Windows ZIP asset: {filename}")
        assets[key] = asset
    if len({a["digest"] for a in assets.values()}) != 3:
        raise ValueError("Duplicate Windows ZIP digest")
    return assets


def check_sums(assets, data):
    sums = assets["checksums"]
    if len(data) != sums["size"] or "sha256:" + sha256(data).hexdigest() != sums["digest"]:
        raise ValueError("Wrong Windows ZIP checksum file")
    lines = data.decode("utf-8-sig").splitlines()
    pairs = [part for line in lines if (part := line.split(maxsplit=1))]
    expected = {assets[k]["name"]: assets[k]["digest"][7:] for k in KINDS}
    if (len(pairs) != 2 or any(len(pair) != 2 for pair in pairs)
            or {f.removeprefix("*"): h.lower() for h, f in pairs} != expected):
        raise ValueError(f"Expected exactly the two matching SHA-256 entries in {SUMS}")


def check_layout(path, key, facts):
    """Check the exact paths advertised by the website, without extracting any files."""
    product = "ErraSynth" if key == "synth" else "ErraSynth FX"
    top = product.replace(" ", "-") + "-" + facts["version"] + "/"
    required = ["Standalone/" + product + ".exe", "Standalone/ModuleKit/START_HERE.html",
                f"VST3/{product}.vst3/Contents/x86_64-win/{product}.vst3", "VERSION.txt"]
    if key == "synth":
        required.append("Sessions/AddSessions.exe")
    with zipfile.ZipFile(path) as z:
        paths = z.namelist()
        if any(paths.count(top + p) != 1 for p in required):
            raise ValueError(f"Unexpected {product} ZIP layout")
        if key == "fx" and any(p.startswith((top + "Sessions/", top + "Standalone/AgentBridge/")) for p in paths):
            raise ValueError("FX ZIP should not contain Sessions or Agent Bridge")
        presets = [p for p in paths if p.startswith(top + "Sessions/Presets/") and p.endswith(".errasynth")]
        if key == "synth" and len(set(presets)) != facts["windows_sessions"]["total"]:
            raise ValueError("Unexpected number of Sessions presets")
        if key == "synth" and not any(p.startswith(top + "Standalone/AgentBridge/") for p in paths):
            raise ValueError("Missing Agent Bridge folder")
        revision = z.read(top + "VERSION.txt").decode("utf-8-sig").splitlines()
        commit = facts["installer_override"]["commit"]
        if (f"{product} {facts['version']} · Windows x64 ZIP" not in revision or "Standalone + VST3" not in revision
                or not any(re.fullmatch(r"Revision [0-9a-f]{40}", line) and line[9:].startswith(commit)
                           for line in revision)):
            raise ValueError("Wrong ZIP build")


def validated_pin(facts, release, directory):
    """Bind the public API response to the exact local files and the two checksum lines."""
    assets = confirmed(facts, release)
    for key, item in assets.items():
        path = directory / item["name"]
        if not path.is_file() or path.stat().st_size != item["size"]:
            raise ValueError(f"Missing or wrong size: {item['name']}")
        digest = sha256()
        with path.open("rb") as stream:
            for block in iter(lambda: stream.read(1024 * 1024), b""):
                digest.update(block)
        if item["digest"] != "sha256:" + digest.hexdigest():
            raise ValueError(f"Wrong SHA-256: {item['name']}")
        if key in KINDS:
            check_layout(path, key, facts)
    sums = (directory / SUMS).read_bytes()
    check_sums(assets, sums)
    pin = {k: release[k] for k in ("tag_name", "html_url", "draft", "prerelease", "published_at")}
    pin["assets"] = [{k: a[k] for k in ("name", "size", "digest", "state", "browser_download_url")}
                     for a in assets.values()]
    pin["checksum_text"] = sums.decode("utf8")
    return pin


def check_archive(directory, facts, row):
    """The archived ZIPs and current download cards must describe one release."""
    pin = json.loads((directory / PIN).read_text(encoding="utf-8-sig"))
    assets = confirmed(facts, pin)
    check_sums(assets, pin["checksum_text"].encode("utf8"))
    if pin["published_at"][:10] != row["date"]:
        raise ValueError("Windows ZIP and release dates disagree")
    archive = {f["name"]: f for f in row["files"]}
    for asset in assets.values():
        recorded = archive[asset["name"]]
        if (asset["size"], asset["digest"]) != (recorded["bytes"], "sha256:" + recorded["sha256"]):
            raise ValueError(f'Windows ZIP and release archive disagree for {asset["name"]}')


def render(directory, facts, human):
    """No pin, incomplete receipt or old build means no Windows ZIP controls."""
    empty = {"SYNTH_ZIP": "", "FX_ZIP": ""}
    path = Path(directory) / PIN
    if not path.is_file():
        return empty
    try:
        pin = json.loads(path.read_text(encoding="utf-8-sig"))
        assets = confirmed(facts, pin)
        check_sums(assets, pin["checksum_text"].encode("utf8"))
    except (OSError, KeyError, ValueError, TypeError, AttributeError):
        return empty
    prefix = next((m for m in facts.get("download_mirrors", ()) if m), "")
    return cards(assets, lambda url: prefix + url, human)


def cards(assets, mirror, human):
    template = (SITE / "_windows-zip.html").read_text(encoding="utf8").strip()
    result = {}
    for key, title, zh in (("synth", "Synth", "合成器"), ("fx", "FX", "效果器")):
        asset = assets[key]
        direct = asset["browser_download_url"]
        other = "fx" if key == "synth" else "synth"
        body = re.sub(rf" *<!-- {other}-only -->.*?<!-- /{other}-only -->\n", "", template, flags=re.S)
        body = re.sub(rf" *<!-- /?{key}-only -->\n", "", body)
        result[key.upper() + "_ZIP"] = body.format(
            key=key, title=title, zh=zh, product="ErraSynth" if key == "synth" else "ErraSynth FX",
            size=human(asset["size"]), url=direct,
            mirror=mirror(direct), checksums=assets["checksums"]["browser_download_url"],
            digest=asset["digest"][7:])
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Verify the Windows ZIP pair against a public GitHub release receipt.")
    parser.add_argument("--release", type=Path, required=True, help="Public GitHub release JSON, not a CI artifact")
    parser.add_argument("--files", type=Path, required=True, help="Directory with both ZIPs and their independent sums")
    parser.add_argument("--write-pin", action="store_true", help="After validation, record only the public metadata")
    args = parser.parse_args()
    try:
        verified = validated_pin(json.loads((SITE / "facts.json").read_text(encoding="utf8")),
                                 json.loads(args.release.read_text(encoding="utf-8-sig")), args.files)
        if args.write_pin:
            (SITE / PIN).write_text(json.dumps(verified, indent=2) + "\n", encoding="utf8", newline="\n")
        elif json.loads((SITE / PIN).read_text(encoding="utf8")) != verified:
            parser.error("Public ZIP pin does not match the checked release files")
    except (OSError, KeyError, ValueError, TypeError, AttributeError, zipfile.BadZipFile) as exc:
        parser.error(str(exc))
    print("Verified Windows instrument ZIP, FX ZIP and their separate SHA-256 list.")
