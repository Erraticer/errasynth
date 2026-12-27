"""Build the public bilingual archive and the Linux links from the same release records."""
from datetime import date
from html import escape
import json
from pathlib import Path
import re
from string import Template

PLATFORMS = {"Windows x64": "windows", "macOS arm64": "macos",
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
        if set(row) - {"details"} != {"tag", "date", "url", "platform", "prerelease", "zh", "en"}:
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
        notes = row.get("details", [])
        if not isinstance(notes, list):
            raise ValueError("Details must be a list")
        for note in notes:
            if (not isinstance(note, dict) or set(note) - {"image"} != set(LANGUAGES)
                    or not all(isinstance(note[l], str) and note[l].strip() for l in LANGUAGES)
                    or not re.fullmatch(r"[a-z0-9-]+", note.get("image", "none"))):
                raise ValueError(f"Invalid release detail in {tag}")
        prev = published
        seen.add(tag)
    if not {facts["release_tag"], facts["mac_prerelease"]["tag"]} <= seen:
        raise ValueError("The current Windows and Mac releases must be in the archive")
    return facts["linux_pilot"]["tag"] in seen


def render(template, rows, origin, language):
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
        stamp = row["date"]
        more = []
        for note in row.get("details", []):
            more.append(f'<p>{escape(note[language])}</p>')
            if "image" in note:
                src = f'/assets/notes/{tag}/{note["image"]}.png'
                caption = escape(note[language])
                more.append(f'<a class="screen" href="{src}"><img loading="lazy" '
                            f'src="{src}" alt="{caption}"></a>')
        label = "更新详情" if language == "zh" else "Details"
        body = f'<details><summary>{label}</summary>{"".join(more)}</details>' if more else ""
        entries.append(
            f'<li id="{tag}" data-os="{kind}"><time datetime="{stamp}">{stamp}</time>'
            f'<div><h2><a href="{escape(row["url"])}">{version} <span>{platform}</span>'
            f' <i aria-hidden="true">↗</i></a></h2><p>{escape(row[language])}</p>{body}</div></li>')
    return Template(template).substitute(
        lang=lang, title=title, switch=other, alt=alt, alt_route=alt_route,
        origin=origin, route=route, download=download, filters=controls,
        utc=utc, entries="\n".join(entries))


def prepare(site, facts):
    path = Path(site)
    rows = json.loads((path / "release-history.json").read_text(encoding="utf8"))
    fields = linux_fields(facts["linux_pilot"], facts["repo_url"])
    live = validate(rows, facts)
    latest = next(row for row in rows if row["tag"] == facts["release_tag"])
    for lang in LANGUAGES:
        fields["HISTORY_" + lang.upper()] = escape(latest[lang])
    template = (path / "_releases.template.html").read_text(encoding="utf8")
    pages = {data[1].strip("/") + "/index.html":
             render(template, rows, facts["site_url"].rstrip("/"), language)
             for language, data in LANGUAGES.items()}
    return fields, live, pages


def linux_links(template, published):
    """No pilot asset or tag URL until its verified public entry is in the archive."""
    pattern = r"<!-- pilot:published -->(.*?)<!-- pilot:end -->"
    if template.count("<!-- pilot:published -->") != 2 or template.count("<!-- pilot:end -->") != 2:
        raise ValueError("Missing Linux archive link markers")
    return re.sub(pattern, lambda m: m[1] if published else "", template, flags=re.S)
