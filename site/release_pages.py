"""Build the public bilingual archive and the Linux links from the same release records."""
from datetime import date
from html import escape
import json
from pathlib import Path
import re
from string import Template

import note_archive as archive
import windows_zip
import platform_timeline
import native_channels

PLATFORMS = {"Windows x64": "windows", **dict.fromkeys(native_channels.MAC_CPUS, "macos"),
             "Ubuntu 24.04 x86_64": "linux"}
TAG = re.compile(r"v([0-9]+\.[0-9]+\.[0-9]+)(?:-(macos-beta|linux-pilot)\.([1-9][0-9]*))?")
LANGUAGES = {
    "en": ("en", "/changelog/", "Release notes", "中文", "Download", "All", "Dates in UTC"),
    "zh": ("zh-Hans", "/zh/changelog/", "更新日志", "English", "下载", "全部", "日期按 UTC 记录"),
}


def linux_fields(pin, repo):
    rev = pin["commit"]
    m = TAG.fullmatch(pin["tag"])
    if (not m or m[2] != "linux-pilot" or not re.fullmatch("[a-f0-9]{40}", rev)
            or repo != "https://github.com/Erraticer/errasynth"):
        raise ValueError("Expected a pinned Linux pilot in the public ErraSynth repository")
    stem = f"ErraSynth-{m[1]}-Linux-x86_64-pilot-{rev[:10]}"
    if (not re.fullmatch(r"wasmtime-v[0-9]+\.[0-9]+\.[0-9]+-src\.tar\.gz", pin["wasmtime"])
            or pin["name"] != stem + ".tar.gz" or type(pin["bytes"]) is not int or pin["bytes"] <= 0
            or not re.fullmatch("[0-9a-f]{64}", pin["sha256"])):
        raise ValueError("Invalid Linux x86_64 archive, revision, size or SHA-256")
    return {
        "LINUX_VERSION": m[1], "LINUX_PILOT": m[3],
        "LINUX_REV": rev, "LINUX_SHORT": rev[:10], "LINUX_NAME": pin["name"],
        "LINUX_WASMTIME": pin["wasmtime"], "LINUX_STEM": stem, "LINUX_SIZE": f'{pin["bytes"] / 1048576:.1f} MiB',
        "LINUX_SHA256": pin["sha256"], "LINUX_RELEASE": f'{repo}/releases/tag/{pin["tag"]}',
        "LINUX_FILES": f'{repo}/releases/download/{pin["tag"]}/',
    }


def validate(rows, facts):
    """An archived release has a public tag, UTC date and two editorial summaries."""
    repo = facts["repo_url"]
    seen = set()
    platforms = {None: "windows", "macos-beta": "macos", "linux-pilot": "linux"}
    prev = date.max
    current = tuple(map(int, facts["version"].split(".")))
    for row in rows:
        if set(row) - {"details", "build", "files"} != {"tag", "date", "url", "platform", "prerelease", "zh", "en"}:
            raise ValueError("Release archive only accepts published summaries")
        tag = row["tag"]
        match = TAG.fullmatch(tag)
        published = date.fromisoformat(row["date"])
        if (not match or tag in seen or row["url"] != f"{repo}/releases/tag/{tag}"
                or row["date"] != published.isoformat() or published > prev
                or row["prerelease"] is not bool(match[2])
                or PLATFORMS.get(row["platform"]) != platforms[match[2]]
                or tuple(map(int, match[1].split("."))) > current
                or not all(isinstance(row[l], str) and row[l].strip() for l in LANGUAGES)):
            raise ValueError(f"Invalid release archive entry {tag!r}")
        notes = row.get("details")
        if not isinstance(notes, list) or not notes or not all(map(archive.valid_detail, notes)):
            raise ValueError(f"Missing or invalid release details in {tag}")
        archive.check_downloads(row, match, facts)
        prev = published
        seen.add(tag)
    if not {facts["release_tag"], facts["mac_prerelease"]["tag"]} <= seen:
        raise ValueError("The current Windows and Mac releases must be in the archive")
    return facts["linux_pilot"]["tag"] in seen


