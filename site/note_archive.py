"""Offline, version-pinned files and development milestones for the public archive."""
from collections import Counter
from datetime import date
from hashlib import sha256
from html import escape
from itertools import groupby
import re

REPO = "https://github.com/Erraticer/errasynth"
REV = re.compile(r"[0-9a-f]{40}")
PICTURE = re.compile(r"[a-z0-9]+(?:-[a-z0-9]+)*(?:\.webp)?")
SESSIONS_SUMS = "SHA256SUMS-Sessions.txt"
WINDOWS_SUMS = "SHA256SUMS-Windows-ZIP.txt"
DIGEST = re.compile(r"[0-9a-f]{64}")


def bilingual(record):
    return (isinstance(record, dict) and set(record) == {"zh", "en"}
            and all(isinstance(v, str) and v.strip() for v in record.values()))


def valid_detail(note):
    if not isinstance(note, dict) or not bilingual({k: v for k, v in note.items()
                                                     if k not in ("image", "caption")}):
        return False
    if "image" not in note:
        return "caption" not in note
    return (isinstance(note["image"], str) and PICTURE.fullmatch(note["image"])
            and ("caption" not in note or bilingual(note["caption"])))


def name_for(image):
    return image if image.endswith(".webp") else image + ".png"


def windows_sources(version):
    # These releases ship the same compiler archive under their own release tag.
    kit = "0.4.24" if version in ("0.4.25", "0.4.26", "0.4.27", "0.4.28", "0.4.29", "0.4.30", "0.4.31") else version
    return [f"errasynth-source-{version}.tar.gz", f"errasynth-vital-source-{version}.tar.gz",
            f"ErraSynth-ModuleKit-Windows-source-{kit}.zip"]


def sessions_name(tag, count):
    return f"ErraSynth-Sessions-{count}-{tag}.zip"


def check_downloads(row, match, facts):
    """Require exactly the recorded release's own packages, not nearby candidate files."""
    version, channel, number = match.groups()
    tag, build = row["tag"], row.get("build")
    files = row.get("files")
    if not isinstance(files, list) or not files or facts["repo_url"] != REPO:
        raise ValueError(f"Missing public attachments or invalid origin for {tag}")
    for f in files:
        if (not isinstance(f, dict) or set(f) != {"name", "bytes", "sha256"}
                or not isinstance(f["name"], str) or type(f["bytes"]) is not int
                or f["bytes"] <= 0 or not isinstance(f["sha256"], str)
                or not DIGEST.fullmatch(f["sha256"])):
            raise ValueError(f"Missing or malformed public attachment in {tag}")
    names = [f["name"] for f in files]
    if channel == "macos-beta" and tag == "v0.4.15-macos-beta.1":
        if "build" in row or row["platform"] != "macOS arm64":
            raise ValueError("A Mac build cannot inherit a Windows revision")
        expected = [f"ErraSynth-{version}-macOS-arm64-beta.{number}.zip",
                    f"ErraSynth-{version}-macOS-source-beta.{number}.tar.gz",
                    "README-macOS.md", "SHA256SUMS.txt"]
    elif not isinstance(build, str) or not REV.fullmatch(build):
        raise ValueError(f"Invalid build for {tag}")
    elif channel == "macos-beta":
        import native_channels as native
        if row["platform"] != native.mac_platform(files):
            raise ValueError("Mac architecture and binary disagree")
        expected = native.mac_files(row["platform"], version, build)
    elif channel == "linux-pilot":
        stem = f"ErraSynth-{version}-Linux-x86_64-pilot-{build[:10]}"
        wasmtime = [n for n in names if re.fullmatch(r"wasmtime-v\d+\.\d+\.\d+-src\.tar\.gz", n)]
        if len(wasmtime) != 1:
            raise ValueError("Missing Wasmtime source")
        expected = [stem + suffix + ".tar.gz" for suffix in ("", "-project-source", "-patched-source")]
        expected += ["SHA256SUMS", *wasmtime]
        import native_channels as native
        if tag == "v0.4.30-linux-pilot.1" or native.LINUX_SUMS in names:
            if tag in native.OLDER:
                raise ValueError("The original Ubuntu pilot has no bundled library")
            bundle = native.with_sessions(stem + ".tar.gz")
            expected += [bundle, native.LINUX_SUMS]
    else:
        expected = [f"ErraSynth{fx}_Setup_{tag}_{build[:7]}.exe" for fx in ("", "_FX")]
        sources = windows_sources(version)
        number = tuple(map(int, version.split(".")))
        expected += sources if number >= (0, 4, 24) else sources[:2]
        if number >= (0, 4, 6):
            expected.append("SHA256SUMS.txt")
        # .27 originally had six assets. Its two ZIPs arrived after the release.
        # From .28 onward the two Windows ZIPs and the independent library are
        # required. The .27 ZIP pair is accepted only when its separate table
        # is actually present because the original release shipped without it.
        bundled = tag in ("v0.4.28", "v0.4.29", "v0.4.30")
        if bundled or (number == (0, 4, 27) and WINDOWS_SUMS in names) or (number > (0, 4, 30) and WINDOWS_SUMS in names):
            expected += [f"ErraSynth{fx}_Windows_x64_{tag}_{build[:7]}.zip" for fx in ("", "_FX")]
            expected.append(WINDOWS_SUMS)
        if bundled or (number > (0, 4, 30) and SESSIONS_SUMS in names):
            count = 1616 if bundled else facts["windows_sessions"]["total"]
            expected += [sessions_name(tag, count), SESSIONS_SUMS]
    if Counter(expected) != Counter(names):
        raise ValueError(f"Unexpected, missing or duplicate public file in {tag}")
    pins = []
    if tag == facts["release_tag"]:
        if channel or facts["source_assets"] != windows_sources(version):
            raise ValueError("Public source names and current downloads disagree")
        override = facts.get("installer_override")
        if override:
            if not build.startswith(override["commit"]):
                raise ValueError("Public build and current downloads disagree")
            pins = [override["synth"], override["fx"]]
    for key in ("linux_pilot", "mac_prerelease"):
        if tag == facts[key]["tag"]:
            pins = [facts[key]]
    indexed = {a["name"]: a for a in files}
    if channel == "linux-pilot" and native.LINUX_SUMS in indexed:
        item, manifest = indexed[bundle], indexed[native.LINUX_SUMS]
        line = (item["sha256"] + "  " + bundle + "\n").encode("ascii")
        if len(line) != manifest["bytes"] or sha256(line).hexdigest() != manifest["sha256"]:
            raise ValueError("The Linux bundle requires its own matching checksum")
    if SESSIONS_SUMS in indexed:
        bank, = [f for f in files if f["name"].startswith("ErraSynth-Sessions-")]
        sums = indexed[SESSIONS_SUMS]
        line = f'{bank["sha256"]}  {bank["name"]}'.encode("ascii")
        if not any(len(data) == sums["bytes"] and sha256(data).hexdigest() == sums["sha256"]
                   for data in (line + b"\n", line + b"\r\n")):
            raise ValueError(f"Incorrect Sessions checksum file in {tag}")
    for pin in pins:
        a = indexed.get(pin["name"])
        if not a or a["sha256"] != pin["sha256"] or a["bytes"] != int(str(pin["bytes"]).replace(",", "")):
            raise ValueError(f"Archived and current download disagree for {tag}")


