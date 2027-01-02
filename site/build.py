#!/usr/bin/env python3
"""Render every `site/*.template.html` to the matching `site/*.html`.

A template whose name starts with `_` is kept but not rendered -- that is how a
layout is parked without deleting it.

Every number on the site comes through here, and every number here is either

  * computed at build time  (the packaged commit, installer size, installer
    SHA-256, build date)
  * or cross-checked against the file that actually enforces it
    (`scripts/_acceptance.py`'s  WANT_CONTROLS / WANT_ENGINE_PARAMS).

Nothing is typed by hand into the HTML.  `README.md`'s `772 host parameters` is
what happens when it is: the value had drifted from the assertion, and nothing
noticed.  Here a drift is a build failure instead of a wrong sentence on the
front page.

The commit shown is the one that can actually be DOWNLOADED, so it is read off
the newest package in `releases/`, not off HEAD.  HEAD moves on every
development commit; `releases/` moves only when something is packaged.  While
this was anchored to HEAD, the download block went blank the moment a commit
landed without a package -- which is what happened when e9eff42 was committed.

    python site/build.py            # render all templates
    python site/build.py --check    # resolve and verify, write nothing
    python site/build.py --check --verify-downloads DIR  # installers + SHA256SUMS.txt

Exit code 0 = rendered (or checked clean); 1 = a fact disagreed with its source.
"""

import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
from datetime import date
from pathlib import Path

import release_pages
import note_archive
import factory_media
import windows_zip
import native_channels

SITE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(SITE)
ACCEPTANCE = os.path.join(ROOT, "scripts", "_acceptance.py")


def die(msg):
    print("FAIL: " + msg, file=sys.stderr)
    return 1


def git_commit():
    out = subprocess.run(
        ["git", "-C", ROOT, "rev-parse", "--short", "HEAD"],
        capture_output=True, text=True,
    )
    if out.returncode != 0:
        raise RuntimeError("git rev-parse failed: " + out.stderr.strip())
    return out.stdout.strip()


def parse_acceptance():
    """Pull the two asserted counts out of the script that asserts them.

    Reading the expectation from _acceptance.py rather than restating it keeps
    one source of truth: if the engine's control count is intentionally changed,
    that file has to change first, and this build then follows it instead of
    silently disagreeing with it.
    """
    src = open(ACCEPTANCE, encoding="utf-8").read()
    want = {}
    for key in ("WANT_CONTROLS", "WANT_ENGINE_PARAMS", "EXPECTED_FXP_CHECKS"):
        m = re.search(rf"^{key}\s*=\s*(\d+)", src, re.M)
        if not m:
            raise RuntimeError(f"{key} not found in {ACCEPTANCE}")
        want[key] = int(m.group(1))
    return want


INSTALLER_RE = re.compile(r"^ErraSynth_Setup_v(.+?)_([0-9a-f]{7,40})\.exe$")
#  The FX product has its own installer with its own Add/Remove entry, built from
#  the same commit but packaged separately (pack-release: two products, two
#  installers).  It is matched separately so a missing FX package can never be
#  papered over with the synth's numbers.
FX_INSTALLER_RE = re.compile(r"^ErraSynth_FX_Setup_v(.+?)_([0-9a-f]{7,40})\.exe$")


def newest_installer(pattern=INSTALLER_RE):
    """The newest package in `releases/`, with the version and commit in its name.

    Anchored to the artefact rather than to HEAD, because a download page has to
    describe what a visitor can actually download.  A `_dirty` package is never
    advertised: it was built from a working tree that no longer exists anywhere,
    so the commit in its name would not point at the code that produced it.
    """
    rel = os.path.join(ROOT, "releases")
    if not os.path.isdir(rel):
        return None
    found = []
    for name in os.listdir(rel):
        m = pattern.match(name)
        if m and "_dirty" not in name:
            path = os.path.join(rel, name)
            found.append((os.path.getmtime(path), path, m.group(1), m.group(2)))
    if not found:
        return None
    # newest first, so a rebuild of the same commit wins
    found.sort(reverse=True)
    _, path, version, commit = found[0]
    return path, version, commit


