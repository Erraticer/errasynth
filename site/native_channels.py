"""Approved application channels. The release archive owns names, digests and build IDs."""
import hashlib
from html import escape
import json
from pathlib import Path
import re
from string import Template

from note_archive import REPO, REV

ORIGIN = "https://errasynth.pages.dev"
APPLE = "macos-arm64"
INTEL = "macos-x86_64"
LINUX = "linux-x86_64"
CHANNELS = (APPLE, INTEL, LINUX)
MAC_CPUS = {
    "macOS arm64": (APPLE,),
    "macOS x86_64": (INTEL,),
    "macOS arm64 + x86_64": (APPLE, INTEL),
}
OLDER = {"v0.4.15-macos-beta.1", "v0.4.23-linux-pilot.1"}
WASMTIME = "wasmtime-v49.0.1-src.tar.gz"


def mac_platform(files):
    """Derive a Mac release's architectures only from the attached binary ZIPs."""
    chips = tuple(key for key in (APPLE, INTEL) if any(
        "-macOS-" + key.split("-")[1] + "-" in f["name"] and f["name"].endswith(".zip")
        for f in files))
    for label, keys in MAC_CPUS.items():
        if keys == chips:
            return label
    raise ValueError("No supported Mac architecture in this release")


def package(channel, version, commit):
    if channel == LINUX:
        stem = f"ErraSynth-{version}-Linux-x86_64-pilot-{commit[:10]}"
        return stem + ".tar.gz", [stem + "-project-source.tar.gz", stem + "-patched-source.tar.gz"]
    if channel not in (APPLE, INTEL):
        raise ValueError("Unknown native architecture")
    stem = f'ErraSynth-{version}-macOS-{channel.split("-")[1]}-experiment'
    return stem + ".zip", [stem + "-source.tar.gz"]


LINUX_SUMS = "SHA256SUMS-With-Sessions.txt"


def with_sessions(binary):
    return binary.removesuffix(".tar.gz") + "-with-sessions.tar.gz"


def mac_files(platform, version, commit):
    names = ["SHA256SUMS", WASMTIME]
    for token in MAC_CPUS[platform]:
        binary, sources = package(token, version, commit)
        names.extend([binary, *sources])
    return names


def feed(key, row):
    return {"version": row["tag"].split("-", 1)[0][1:], "platform": key,
            "url": ORIGIN + "/#" + key, "commit": row["build"]}


def no_duplicate_keys(items):
    if len(dict(items)) != len(items):
        raise ValueError("Duplicate feed field")
    return dict(items)


def approved(site, facts, rows, history):
    """Reject orphan files, unconfirmed platforms and cross-architecture links."""
    root = Path(site)
    selected = facts.get("native_channels", {})
    if (not isinstance(selected, dict) or set(selected) - set(CHANNELS)
            or not all(isinstance(tag, str) for tag in selected.values())):
        raise ValueError("Unexpected native update channel")
    filenames = {f"version-{channel}.json" for channel in selected}
    if filenames != {p.name for p in root.glob("version-*.json")}:
        raise ValueError("Native files and active channels must agree")
    checks = {(e["target"], e["tag"], e["commit"]) for e in history if "tag" in e and "run" in e}
    catalog = {}
    for row in rows:
        tag = row["tag"]
        if not row["prerelease"] or tag in OLDER:
            continue
        targets = (LINUX,) if row["platform"] == "Ubuntu 24.04 x86_64" else MAC_CPUS.get(row["platform"], ())
        if (not targets or not REV.fullmatch(row.get("build", ""))
                or tuple(map(int, tag[1:].split("-", 1)[0].split("."))) < (0, 4, 30)):
            raise ValueError(f"Missing native architecture or build for {tag}")
        for key in targets:
            if (key, tag, row["build"]) not in checks:
                raise ValueError(f"No native build check for {key} in {tag}")
            catalog[key, tag] = row
    active = {}
    for key, tag in selected.items():
        row = catalog.get((key, tag))
        if (row is None or facts["release_state"] != "public" or facts["repo_url"] != REPO
                or facts["site_url"] != ORIGIN or row["url"] != REPO + "/releases/tag/" + tag):
            raise ValueError(f"Unverified release for {key}")
        path = root / f"version-{key}.json"
        if not path.is_file() or path.is_symlink() or path.stat().st_size > 1024:
            raise ValueError(f"Invalid feed file for {key}")
        raw = json.loads(path.read_text("utf8"), object_pairs_hook=no_duplicate_keys)
        if raw != feed(key, row):
            raise ValueError(f"Incorrect version, platform, URL, build or extra keys for {key}")
        active[key] = row
    return active