def check_development(data, rows):
    """Keep examples strictly separate from releases. A milestone has no package or tag."""
    if not isinstance(data, dict) or set(data) != {"early", "between"}:
        raise ValueError("Expected early and between-release history")
    identifiers = set()
    first = min(row["date"] for row in rows)
    for kind, group in data.items():
        if not isinstance(group, list) or not group:
            raise ValueError(f"Missing {kind} milestones")
        prev = date.min
        for item in group:
            stamp, sha = item["date"], item["commit"]
            when = date.fromisoformat(stamp)
            if (when.isoformat() != stamp or when < prev or not REV.fullmatch(sha)
                    or sha[:7] in identifiers or (kind == "early" and stamp > first)
                    or (kind == "between" and stamp < first)):
                raise ValueError(f"Invalid development entry {sha}")
            prev = when
            identifiers.add(sha[:7])
            content = {k: v for k, v in item.items() if k not in ("date", "commit")}
            if "screens" in content:
                content.pop("screens")
                if content and not bilingual(content):
                    raise ValueError(f"Invalid development caption {sha}")
                images = item["screens"]
                if (not isinstance(images, list) or not images or not all(
                        valid_detail(i) and "image" in i and "caption" not in i
                        and i["image"].startswith(stamp + "-" + sha[:7] + "-") for i in images)):
                    raise ValueError(f"Invalid historical screenshot {sha}")
            elif not bilingual(content):
                raise ValueError(f"Invalid development note {sha}")


def figure(folder, item, language):
    src = f'/assets/notes/{folder}/{name_for(item["image"])}'
    description = escape(item.get("caption", item)[language])
    caption = f'<figcaption>{description}</figcaption>' if "caption" in item or folder == "early" else ""
    return (f'<figure><a class="screen" href="{src}"><img loading="lazy" decoding="async" '
            f'src="{src}" alt="{description}"></a>{caption}</figure>')