def render(template, rows, facts, language, milestones, work):
    origin = facts["site_url"].rstrip("/")
    zh = language == "zh"
    lang, route, title, other, download, all_label, utc = LANGUAGES[language]
    alt, alt_route = LANGUAGES["zh" if language == "en" else "en"][:2]
    filters = {"all": all_label, "windows": "Windows", "macos": "macOS", "linux": "Linux"}
    present = {PLATFORMS[item["platform"]] for item in rows}
    controls = "".join(
        f'<button type="button" data-platform="{k}" aria-pressed="{str(k == "all").lower()}">{label}</button>'
        for k, label in filters.items() if k == "all" or k in present)
    entries = []
    for row in rows:
        tag = row["tag"]
        kind = PLATFORMS[row["platform"]]
        version, channel, serial = TAG.fullmatch(tag).groups()
        suffix = {"macos-beta": "Beta", "linux-pilot": "Pilot"}.get(channel)
        version += f" {suffix} {serial}" if channel else ""
        platform = {"windows": "Windows x64", "macos": "macOS · Apple Silicon",
                    "linux": "Ubuntu 24.04 x86_64"}[kind]
        if kind == "macos":
            platform = {"macOS arm64": "macOS · Apple Silicon", "macOS x86_64": "macOS · Intel",
                        "macOS arm64 + x86_64": "macOS · Apple Silicon / Intel"}[row["platform"]]
        stamp = row["date"]
        more = []
        for note in row.get("details", []):
            more.append(f'<p>{escape(note[language])}</p>')
            if "image" in note:
                more.append(archive.figure(tag, note, language))
        more.append(platform_timeline.proof_links(work, tag, language))
        more.append(archive.file_list(row, kind, language, tag == facts["release_tag"]))
        label = "更新详情" if zh else "Details"
        url_label = "本版链接" if zh else "Link to this release"
        body = (f'<details class="note"><summary>{label}</summary>{"".join(more)}</details>'
                f'<a class="perma" href="#{tag}" aria-label="{url_label} · {version}">{url_label}</a>')
        entries.append(
            f'<li id="{tag}" data-os="{kind}"><time datetime="{stamp}">{stamp}</time>'
            f'<div><h2><a href="{escape(row["url"])}">{version} <span>{platform}</span>'
            f' <i aria-hidden="true">↗</i></a></h2><p>{escape(row[language])}</p>{body}</div></li>')
    return Template(template).substitute(
        lang=lang, title=title, switch=other, alt=alt, alt_route=alt_route,
        origin=origin, route=route, download=download, filters=controls,
        home="/zh/" if zh else "/", all_label=all_label,
        platform_work=platform_timeline.render(work, language),
        utc=utc, entries="\n".join(entries), timeline=archive.development(milestones, language),
        early="0.4.0 发布前" if zh else "Before 0.4.0", between="版本之间" if zh else "Between releases",
        search="搜索版本、功能或提交号" if zh else "Search versions, features or commits",
        zoom="切换原图大小" if zh else "Toggle original size",
        close="关闭图片" if zh else "Close image", top="回到顶部" if zh else "Back to top",
        empty="没找到相关记录" if zh else "No matches", reset="清除搜索" if zh else "Clear search")


def sessions_fields(rows, facts):
    # A bank can remain published while the three application builds move on.
    tag = facts.get("sessions_tag")
    release = next((r for r in rows if r["tag"] == tag and not r["prerelease"]), None)
    if not release:
        raise ValueError("Missing Sessions release")
    name = archive.sessions_name(tag, facts["windows_sessions"]["total"])
    files = {f["name"]: f for f in release["files"]}
    if name not in files or archive.SESSIONS_SUMS not in files:
        raise ValueError("Incomplete Sessions download")
    prefix = f'{facts["repo_url"]}/releases/download/{tag}/'
    return {"SESSIONS_URL": prefix + name, "SESSIONS_SUMS": prefix + archive.SESSIONS_SUMS,
            "SESSIONS_SIZE": f'{files[name]["bytes"] / 1048576:.1f} MiB'}


def prepare(site, facts):
    path = Path(site)
    rows = json.loads((path / "release-history.json").read_text(encoding="utf8"))
    fields = linux_fields(facts["linux_pilot"], facts["repo_url"])
    live = validate(rows, facts)
    milestones = json.loads((path / "development-history.json").read_text(encoding="utf8"))
    archive.check_development(milestones, rows)
    work = platform_timeline.load(path, rows)
    latest = next(row for row in rows if row["tag"] == facts["release_tag"])
    fields.update(sessions_fields(rows, facts))
    if facts.get("installer_override") and any(f["name"] == windows_zip.SUMS for f in latest["files"]):
        windows_zip.check_archive(path, facts, latest)
    for lang in LANGUAGES:
        fields["HISTORY_" + lang.upper()] = escape(latest[lang])
    template = (path / "_releases.template.html").read_text(encoding="utf8")
    pages = {data[1].strip("/") + "/index.html":
             render(template, rows, facts, language, milestones, work)
             for language, data in LANGUAGES.items()}
    return fields, live, pages


def linux_links(template, published):
    """No pilot asset or tag URL until its verified public entry is in the archive."""
    pattern = r"<!-- pilot:published -->(.*?)<!-- pilot:end -->"
    if template.count("<!-- pilot:published -->") != 2 or template.count("<!-- pilot:end -->") != 2:
        raise ValueError("Missing Linux archive link markers")
    return re.sub(pattern, lambda m: m[1] if published else "", template, flags=re.S)