def load(site, facts):
    import platform_timeline
    rows = json.loads((Path(site) / "release-history.json").read_text("utf8"))
    import release_pages
    release_pages.validate(rows, facts)
    return approved(site, facts, rows, platform_timeline.load(site, rows))


def verify_payload(directory, row):
    """Match a release's files to the public record and its separate checksum table."""
    directory = Path(directory)
    expected = {item["name"]: item for item in row["files"]}
    for name, item in expected.items():
        p = directory / name
        if p.name != name or p.is_symlink() or not p.is_file() or p.stat().st_size != item["bytes"]:
            raise ValueError(f"Missing or invalid file {name}")
        with p.open("rb") as f:
            digest = hashlib.file_digest(f, "sha256").hexdigest()
        if digest != item["sha256"]:
            raise ValueError(f"Checksum mismatch for {name}")
    # A Linux bundle's one-line check must never replace the original four-file list.
    main = {k: a["sha256"] for k, a in expected.items() if k not in ("SHA256SUMS", LINUX_SUMS)}
    tables = {"SHA256SUMS": main}
    if LINUX_SUMS in expected:
        binary, _ = package(LINUX, feed(LINUX, row)["version"], row["build"])
        bundle = with_sessions(binary)
        if bundle not in main:
            raise ValueError("Missing Linux Sessions bundle")
        tables[LINUX_SUMS] = {bundle: main.pop(bundle)}
    for filename, wanted in tables.items():
        listed = {}
        for line in (directory / filename).read_text("ascii").splitlines():
            m = re.fullmatch(r"([a-f0-9]{64})  ([A-Za-z0-9_.-]+)", line)
            if not m or m[2] in listed:
                raise ValueError(f"Invalid or duplicate {filename} record")
            listed[m[2]] = m[1]
        if listed != wanted:
            raise ValueError(f"Incorrect file set for {filename}")