def human(nbytes):
    return f"{nbytes / 1024 / 1024:.1f} MB"


def installer_facts(filename):
    path = Path(filename)
    size = path.stat().st_size
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return {"name": path.name, "size": human(size), "bytes": f"{size:,}",
            "sha256": digest.hexdigest()}


def verify_installers(directory, installers, extra_files=()):
    """Require one matching manifest entry and the actual file for each package."""
    lines = (directory / "SHA256SUMS.txt").read_text(encoding="utf-8-sig").splitlines()
    expected = {item["name"]: item for item in installers}
    for name in [*expected, *extra_files]:
        actual = installer_facts(directory / name)
        item = expected.get(name, actual)
        entries = []
        for line in lines:
            parts = line.split(maxsplit=1)
            if len(parts) == 2 and parts[1] in (name, "*" + name):
                entries.append(parts[0].lower())
        if entries != [item["sha256"]]:
            raise ValueError(f"SHA256SUMS.txt: missing, duplicate or incorrect SHA-256 for {name}")
        for key in ("sha256", "bytes", "size"):
            if item.get(key) != actual[key]:
                raise ValueError(f"{name}: {key} differs from the installer")


def mac_release_values(facts, repo):
    """The Mac prerelease has its own tag, independent of Windows updates."""
    mac = facts["mac_prerelease"]
    match = re.fullmatch(r"v(\d+\.\d+\.\d+)-macos-beta\.([1-9]\d*)", mac["tag"])
    if not match or not repo or mac["tag"] == facts["release_tag"]:
        raise ValueError("Expected a separate macOS prerelease tag")
    version, beta = match.groups()
    base = f"ErraSynth-{version}-macOS"
    expected_beta = (f"{base}-arm64-beta.{beta}.zip", f"{base}-source-beta.{beta}.tar.gz")
    expected_experiment = (f"{base}-arm64-experiment.zip", f"{base}-arm64-experiment-source.tar.gz")
    if ((mac["name"], mac["source"]) not in (expected_beta, expected_experiment)
            or type(mac["bytes"]) is not int or mac["bytes"] <= 0
            or not re.fullmatch(r"[0-9a-f]{64}", mac["sha256"])):
        raise ValueError("Invalid macOS prerelease package, source, size or SHA-256")
    download = f'{repo}/releases/download/{mac["tag"]}/'
    return {
        "MAC_VERSION": version, "MAC_BETA": beta,
        "MAC_NAME": mac["name"], "MAC_SHA256": mac["sha256"],
        "MAC_SIZE": human(mac["bytes"]),
        "MAC_URL": download + mac["name"],
        "MAC_RELEASE_URL": f'{repo}/releases/tag/{mac["tag"]}',
        "MAC_SOURCE_URL": download + mac["source"],
        "MAC_CHECKSUMS_URL": download + "SHA256SUMS.txt",
        "MAC_GUIDE_URL": download + "README-macOS.md",
    }


def showcase_markup(lang):
    """Reuse the standalone controls without repeating its navigation on home."""
    site = Path(SITE)
    source = site / ("zh" if lang == "zh" else "") / "showcase" / "index.html"
    html = source.read_text(encoding="utf8")
    _, start, body = html.partition("<!-- player:start -->")
    body, end, _ = body.partition("<!-- player:end -->")
    if not start or not end:
        raise ValueError(f"Missing sound player markers in {source}")
    download = html.split('<a class="pill"', 1)[1].split("</a>", 1)[0]
    download = '<a class="pill"' + download.replace('href="/assets/', 'href="assets/') + '</a>'
    note = html.split("<footer>", 1)[1].split("</footer>", 1)[0]
    body = body.replace("<h1 ", "<h3 ").replace("</h1>", "</h3>")
    body = body.replace('<div class="head"><h2>音色试听</h2>', '<div class="head"><h2>音色列表</h2>')
    body = body.replace('<div class="head"><h2>Listen</h2>', '<div class="head"><h2>Presets</h2>')
    return body + download + '<footer>' + note + '</footer>'


