"""Verify product facts and interface registration before packaging. Offline by default."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys
import urllib.error
import urllib.request

ROOT = Path(__file__).resolve().parents[1]
GITHUB = "https://github.com/Erraticer/errasynth/releases/tag/"
API = "https://api.github.com/repos/Erraticer/errasynth/releases/latest"


def read(path):
    return (ROOT / path).read_text(encoding="utf-8-sig")


def field(text, pattern, source):
    matches = re.findall(pattern, text, re.M)
    if len(matches) != 1:
        raise ValueError(f"{source} expected one matching field, found {len(matches)}")
    return matches[0]


def check_facts():
    dev = field(read("CMakeLists.txt"), r"^project\(ErraSynth VERSION (\d+\.\d+\.\d+)\)", "CMake version")
    site = json.loads(read("site/facts.json"))
    public = site["version"]
    if not re.fullmatch(r"\d+\.\d+\.\d+", public):
        raise ValueError("invalid site version")
    facts = json.loads(read("docs/product_facts.json"))
    product = facts["product"]
    windows = facts["platforms"]["windows"]
    sessions = windows["sessions"]
    brief = read("docs/PRODUCT_BRIEF.md")
    tag = "v" + public
    url = GITHUB + tag
    feed = json.loads(read("site/version.json"))
    installers = site["installer_override"]
    checks = [
        ("docs/product_facts.json version", product["version"], public),
        ("docs/product_facts.json development_version", product["development_version"], dev),
        ("docs/product_facts.json distribution", product["distribution"], url),
        ("site/facts.json release_tag", site["release_tag"], tag),
        ("site/facts.json installer_override.version", installers["version"], public),
        ("site/version.json version", feed["version"], public),
        ("site/version.json commit", feed["commit"], installers["commit"]),
        ("latest.json version", json.loads(read("latest.json"))["version"], public),
    ]
    for label, pattern, expected in (
        ("public", r"公开版为 \*\*v([\d.]+)\*\*", public),
        ("development", r"当前开发版为 \*\*v([\d.]+)\*\*", dev),
        ("table", r"^\| 版本 \| 开发版 \*\*([\d.]+)\*\*", dev),
        ("download", r"^\| 公开下载 \| (\[[^]]+\]\([^)]+\))", f"[{tag}]({url})"),
    ):
        name = "docs/PRODUCT_BRIEF.md " + label
        checks.append((name, field(brief, pattern, name), expected))
    for key, prefix in (("synth", "ErraSynth"), ("fx", "ErraSynth_FX")):
        expected = f"{prefix}_Setup_{tag}_{installers['commit']}.exe"
        checks.append(("site installer " + key, installers[key]["name"], expected))
    compiler_version = "0.4.24" if public in ("0.4.25", "0.4.26", "0.4.27", "0.4.28", "0.4.29", "0.4.30", "0.4.31") else public
    # The website assigns download links by position. Check the order as well as the names.
    checks.extend([
        ("source assets", site["source_assets"],
         [f"errasynth-source-{public}.tar.gz", f"errasynth-vital-source-{public}.tar.gz",
          f"ErraSynth-ModuleKit-Windows-source-{compiler_version}.zip"]),
        ("Windows formats", site["formats"], ["Standalone", "VST3"]),
        ("documented Windows formats", windows["formats"], site["formats"]),
        ("documented Windows VST2", windows["vst2"], False),
        ("Windows Sessions", site["windows_sessions"],
         {"retained": sessions["existing_presets"], "preview": sessions["new_preview_presets"],
          "total": sessions["presets"]}),
        ("Sessions total", sessions["presets"],
         sessions["existing_presets"] + sessions["new_preview_presets"]),
    ])
    errors = [f"{name} = {actual!r}, expected {expected!r}"
              for name, actual, expected in checks if actual != expected]
    if errors:
        raise ValueError("\n".join(errors))
    print(f"PASS product facts, public {public}, development {dev}", flush=True)
    return dev, site


def check_build(directory, dev, expected_commit=None, expected_dirty=None):
    stamp = (directory / "generated/erra_build_stamp.h").read_text(encoding="utf-8")
    version = field(stamp, r'^#define ERRA_VERSION\s+"([^"]+)"', "build version")
    commit = field(stamp, r'^#define ERRA_GIT_COMMIT\s+"([^"]+)"', "build commit")
    head = expected_commit or subprocess.check_output(["git", "rev-parse", "--short", "HEAD"], cwd=ROOT, text=True).strip()
    if (version, commit) != (dev, head):
        raise ValueError(f"build {version}/{commit} differs from expected identity {dev}/{head}. Reconfigure and rebuild.")
    if expected_dirty is None:
        expected_dirty = bool(subprocess.check_output(
            ["git", "status", "--porcelain", "--", ":(exclude)site"], cwd=ROOT))
    dirty = field(stamp, r'^#define ERRA_GIT_DIRTY\s+([01])$', "build dirty flag") == "1"
    if dirty != expected_dirty:
        raise ValueError("Build dirty flag differs from source or package. Reconfigure and rebuild.")
    # The external Vital tree may still predate the oscillator patch even
    # when version, commit and dirty state match the release checkout.
    if sys.platform == "win32" and "#define ERRA_HAS_FRAME_REUSE_SOURCE 1" not in stamp.splitlines():
        raise ValueError("Build lacks the frame reuse source stamp. Prepare a fresh Vital tree with "
                         "scripts/setup-vital.sh and VITAL_DST, then configure VITAL_SRC and rebuild.")
    if "#define ERRA_HAS_SLOT_WRITES_SOURCE 1" not in stamp.splitlines():
        raise ValueError("Build lacks explicit module slot writes. Refresh VITAL_SRC with the current "
                         "patch, reconfigure and rebuild.")
    print(f"PASS build identity {version}/{commit}", flush=True)


def check_package(directory, dev, fx_only=False):
    stamp = (directory / "VERSION.txt").read_text(encoding="utf-8-sig")
    version = field(stamp, r"^version:\s+(\S+)", "VERSION.txt version")
    commit = field(stamp, r"^git commit:\s+([0-9a-f]+)\b", "VERSION.txt commit")
    dirty = "[working tree had uncommitted changes]" in stamp
    if (version != dev or not directory.name.startswith(f"ErraSynth_v{version}_{commit}_")
            or directory.name.endswith("_dirty") != dirty):
        raise ValueError(f"payload identity mismatch: {directory.name}, VERSION.txt {version}/{commit}, CMake {dev}")
    required = ["SOURCE.md"]
    if not fx_only:
        required += ["AgentBridge/ErraSynthBridge.exe", "AgentBridge/errasynth/SKILL.md",
                     "AgentBridge/docs/AGENT_QUICKSTART_ZH.md", "AgentBridge/monitor_errasynth.ps1"]
    for path in required:
        if not (directory / path).is_file() or not (directory / path).stat().st_size:
            raise ValueError(f"missing payload file {path}")
    print(f"PASS package {directory.name}", flush=True)
    return commit


def fetch(url):
    request = urllib.request.Request(url, headers={"User-Agent": "ErraSynth-release-check"})
    with urllib.request.urlopen(request, timeout=30) as reply:
        return json.load(reply)


def release_groups(site):
    """Use the site's versioned archive policy, including releases before the ZIPs."""
    sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "site"))
    try:
        import note_archive
        import release_pages
        import windows_zip
    finally:
        sys.path.pop(0)

    tag = site["release_tag"]
    rows = [r for r in json.loads(read("site/release-history.json")) if r["tag"] == tag]
    if len(rows) != 1:
        raise ValueError(f"Expected one release record for {tag}")
    row = rows[0]
    match = release_pages.TAG.fullmatch(tag)
    if not match or match[2]:
        raise ValueError(f"Expected Windows release tag, got {tag}")
    # The original .27 archive predates its optional ZIP pair. Only a pin for
    # this exact tag can extend those six archived files.
    if tag == "v0.4.27" and len(row["files"]) == 6 and (ROOT / "site" / windows_zip.PIN).exists():
        pin = json.loads(read("site/" + windows_zip.PIN))
        if pin["tag_name"] == tag:
            pair = windows_zip.confirmed(site, pin)
            extra = [dict(name=a["name"], bytes=a["size"], sha256=a["digest"][7:])
                     for a in pair.values()]
            row = dict(row, files=row["files"] + extra)
    note_archive.check_downloads(row, match, site)
    pins = {item["name"]: item for item in row["files"]}
    installers = [site["installer_override"][k]["name"] for k in ("synth", "fx")]
    groups = {"SHA256SUMS.txt": installers + site["source_assets"]}
    if windows_zip.SUMS in pins:
        windows_zip.check_archive(ROOT / "site", site, row)
        groups[windows_zip.SUMS] = list(windows_zip.names(site).values())
    if note_archive.SESSIONS_SUMS in pins:
        bank = note_archive.sessions_name(tag, site["windows_sessions"]["total"])
        groups[note_archive.SESSIONS_SUMS] = [bank]
    if set(pins) != set(groups).union(*groups.values()):
        raise ValueError("Release groups disagree with archive")
    return groups, pins