def panel(site, channel, row):
    template = Template((Path(site) / "_native-panel.html").read_text(encoding="utf8"))
    version = feed(channel, row)["version"]
    commit = row["build"]
    binary, sources = package(channel, version, commit)
    items = {f["name"]: f for f in row["files"]}
    files = REPO + "/releases/download/" + row["tag"] + "/"
    linux = channel == LINUX
    key = {APPLE: "mac", INTEL: "intel", LINUX: "linux"}[channel]
    title = {APPLE: "Apple Silicon · arm64", INTEL: "Intel Mac · x86_64", LINUX: "Ubuntu 24.04 · x86_64"}[channel]
    label = {APPLE: "Apple Silicon", INTEL: "Intel Mac", LINUX: "Linux"}[channel]
    serial = row["tag"].rsplit(".", 1)[1]
    sums = "SHA256SUMS"
    alternative = secondary_check = other_table = ""
    sums_title = "SHA256SUMS"
    summary_zh = "把选中的程序包和 SHA256SUMS 放在同一目录。在此打开终端，确认校验结果为 OK 后再解压。"
    summary_en = "Save your ZIP and SHA256SUMS together. Run this in that folder and wait for OK before extracting."
    download_zh = ("Apple Silicon" if channel == APPLE else "Intel") + " 实验版 ZIP"
    download_en = label + " Beta ZIP"
    steps = ""
    if linux:
        product_zh = "独立版和 VST3 乐器。无 FX、VST2 或音频转 MIDI。"
        product_en = "Standalone and VST3 instrument. No FX, VST2 or audio-to-MIDI."
        risk_zh = "未签名，无安装器。真实声卡、DAW 和 XWayland 待验证。先备份，用空白工程试用。"
        risk_en = "Unsigned, no installer. Real audio hardware, DAWs and XWayland are untested. Back up and use a blank project."
        install_zh = "退出独立版和宿主，备份音色。解压到新目录，保留 Modules 和 AgentBridge。运行 ./Standalone/ErraSynth。宿主扫描 VST3 目录，只保留一份完整的 ErraSynth.vst3。"
        install_en = "Quit the standalone app and DAW. Back up your sounds. Extract into a new folder and keep Modules and AgentBridge. Run ./Standalone/ErraSynth. Point the host at VST3. Scan only one ErraSynth.vst3 bundle."
        update_zh = "更新检查需要系统 HTTPS 和 CA 证书，只打开 Linux 下载区，不会替换文件。无离线 Draft。Sessions 音色库单独下载。"
        update_en = "Updates require system HTTPS support and CA certificates. The prompt opens Linux downloads without replacing files. No offline Draft. Sessions is a separate download."
        verify = "sha256sum"
        download_zh, download_en = "下载实验版 tar.gz", "Linux Pilot"
        summary_zh = "将乐器包和 SHA256SUMS 放入同一目录。在此打开终端，确认校验结果为 OK 再解压。"
        summary_en = "Save the archive and SHA256SUMS together. Run this in that folder and wait for OK before extracting."
        if LINUX_SUMS in items:
            light, binary = binary, with_sessions(binary)
            sums = LINUX_SUMS
            product_zh = "独立乐器和 VST3，均带 Bridge 1.15.2。无 FX、VST2 或音频转 MIDI。"
            product_en = "Standalone and VST3 instrument with Bridge 1.15.2. No FX, VST2 or audio-to-MIDI."
            download_zh = "下载程序和 1,616 个预设"
            download_en = "Get app + 1,616 presets"
            size = f'{items[light]["bytes"] / 1048576:.1f} MiB'
            alternative = (f'<a class="light-download" id="linux-light-download" href="{files}{light}" '
                           'aria-describedby="linux-title linux-risk" '
                           f'data-zh="已有音色库？仅下载程序 · {size}">Have the library? App only · {size}</a>')
            sums_title = "Full package sums"
            other_table = (f'<a id="linux-light-sums" href="{files}SHA256SUMS" '
                           'data-zh="仅程序校验表">App-only sums</a>')
            summary_zh = f"将所选程序包和对应校验表放在同一目录。只运行对应的一条命令，显示 OK 后再解压。 完整版 · {sums}"
            summary_en = f"Save the package and matching checksum file together. Run only its command. Wait for OK before extracting. With presets · {sums}"
            secondary_check = (
                '<p data-zh="仅程序 · SHA256SUMS">App only · SHA256SUMS</p>\n'
                f'        <pre><code id="linux-light-verify">grep -F \'  {light}\' SHA256SUMS | sha256sum -c -</code></pre>\n'
                f'        <p>SHA-256<br><code id="linux-light-digest">{items[light]["sha256"]}</code></p>')
            install_zh = "退出宿主和独立版，备份音色，完整解压到新目录。首次使用完整版，在解压目录运行 ./Start-with-Sessions.sh。已设置的内容目录优先。两种包均可运行 ./Standalone/ErraSynth。"
            install_en = "Back up, close the host and app, and extract to a new folder. On a fresh setup run ./Start-with-Sessions.sh from the full package. A saved content path takes priority. Both packages support ./Standalone/ErraSynth."
            steps = ('<p data-zh="宿主只扫描一份完整的 VST3。用随包音色时，将 SETTINGS → CONTENT 指向 Sessions 目录，在 PRESETS → Options 刷新。已有个人音色时只补缺失文件。">'
                     'Scan only one copy of the complete VST3. To use the bundled presets, point SETTINGS → CONTENT at Sessions and refresh under PRESETS → Options. Keep your edits by copying only missing presets.</p>')
            update_zh = "保留 Modules 和 AgentBridge。更新检查需 HTTPS 和系统 CA 证书。更新提示只打开下载页，需手动换包。无离线 Draft。"
            update_en = "Keep Modules and AgentBridge. Checking for updates requires HTTPS and system CA certificates. The prompt opens this page for a manual update. No offline Draft."
        guide_zh, guide_en = "LINUX_ZH.md", "LINUX_FIRST.md"
    else:
        product_zh = "需要 macOS 13 或更高版本。乐器和 FX 均含独立版、VST3 和 AU。"
        product_en = "Requires macOS 13 or later. Synth and FX in standalone, VST3 and AU formats."
        risk_zh = "临时签名，未经 Apple 公证，系统可能拦截。真实 DAW 兼容性待验证。请先备份，只用空白工程试用。"
        risk_en = "Ad hoc signed, not notarized. macOS may block it. DAW testing is limited. Back up first and try a blank project only."
        install_zh = "退出宿主和独立版，备份音色。解压到新目录，整体替换同架构的应用、VST3 或 AU 包，不要合并资源目录。重开宿主后重新扫描插件。"
        install_en = "Quit the host and standalone apps. Back up your presets and unzip into a new folder. Replace entire app, VST3 or AU bundles for this chip. Don’t merge resources. Restart the host and rescan."
        update_zh = "更新提示按芯片打开下载区，需手动换包。无音频转 MIDI 或离线 Draft。Sessions 音色库单独下载。若系统拦截，请停止并反馈，保留系统安全设置。"
        update_en = "The update prompt opens downloads for your chip. Replace the app and plug-ins manually. No audio-to-MIDI or offline Draft. Sessions is separate. If macOS blocks the file, stop and report it. Keep security settings intact."
        verify = "shasum -a 256"
        guide_zh = guide_en = "MACOS_BUILD.md"
    tag = row["tag"]
    docs = f"{REPO}/blob/{tag}/docs/"

    def file_link(name, zh, en):
        if name not in items:
            raise ValueError("Missing native source archive")
        return f'<a href="{files}{escape(name)}" data-zh="{zh}">{en}</a>'
    links = [file_link(sources[0], "项目源码", "Project source")]
    if linux:
        links.append(file_link(sources[1], "已打补丁的依赖", "Patched dependencies"))
    links.append(file_link(WASMTIME, "Wasmtime 源码", "Wasmtime source"))
    rendered = template.substitute(
        key=key, title=title, version=version, serial=serial,
        stage="Pilot" if linux else "Beta", download_zh=download_zh, download_en=download_en,
        alternative=alternative, sums_title=sums_title, other_table=other_table,
        sums_zh="完整版校验表" if alternative else sums_title,
        summary_zh=summary_zh, summary_en=summary_en, secondary_check=secondary_check, steps=steps,
        owner="linux-pilot" if linux else key + "-beta",
        product_zh=product_zh, product_en=product_en, risk_zh=risk_zh, risk_en=risk_en,
        install_zh=install_zh, install_en=install_en, filename=binary, url=files + binary,
        size=f'{items[binary]["bytes"] / 1048576:.1f}\u00a0MiB', release=row["url"],
        digest=items[binary]["sha256"], sums=files + sums, table=sums, verify=verify,
        sources=" ".join(links), update_zh=update_zh, update_en=update_en,
        guide_zh=docs + guide_zh, guide_en=docs + guide_en,
        tag=tag, tree=f"{REPO}/tree/{tag}",
        code=REPO + "/tree/" + commit, rev=commit[:10],
        feedback=(f'<a href="{REPO}/issues/1" id="linux-feedback" data-zh="反馈到 GitHub Issue #1">GitHub Issue #1</a>' if linux else ""),
    )
    return "\n".join(line for line in rendered.splitlines() if line.strip())


def render(site, html, active, check=False):
    """The original beta/pilot remain the fallback for an unselected channel."""
    for key in CHANNELS:
        before, after = f"<!-- native:{key} -->", f"<!-- /native:{key} -->"
        if html.count(before) != 1 or html.count(after) != 1:
            raise ValueError(f"Missing or duplicate native region for {key}")
        start, _, tail = html.partition(before)
        block, _, end = tail.partition(after)
        if not end:
            raise ValueError(f"Malformed native region {key}")
        if key in active:
            desired = panel(site, key, active[key])
            if check and block.strip() != desired:
                raise ValueError(f"Stale download or checksum for {key}")
            html = start + before + "\n" + desired + "\n      " + after + end
        elif 'class="native-card"' in block:
            raise ValueError(f"Rebuild after withdrawing {key}")
    return html