def file_list(row, kind, language, latest):
    zh = language == "zh"
    title = "下载与校验" if zh else "Downloads & checksums"
    tag = row["tag"]
    build = row.get("build")
    notes = {
        "macos": ("仅限 Apple Silicon。临时签名，未经公证。请先备份，在空白工程试用。",
                  "Apple Silicon only. Ad-hoc signed and not notarized. Back up first and use an empty project."),
        "linux": ("未签名的 Ubuntu 24.04 x86_64 实验版。真实声卡和宿主仍待验证。",
                  "Unsigned Ubuntu 24.04 x86_64 pilot. Hardware audio and DAW testing is still needed."),
        "windows": (("未签名。升级前请保存工程并关闭宿主。" if latest else
                     "这是旧版。请先备份工程，保留项目依赖的插件。"),
                    ("Unsigned. Save projects and close hosts before upgrading." if latest else
                     "Archived build. Back up projects and keep the plug-ins they depend on.")),
    }
    hint = notes[kind][0 if zh else 1]
    if kind == "macos" and build:
        hint = ("请按芯片选包。临时签名，未经公证。请备份后用空白工程试用。" if zh else
                "Match your Mac chip. Ad hoc signed and not notarized. Back up and use a blank project.")
    commit = (('构建 ' if zh else 'Build ') + f'<a class="sha" href="{REPO}/commit/{build}">{build[:7]}</a> · '
              if build else "")
    parts = [f'<details class="files"><summary>{title} · {len(row["files"])}</summary>',
             f'<p>{hint}</p><div class="provenance">{commit}SHA-256</div>']
    for item in row["files"]:
        name = item["name"]
        url = f"{REPO}/releases/download/{tag}/{name}"
        size = f'{item["bytes"]:,}' + (" 字节" if zh else " bytes")
        parts.append(f'<div class="file"><a href="{url}">{name}</a><span>{size}</span>'
                     f'<code>{item["sha256"]}</code></div>')
    return "".join(parts) + "</details>"


def development(data, language):
    zh = language == "zh"
    title = "0.4.0 公开发布前" if zh else "Before the 0.4.0 release"
    intro = ("最早的代码已经标为 0.4.0。以下按提交时间排列，图片旁的短号指向所拍构建的源码。" if zh else
             "The first commit already used 0.4.0. Entries follow commit order. "
             "The ID beside each screenshot links to the source of the build shown.")
    label = "版本之间" if zh else "Between releases"
    desc = ("这里收录开发和预览阶段的改动。公开发布的版本见上方列表。" if zh else
            "These are development and preview changes. Public releases are listed above.")
    def item(entry):
        commit = entry["commit"]
        stamp = entry["date"]
        if "screens" in entry:
            body = f'<p>{escape(entry[language])}</p>' if language in entry else ""
            body += '<div class="capture">Windows · VST3</div>'
            body += "".join(figure("early", shot, language) for shot in entry["screens"])
        else:
            body = f'<p>{escape(entry[language])}</p>'
        return (f'<article id="c-{commit[:7]}"><div><time datetime="{stamp}">{stamp}</time>'
                f'<a class="sha" href="{REPO}/commit/{commit}">{commit[:7]} ↗</a></div>'
                f'<div>{body}</div></article>')
    # Direct jumps to the most useful visual examples. Full figures stay in date order.
    gallery_label = "早期界面" if zh else "Early interfaces"
    jumps, days = [], set()
    for record in data["early"]:
        if "screens" not in record or record["date"] in days:
            continue
        days.add(record["date"])
        picture = record["screens"][-1]
        src = "/assets/notes/early/" + name_for(picture["image"])
        short = record["commit"][:7]
        stamp = record["date"][5:].replace("-", ".")
        page = picture["image"].split("-")[4].upper()
        if "-rebuilt" in picture["image"]:
            page = "重建" if zh else "Rebuilt"
        jumps.append(f'<a href="#c-{short}"><img loading="lazy" decoding="async" src="{src}" alt="">'
                     f'<span>{stamp} · {page} <i aria-hidden="true">↘</i></span></a>')
    parts = [f'<div id="timeline"><section id="early" aria-labelledby="early-title"><h2 id="early-title">{title}</h2>',
             f'<p class="intro">{intro}</p>',
             f'<nav class="shot-nav" aria-label="{gallery_label}">{"".join(jumps)}</nav>']
    for i, (month, entries) in enumerate(groupby(data["early"], lambda row: row["date"][:7])):
        rows = list(entries)
        text = (f'{month[:4]} 年 {int(month[5:])} 月' if zh else
                date.fromisoformat(month + "-01").strftime("%B %Y"))
        opened = " open" if i == 0 else ""
        parts.append(f'<details class="period" id="m-{month}"{opened}><summary>{text}'
                     f'<span>{len(rows)}</span></summary>')
        parts.extend(item(entry) for entry in rows)
        parts.append('</details>')
    parts.append(f'</section><details class="period" id="between"><summary>{label}'
                 f'<span>{len(data["between"])}</span></summary><p class="intro">{desc}</p>')
    parts.extend(item(entry) for entry in data["between"])
    return "\n".join(parts) + "</details></div>"
