"""Cross-platform development and build evidence, separate from published binaries."""
from datetime import date
from html import escape
import json
from pathlib import Path

from note_archive import REPO, REV, bilingual

# key: archive filter, human-readable chip label
TARGETS = {
    "macos-arm64": ("macos", "Apple Silicon"),
    "macos-x86_64": ("macos", "Intel Mac"),
    "linux-x86_64": ("linux", "Ubuntu · x86_64"),
    "linux-ports": ("linux", "Linux · x86_64 / ARM64"),
    "linux": ("linux", "Linux"),
    "shared": ("shared", "macOS / Linux"),
}


def anchor(record):
    return "dev-" + TARGETS[record["target"]][0] + "-" + record["commit"][:7]


def evidence(record):
    if "run" in record:
        return f'{REPO}/actions/runs/{record["run"]}'
    return f'{REPO}/commit/{record["commit"]}'


def eligible_targets(platform):
    from native_channels import MAC_CPUS, LINUX
    return (LINUX,) if platform == "Ubuntu 24.04 x86_64" else MAC_CPUS.get(platform, ())


def load(site, rows):
    history = json.loads((Path(site) / "platform-history.json").read_text(encoding="utf8"))
    published = {r["tag"]: r for r in rows if r["prerelease"]}
    if not isinstance(history, list) or not history:
        raise ValueError("Missing platform history")
    runs, ids, linked = {}, set(), set()
    previous = date.max
    for record in history:
        stamp = date.fromisoformat(record["date"])
        if (stamp > previous or stamp.isoformat() != record["date"] or
                record.get("target") not in TARGETS or not REV.fullmatch(record["commit"]) or
                ("tag" not in record and anchor(record) in ids) or not bilingual({k: v for k, v in record.items()
                if k not in {"commit", "date", "run", "target", "tag"}})):
            raise ValueError("Invalid or duplicate development record")
        previous = stamp
        if "tag" not in record:
            ids.add(anchor(record))
        if "run" in record:
            key = record["run"]
            if type(key) is not int or key <= 0 or (key in runs and runs[key] != record["commit"]):
                raise ValueError("Expected a public workflow run at this commit")
            runs[key] = record["commit"]
        if "tag" in record:
            row = published.get(record["tag"])
            target = record["target"]
            key = (record["tag"], target)
            if (not row or key in linked or "run" not in record or record["date"] > row["date"]
                    or (row.get("build") and row["build"] != record["commit"])
                    or target not in eligible_targets(row["platform"])
                    or (row["tag"] == "v0.4.15-macos-beta.1" and target != "macos-arm64")):
                raise ValueError("Workflow does not match the released platform")
            linked.add(key)
    return history


def proof_links(history, tag, lang):
    """Show a workflow next to a package only if the recorded builds match."""
    label = "构建验证" if lang == "zh" else "Build check"
    return "".join(
        f'<p class="build-proof"><a href="{evidence(item)}">{label} · '
        f'{TARGETS[item["target"]][1]} ↗</a> {escape(item[lang])}</p>'
        for item in history if item.get("tag") == tag)


def render(history, lang):
    zh = lang == "zh"
    title = "开发记录 · 未单独发布" if zh else "Development · No separate release"
    lead = ("这些是源码改动和自动化测试。已安装的版本不会跟着变化，请以上方发布包为准。" if zh else
            "These source changes and automated checks do not update installed copies. See the releases above for available builds.")
    link = "本条链接" if zh else "Permalink"
    items = []
    for entry in history:
        if "tag" in entry:
            continue
        key, label = TARGETS[entry["target"]]
        what = ("云测通过" if zh else "Build check passed") if "run" in entry else ("源码提交" if zh else "Source commit")
        name, stamp = anchor(entry), entry["date"]
        items.append(
            f'<article id="{name}" data-work="{key}"><div><time datetime="{stamp}">{stamp}</time>'
            f'<a class="sha" href="{evidence(entry)}">{what} · {entry["commit"][:7]} ↗</a></div>'
            f'<div><h3>{label}</h3><p>{escape(entry[lang])}</p>'
            f'<a class="perma" href="#{name}" aria-label="{link} · {label} · {entry["commit"][:7]}">{link}</a></div></article>')
    return (f'<details id="platform-work" class="period"><summary>{title}</summary>'
            f'<p class="work-lead">{lead}</p>' + "\n".join(items) + '</details>')


def markdown(history, origin, route, lang):
    zh = lang == "zh"
    title = "macOS 与 Linux 开发记录" if zh else "macOS and Linux development"
    text = ("以下源码提交和云测未单独发包。下载以对应平台的公开发行记录为准。" if zh else
            "These commits and checks are not separate releases. See the published builds for each platform.")
    lines = [f"## {title}", "", text, "", f"[macOS]({origin}{route}#macos) · [Linux]({origin}{route}#linux)", ""]
    for entry in history:
        if "tag" in entry:
            continue
        label = TARGETS[entry["target"]][1]
        what = ("云测" if zh else "Check") if "run" in entry else ("源码" if zh else "Source")
        lines.append(f'- [{entry["date"]} · {label}]({origin}{route}#{anchor(entry)}) '
                     f'{entry[lang]} [{what} · {entry["commit"][:7]}]({evidence(entry)})')
    return [*lines, ""]