def build(check_only, verify_downloads=None, verify_mac=None, verify_linux=None):
    facts = json.load(open(os.path.join(SITE, "facts.json"), encoding="utf-8"))
    want = parse_acceptance()
    c = facts["controls"]

    # --- the guard: our 口径 must agree with the assertion -------------------
    problems = []
    if c["runtime"] != want["WANT_CONTROLS"]:
        problems.append(
            f"controls.runtime={c['runtime']} but _acceptance.py asserts "
            f"WANT_CONTROLS={want['WANT_CONTROLS']}")
    if c["engine_params"] != want["WANT_ENGINE_PARAMS"]:
        problems.append(
            f"controls.engine_params={c['engine_params']} but _acceptance.py asserts "
            f"WANT_ENGINE_PARAMS={want['WANT_ENGINE_PARAMS']}")
    # engine_base is the engine's own count.  Two further groups sit outside it:
    # the 64 user-module slots, and a handful of loose controls that each engine
    # feature creates for itself (eq_mix, mpe_bend_range).  Keeping them separate
    # is what lets this file explain a jump: the base did not move, the loose
    # group grew.  Folding them into the base would make every such addition look
    # like the engine itself suddenly had more parameters.
    extra = c.get("extra_controls", 0)
    if c["engine_base"] + c["module_slots"] + extra != c["runtime"]:
        problems.append(
            f"engine_base({c['engine_base']}) + module_slots({c['module_slots']}) "
            f"+ extra_controls({extra}) != runtime({c['runtime']})")
    if c["engine_params_base"] + c["module_slots"] + extra != c["engine_params"]:
        problems.append(
            f"engine_params_base({c['engine_params_base']}) + module_slots"
            f"({c['module_slots']}) + extra_controls({extra}) "
            f"!= engine_params({c['engine_params']})")
    if c["fxp_roundtrip_checks"] != want["EXPECTED_FXP_CHECKS"]:
        problems.append(
            f"fxp_roundtrip_checks={c['fxp_roundtrip_checks']} but _acceptance.py "
            f"asserts EXPECTED_FXP_CHECKS={want['EXPECTED_FXP_CHECKS']}")

    # Validate the shared QQ feedback group.
    beta = facts.get("beta", {})
    group = str(beta.get("group", ""))
    if not re.fullmatch(r"\d{5,12}", group):
        problems.append(
            f"beta.group={group!r} is not a plain QQ group number (5-12 digits)")

    # The Windows instrument and FX are built together. A legacy project
    # requiring VST2 must keep its original plug-in.
    if facts.get("formats") != ["Standalone", "VST3"]:
        problems.append("Windows installers must list Standalone and VST3 only")
    sessions = facts.get("windows_sessions")
    if (not isinstance(sessions, dict)
            or not all(type(sessions.get(k)) is int and sessions[k] > 0
                       for k in ("retained", "preview", "total"))
            or sessions["retained"] + sessions["preview"] != sessions["total"]):
        problems.append("Invalid Windows Sessions counts")

    # The macOS build targets VST3 + AU and deliberately no VST2 (README: "leaving it out
    # also keeps Steinberg's headers out of the macOS bundle").  Advertising
    # VST2 there would be a promise the build does not keep.
    mac_formats = facts.get("formats_macos", [])
    if any(f.strip().upper() == "VST2" for f in mac_formats):
        problems.append(
            "formats_macos lists VST2; the macOS build does not produce one "
            "(see README -- VST3 + AU only)")
    # The share card needs an ABSOLUTE url.  WeChat and QQ do not resolve a
    # relative og:image -- get this wrong and the link renders as a blank
    # rectangle in exactly the place the beta spreads.
    site_url = str(facts.get("site_url", "")).rstrip("/")
    if not re.match(r"^https://[a-z0-9.-]+\.[a-z]{2,}$", site_url):
        problems.append(
            f"site_url={site_url!r} is not a bare https origin "
            f"(expected something like https://errasynth.pages.dev)")

    # Source visibility, packaging and indexability are three separate switches
    # (see the facts.json comments).  Only the shape is enforced here; which of
    # the three is on is a human decision, not a build fact.
    repo_url = str(facts.get("repo_url", "")).strip()
    if repo_url and not re.fullmatch(
            r"https://github\.com/[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+", repo_url):
        problems.append(
            f"repo_url={repo_url!r} is not a bare GitHub origin "
            f"(expected something like https://github.com/Erraticer/errasynth)")
    release_state = str(facts.get("release_state", "beta"))
    if release_state not in ("beta", "source-open", "public"):
        problems.append(
            f"release_state={release_state!r} is not one of "
            f"beta / source-open / public")

    # A `public` page names files and links each one to a Release asset.  Every
    # one of those links is built from facts.json, so the three inputs it needs
    # are checked here rather than trusted: a repo (the URL prefix), a tag that
    # matches the version (a stale tag sends visitors to the previous release's
    # assets, where the names do not exist), and at least the source tarballs
    # GPLv3 §6 asks to be available next to the binaries.
    release_tag = str(facts.get("release_tag", "")).strip()
    source_assets = facts.get("source_assets") or []
    version = facts["version"]
    if source_assets != note_archive.windows_sources(version):
        problems.append("Expected project, Vital and ModuleKit sources for this Windows release")
    if release_state == "public":
        if not repo_url:
            problems.append(
                "release_state=public but repo_url is empty -- the download "
                "block links each file to a Release asset, and there is no "
                "Release to link to")
        if release_tag != "v" + str(facts["version"]):
            problems.append(
                f"release_tag={release_tag!r} does not match version "
                f"{facts['version']!r} (expected v{facts['version']}) -- the "
                f"download links would point at the previous release")
        if not source_assets:
            problems.append(
                "release_state=public but source_assets is empty -- a public "
                "page that offers binaries must also name their source")

    # `latest.json` at the repo root is not generated any more, but v0.4.0's
    # update check still fetches it from main (that build predates version.json
    # and hardcodes raw.githubusercontent.com/.../main/latest.json).  Guard it
    # here so a release cannot leave the oldest installed copy announcing the
    # version it happened to see last.
    legacy_update = os.path.join(ROOT, "latest.json")
    if os.path.exists(legacy_update):
        try:
            legacy = json.load(open(legacy_update, encoding="utf-8"))
        except ValueError as exc:
            problems.append(f"latest.json is not JSON: {exc}")
        else:
            if str(legacy.get("version", "")).strip() != str(facts["version"]):
                problems.append(
                    f"latest.json version={legacy.get('version')!r} but "
                    f"facts.json version={facts['version']!r} -- v0.4.0's "
                    f"update check reads latest.json from main")

    # Download mirrors are prepended verbatim to a GitHub asset URL, so a typo
    # can break all mirrored downloads. Only accept HTTPS, a host and a
    # trailing slash.  No path, no query -- anything else means the prefix was
    # pasted from a full link and would double the URL.
    mirrors = facts.get("download_mirrors") or []
    if not isinstance(mirrors, list):
        problems.append("download_mirrors must be a list of prefix strings")
    else:
        for m in mirrors:
            if not isinstance(m, str) or not re.fullmatch(
                    r"https://[a-z0-9.-]+\.[a-z]{2,}/", m):
                problems.append(
                    f"download_mirrors entry {m!r} is not a bare https prefix "
                    f"ending in / (expected something like https://ghfast.top/)")

    if problems:
        for p in problems:
            print("FAIL: " + p, file=sys.stderr)
        return 1

    # --- installer facts ------------------------------------------------------
    #   Normally read off the newest package in releases/.  That package is often
    #   deleted once it is published, and then the newest file left on disk is a
    #   build nobody downloaded -- which is how the page ended up advertising
    #   7187c5f while the release carried 0ee938d.  So facts.json may pin the
    #   values instead.  The pin is keyed by version, so a new release cannot
    #   silently inherit the previous one's numbers, and an incomplete pin fails
    #   the build rather than filling in a guess.
    head = git_commit()
    ov = facts.get("installer_override") or {}
    pinned = ov if ov.get("version") == facts["version"] else {}

    if pinned:
        missing = [k for k in ("commit", "synth", "fx") if not pinned.get(k)]
        if missing:
            print(f"FAIL: installer_override is missing {', '.join(missing)} -- a "
                  f"pinned block must be complete or absent", file=sys.stderr)
            return 1
        commit = pinned["commit"]
        inst = dict(pinned["synth"])
        fx_inst = dict(pinned["fx"])
        for item, pattern in ((inst, INSTALLER_RE), (fx_inst, FX_INSTALLER_RE)):
            match = pattern.fullmatch(str(item.get("name", "")))
            if not match or match.groups() != (facts["version"], commit):
                return die(f"installer_override: unexpected installer name {item.get('name')!r}")
            if not re.fullmatch(r"[0-9a-f]{64}", str(item.get("sha256", ""))):
                return die(f"installer_override: missing or invalid SHA-256 for {item['name']}")
        print(f"note: using installer facts pinned at {commit}", file=sys.stderr)
    else:
        pkg = newest_installer()
        if pkg is None:
            print("FAIL: no ErraSynth_Setup_*.exe in releases/ -- there is nothing "
                  "to advertise, and the page must not invent one", file=sys.stderr)
            return 1
        exe, pkg_version, commit = pkg
        if pkg_version != facts["version"]:
            print(f"FAIL: {os.path.basename(exe)} is v{pkg_version} but facts.json "
                  f"says {facts['version']}", file=sys.stderr)
            return 1
        inst = installer_facts(exe)
        if commit != head:
            print(f"note: the newest package is {pkg_version} @ {commit}, while HEAD is "
                  f"{head}. The page describes the package, since that is what a "
                  f"visitor downloads.", file=sys.stderr)

        fx_pkg = newest_installer(FX_INSTALLER_RE)
        if fx_pkg is None:
            print("FAIL: no ErraSynth_FX_Setup_*.exe in releases/ -- the FX section "
                  "would advertise a product nobody can install", file=sys.stderr)
            return 1
        fx_exe, fx_version, fx_commit = fx_pkg
        if fx_version != facts["version"]:
            print(f"FAIL: {os.path.basename(fx_exe)} is v{fx_version} but facts.json "
                  f"says {facts['version']}", file=sys.stderr)
            return 1
        fx_inst = installer_facts(fx_exe)
        if fx_commit != commit:
            print(f"note: the FX package is {fx_version} @ {fx_commit} while the synth "
                  f"package is @ {commit}; the page lists both names as they are.",
                  file=sys.stderr)

    if verify_downloads is not None:
        try:
            verify_installers(verify_downloads, (inst, fx_inst), source_assets)
        except (OSError, ValueError) as exc:
            return die(str(exc))
        print("Verified both installers against SHA256SUMS.txt and site facts.")

    # What the Licence block says about where the source lives.  With no
    # `repo_url` the sentence is the one the page has always carried; the moment
    # a repo is named it becomes a link, and a second bullet appears on the beta
    # page, which never had one.  Keeping both strings here means the flip is a
    # facts.json edit, not a template edit -- and there is no state in which the
    # page can point at a repo that does not exist.
    src_zh = "源码随每个发布包附带（GPLv3 §6）"
    src_en = "The source ships with each release, as GPLv3 §6 requires"
    src_li = ""
    if repo_url:
        name = repo_url.split("github.com/", 1)[1]
        link = f'<a href="{repo_url}">{name}</a>'
        # The same anchor, quoted for inside an ATTRIBUTE.  `data-zh` is a
        # double-quoted attribute, so an unescaped `href="…"` closes it early:
        # the Chinese string then stops at "源码在 GitHub 公开：", the `<a` is left
        # dangling, and the bullet renders with no link and no rest.  Measured
        # on the 12-13 public page before this was escaped.
        link_attr = f'<a href=&quot;{repo_url}&quot;>{name}</a>'
        src_zh = f"源码在 GitHub 公开：{link_attr}（GPLv3 §6）"
        src_en = f"The source is public at {link}, as GPLv3 §6 requires"
        src_li = (f'\n      <li data-zh="源码在 GitHub 公开：{link_attr}（GPLv3 §6）">'
                  f"The source is public at {link}, as GPLv3 §6 requires</li>")

    # Download links.  Every one of them is a GitHub Release asset URL, which is
    # the point of the `public` tier: the binaries live on GitHub (one place to
    # publish, one place to check a sha256, no 36 MB file in this repo), and the
    # page only names them.  Empty when the repo is not public yet, so a beta
    # page rendered from the same template cannot emit a dead link.
    repo_name = repo_url.split("github.com/", 1)[1] if repo_url else ""
    release_url = f"{repo_url}/releases/tag/{release_tag}" if repo_url else ""
    releases_url = f"{repo_url}/releases" if repo_url else ""
    asset_url = (lambda name: f"{repo_url}/releases/download/{release_tag}/{name}"
                 if repo_url else "")
    synth_url = asset_url(inst["name"])
    fx_url = asset_url(fx_inst["name"])
    source_url = asset_url(source_assets[0]) if source_assets else ""
    vital_source_url = asset_url(source_assets[1]) if len(source_assets) > 1 else ""

    # Default every static href to its release on GitHub. The shared live selector
    # uses this prefix only for verified package URLs, independently of language.
    mirror_prefixes = [m for m in (facts.get("download_mirrors") or []) if m]
    def mirrored(u):
        return mirror_prefixes[0] + u if mirror_prefixes and u else u
    # The second prefix is only a fallback link printed beside the main one on
    # the Chinese page (`*_URL_ALT`).  With a single prefix configured there is
    # nothing else to offer, so the fallback stays on the GitHub URL itself.
    def alternated(u):
        return mirror_prefixes[1] + u if len(mirror_prefixes) > 1 and u else u
    synth_url_cn = mirrored(synth_url)
    fx_url_cn = mirrored(fx_url)
    source_url_cn = mirrored(source_url)
    vital_source_url_cn = mirrored(vital_source_url)
    synth_url_alt = alternated(synth_url)
    fx_url_alt = alternated(fx_url)
    source_url_alt = alternated(source_url)
    vital_source_url_alt = alternated(vital_source_url)

    # The one file the update check reads.  Generated here for the same reason
    # every other number is: `version` has to be the version of the package that
    # can actually be downloaded, and the two assertions above already hold
    # facts.json to that.  A JSON typed by hand onto the web server would be one
    # more place to forget, and forgetting it means every installed copy reports
    # "up to date" forever.
    #
    # `url` is where the GET button sends a visitor, and it follows
    # `release_state`: while the beta gate is closed there is nothing on the
    # page to download, so it points at the `#beta` block holding the group
    # number; once `public`, the download block is the right landing.
    update_doc = {
        "version": facts["version"],
        "url": (site_url + "/" if release_state == "public"
                else site_url + "/#beta"),
        "commit": commit,
        "built": facts.get("release_date", date.today().isoformat()),
    }

    try:
        mac_values = mac_release_values(facts, repo_url)
        if verify_mac is not None and not any(k.startswith("macos-") for k in facts.get("native_channels", {})):
            pin = facts["mac_prerelease"]
            archive = dict(pin, bytes=f'{pin["bytes"]:,}', size=mac_values["MAC_SIZE"])
            verify_installers(verify_mac, [archive], (pin["source"], "README-macOS.md"))
            print("Verified Mac beta archive, source and guide against SHA256SUMS.txt.")
    except (OSError, ValueError, TypeError, KeyError) as exc:
        return die(f"mac_prerelease: {exc}")

    try:
        linux_values, linux_public, history_pages = release_pages.prepare(SITE, facts)
        channels = native_channels.load(SITE, facts)
        if verify_linux is not None and native_channels.LINUX not in channels:
            raise ValueError("No approved Linux update to verify")
        checked = set()
        for key, row in channels.items():
            directory = verify_linux if key == native_channels.LINUX else verify_mac
            if directory is not None and row["tag"] not in checked:
                native_channels.verify_payload(directory, row)
                checked.add(row["tag"])
    except (ValueError, TypeError, KeyError, OSError) as exc:
        return die(f"release history: {exc}")

    # Show the one-click workflow only for a version that actually ships it.
    one_click = tuple(map(int, facts["version"].split("."))) >= (0, 4, 30)
    if one_click and facts.get("agent_bridge_version") != "1.15.2":
        return die(f"Windows {facts['version']} requires the instrument's Agent Bridge 1.15.2")
    action_zh = ("点 CHECK &amp; COPY（检查并复制），通过后把提示粘贴给助手。"
                 if one_click else "点 TEST CONNECTION 检查实例，再用 COPY PROMPT 复制提示。")
    action_en = ("choose CHECK &amp; COPY. Paste the prompt into your assistant after the check succeeds."
                 if one_click else "use TEST CONNECTION, then COPY PROMPT.")
    vals = {
        "WIN_AGENT_ZH": "在乐器的 AI → EXTERNAL AGENT " + action_zh +
                        ("也可直接用 COPY PROMPT。" if one_click else "") + "本地 MCP 客户端用 COPY MCP CONFIG。",
        "WIN_AGENT_EN": "In AI → EXTERNAL AGENT, " + action_en +
                        (" Use COPY PROMPT to skip the check." if one_click else "") +
                        " For local MCP clients, use COPY MCP CONFIG.",
        **linux_values,
        **windows_zip.render(SITE, facts, human),
        "FACTORY_REV": factory_media.catalog_revision(),
        **mac_values,
        "PRODUCT": facts["product"],
        "SITE_URL": site_url,
        "REPO_URL": repo_url,
        "REPO_NAME": repo_name,
        "RELEASE_STATE": release_state,
        "RELEASE_TAG": release_tag,
        "RELEASE_URL": release_url,
        "RELEASES_URL": releases_url,
        "CHECKSUMS_URL": asset_url("SHA256SUMS.txt"),
        "AGENT_BRIDGE_VERSION": facts.get("agent_bridge_version", ""),
        "SYNTH_URL": synth_url,
        "FX_URL": fx_url,
        "MODULEKIT_NAME": source_assets[2],
        "MODULEKIT_URL": asset_url(source_assets[2]),
        "WASMTIME_URL": linux_values["LINUX_FILES"] + linux_values["LINUX_WASMTIME"],
        "SESSION_TOTAL": f'{sessions["total"]:,}',
        "SESSION_RETAINED": f'{sessions["retained"]:,}',
        "SESSION_PREVIEW": f'{sessions["preview"]:,}',
        "SOURCE_URL": source_url,
        "VITAL_SOURCE_URL": vital_source_url,
        "MIRROR_PREFIX": mirror_prefixes[0] if mirror_prefixes else "",
        "SYNTH_URL_CN": synth_url_cn,
        "FX_URL_CN": fx_url_cn,
        "SOURCE_URL_CN": source_url_cn,
        "VITAL_SOURCE_URL_CN": vital_source_url_cn,
        "SYNTH_URL_ALT": synth_url_alt,
        "FX_URL_ALT": fx_url_alt,
        "SOURCE_URL_ALT": source_url_alt,
        "VITAL_SOURCE_URL_ALT": vital_source_url_alt,
        "SOURCE_ZH": src_zh,
        "SOURCE_EN": src_en,
        "SOURCE_LI": src_li,
        "VERSION": facts["version"],
        "COMMIT": commit,
        "BUILD_DATE": date.today().isoformat(),
        "PLATFORMS": facts["platforms"],
        "PLATFORMS_UNAVAILABLE": facts["platforms_unavailable"],
        "FORMATS": " / ".join(facts["formats"]),
        "FORMATS_MAC": " / ".join(facts.get("formats_macos", [])),
        "BETA_CHANNEL": beta.get("channel", ""),
        "QQ_GROUP": group,
        "LICENCE": facts["licence"],
        "CONTROLS": f"{c['runtime']:,}",
        "ENGINE_PARAMS": f"{c['engine_params']:,}",
        "CONTROLS_BASE": f"{c['engine_base']:,}",
        "ENGINE_PARAMS_BASE": f"{c['engine_params_base']:,}",
        "MODULE_SLOTS": f"{c['module_slots']:,}",
        "EXTRA_CONTROLS": f"{c.get('extra_controls', 0):,}",
        "FXP_CHECKS": str(c["fxp_roundtrip_checks"]),
        "INSTALLER_NAME": inst["name"],
        "INSTALLER_SIZE": inst["size"],
        "INSTALLER_BYTES": inst["bytes"],
        "INSTALLER_SHA256": inst["sha256"],
        "FX_INSTALLER_NAME": fx_inst["name"],
        "FX_INSTALLER_SIZE": fx_inst["size"],
        "FX_INSTALLER_BYTES": fx_inst["bytes"],
        "FX_INSTALLER_SHA256": fx_inst["sha256"],
    }

    # Every *.template.html in site/ renders to the matching *.html, and all of
    # them are fed by the same `vals` -- so a style variant can never quietly
    # disagree on a number.
    #
    # A leading underscore means "kept, not built".  That is how a layout is
    # parked without deleting it: `_dark.template.html` is the flat-skin page the
    # light one replaced, still here to be diffed or switched back to, but not
    # published, so a visitor cannot land on a half-updated third page.
    tpls = sorted(n for n in os.listdir(SITE)
                  if n.endswith(".template.html") and not n.startswith("_"))
    if not tpls:
        print("FAIL: no *.template.html found in " + SITE, file=sys.stderr)
        return 1

    pages = history_pages
    for name in tpls:
        raw = open(os.path.join(SITE, name), encoding="utf-8").read()
        if name == "index.template.html":
            try:
                raw = release_pages.linux_links(raw, linux_public)
                raw = native_channels.render(SITE, raw, channels)
            except (ValueError, KeyError, OSError) as exc:
                return die(str(exc))
        unresolved = sorted(set(re.findall(r"\{\{([A-Z0-9_]+)\}\}", raw)) - set(vals))
        if unresolved:
            print(f"FAIL: {name} asks for facts we do not have: "
                  + ", ".join(unresolved), file=sys.stderr)
            return 1
        html = raw
        for k, v in vals.items():
            html = html.replace("{{" + k + "}}", v)
        if name == "index.template.html":
            for lang in ("en", "zh"):
                html = html.replace(f"<!-- sounds-{lang} -->", showcase_markup(lang))
        pages[name[: -len(".template.html")] + ".html"] = html

    width = max(len(k) for k in vals)
    print(f"--- facts ({facts['product']} {facts['version']} @ {commit}) ---")
    for k in sorted(vals):
        print(f"  {k:<{width}}  {vals[k]}")

    if check_only:
        print(f"\n--check: {len(pages)} template(s) resolved cleanly, nothing written")
        print(f"  version.json would say {update_doc['version']} @ "
              f"{update_doc['commit']} -> {update_doc['url']}")
        return 0

    print()
    for out_name in sorted(pages):
        out = os.path.join(SITE, out_name)
        os.makedirs(os.path.dirname(out), exist_ok=True)
        open(out, "w", encoding="utf-8", newline="\n").write(pages[out_name])
        print(f"wrote {out}  ({len(pages[out_name].encode('utf-8')):,} B)")

    vtext = json.dumps(update_doc, ensure_ascii=False, indent=2) + "\n"
    vpath = os.path.join(SITE, "version.json")
    open(vpath, "w", encoding="utf-8", newline="\n").write(vtext)
    print(f"wrote {vpath}  ({len(vtext.encode('utf-8')):,} B)  "
          f"<- the update check reads exactly this")
    return 0


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true",
                    help="resolve and verify without writing index.html")
    ap.add_argument("--verify-downloads", type=Path, metavar="DIR",
                    help="verify both Windows installers and SHA256SUMS.txt in DIR")
    ap.add_argument("--verify-mac", type=Path, metavar="DIR",
                    help="verify the selected macOS beta files and checksum table")
    ap.add_argument("--verify-linux", type=Path, metavar="DIR",
                    help="verify the selected Linux package, sources and checksum table")
    args = ap.parse_args()
    sys.exit(build(args.check, args.verify_downloads, args.verify_mac, args.verify_linux))