def check_manifest(name, data, expected):
    entries = {}
    for line in data.decode("utf-8-sig").splitlines():
        match = re.fullmatch(r"([a-fA-F0-9]{64})[ \t]+\*?([^\s]+)", line)
        if not match or match[2] in entries:
            raise ValueError(f"{name}: malformed or duplicate entry")
        entries[match[2]] = match[1].lower()
    if entries != expected:
        raise ValueError(f"{name}: incorrect members or digests")


def check_assets(site, release, downloads):
    tag = site["release_tag"]
    if (release["draft"] is not False or release["prerelease"] is not False
            or release["tag_name"] != tag or release["html_url"] != GITHUB + tag):
        raise ValueError(f"Expected public release {tag}")
    groups, pins = release_groups(site)
    if not isinstance(release["assets"], list):
        raise ValueError("Expected a GitHub asset list")
    assets = {a["name"]: a for a in release["assets"]}
    if len(assets) != len(release["assets"]) or set(assets) != set(pins):
        raise ValueError("Missing, extra or duplicate GitHub assets")
    for name, pin in pins.items():
        asset = assets[name]
        url = f"{site['repo_url']}/releases/download/{tag}/{name}"
        if (asset["state"] != "uploaded" or type(asset["size"]) is not int
                or asset["size"] != pin["bytes"] or asset["digest"] != "sha256:" + pin["sha256"]
                or asset["browser_download_url"] != url):
            raise ValueError(f"GitHub asset differs from archive: {name}")
    if downloads:
        for name, pin in pins.items():
            if name in groups:
                continue
            path = downloads / name
            h = hashlib.sha256()
            with path.open("rb") as stream:
                for block in iter(lambda: stream.read(1024 * 1024), b""):
                    h.update(block)
            if path.stat().st_size != pin["bytes"] or h.hexdigest() != pin["sha256"]:
                raise ValueError(f"Local asset mismatch: {name}")
    for name, members in groups.items():
        if downloads:
            data = (downloads / name).read_bytes()
        else:
            with urllib.request.urlopen(assets[name]["browser_download_url"], timeout=30) as reply:
                data = reply.read(pins[name]["bytes"] + 1)
        if len(data) != pins[name]["bytes"] or hashlib.sha256(data).hexdigest() != pins[name]["sha256"]:
            raise ValueError(f"Checksum file mismatch: {name}")
        check_manifest(name, data, {member: pins[member]["sha256"] for member in members})
    return len(assets)


def check_published(site, downloads):
    count = check_assets(site, fetch(API), downloads)
    for url, path in (("https://errasynth.pages.dev/version.json", "site/version.json"),
                      ("https://raw.githubusercontent.com/Erraticer/errasynth/main/latest.json", "latest.json")):
        actual = fetch(url)
        expected = json.loads(read(path))
        for key in ("version", "url", "commit"):
            if key in expected and actual.get(key) != expected[key]:
                raise ValueError(f"{url} {key} mismatch: {actual.get(key)!r} vs {expected[key]!r}")
    print(f"PASS GitHub latest, {count} assets and both public update feeds")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build-dir", type=Path)
    parser.add_argument("--package", type=Path)
    parser.add_argument("--smoke", action="store_true", help="run Windows test probes and packaged Bridge")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--snapshot", type=Path, help="offline GitHub release JSON replay with --downloads")
    mode.add_argument("--published", action="store_true", help="check the public release after site deployment")
    parser.add_argument("--downloads", type=Path, help="local release files including all checksum manifests")
    parser.add_argument("--fx-only", action="store_true", help="skip synth Bridge files for FX packaging")
    args = parser.parse_args()
    if args.fx_only and (not args.package or args.smoke):
        parser.error("--fx-only requires --package and excludes --smoke")
    if args.smoke and not (args.build_dir and args.package):
        parser.error("--smoke requires --build-dir and --package")
    if args.downloads and not (args.published or args.snapshot):
        parser.error("--downloads requires --published or --snapshot")
    if args.snapshot and not args.downloads:
        parser.error("--snapshot requires --downloads")

    def run(*cmd):
        if args.smoke:
            if sys.platform != "win32":
                parser.error("--smoke requires Windows")
            from release_smoke import run as isolated
            isolated(args.build_dir.resolve(), ROOT, *cmd)
        else:
            subprocess.run(cmd, cwd=ROOT, check=True)

    python = [sys.executable, "-B", "-X", "utf8"]
    run(*python, "tools/check_surface.py")
    dev, site = check_facts()
    commit = check_package(args.package, dev, args.fx_only) if args.package else None
    if args.build_dir:
        check_build(args.build_dir, dev, commit if args.smoke else None,
                    args.package.name.endswith("_dirty") if args.smoke else None)
    if args.smoke:
        build = args.build_dir.resolve()
        probe = build / "ErraAgentProbe.exe"
        bridge = args.package.resolve() / "AgentBridge/ErraSynthBridge.exe"
        for src, dst in (("tools/skills/errasynth/SKILL.md", "errasynth/SKILL.md"),
                         ("docs/AGENT_QUICKSTART_ZH.md", "docs/AGENT_QUICKSTART_ZH.md"),
                         ("tools/monitor_errasynth.ps1", "monitor_errasynth.ps1")):
            if (bridge.parent / dst).read_bytes() != (ROOT / src).read_bytes():
                raise ValueError(f"Stale packaged Bridge file: {dst}")
        run(*python, "tools/agent_design_test.py")
        run(*python, "tools/agent_discovery_test.py")
        run(*python, "tools/agent_prune_test.py")
        run(*python, "tools/agent_selection_test.py")
        run(build / "ErraReliabilityTest.exe")
        run(*python, "tools/frame_reuse_test.py", build)
        run(probe, "--ai-lfo")
        run(probe, "--frame-editor")
        run(probe, "--wave-preview")
        run(probe, "--wave-chain")
        run(probe, "--fx-editor")
        run(probe, "--voice-counts")
        for test in ("agent_shutdown_test", "isolated_analysis_test", "complex_analysis_test",
                     "harmonic_cutoff_test", "wave_endpoint_test", "frame_blend_test"):
            run(*python, f"tools/{test}.py", probe)
        run(*python, "tools/agent_workflow_test.py", probe, "--query", "GrowlVowel", "--bridge", bridge)
        run(*python, "tools/agent_startup_test.py", probe, bridge)
        run(*python, "tools/agent_skill_test.py", bridge)
    if args.snapshot:
        release = json.loads(args.snapshot.read_text(encoding="utf-8-sig"))
        count = check_assets(site, release, args.downloads)
        print(f"PASS offline snapshot {site['release_tag']}, {count} assets. Latest and feeds not queried.")
    if args.published:
        check_published(site, args.downloads)


if __name__ == "__main__":
    try:
        main()
    except urllib.error.HTTPError as error:
        sys.exit(f"Online check incomplete: HTTP {error.code} at {error.url.split('?')[0]}")
    except (OSError, ValueError, KeyError, TypeError, subprocess.CalledProcessError) as error:
        sys.exit(f"Release check failed: {error}")
