#!/usr/bin/env python3
"""Stage `site/` into `site/_dist/` -- the directory you actually upload.

`site/` is a source tree: templates, a build script, a facts file, notes, and a
parked layout.  None of that belongs on a web server, and one file in it must
never be served before the release: `index.html` (the post-release landing page)
advertises an installer name, its size and its SHA-256.  Publishing it today would
put a download block in front of visitors who cannot download anything.

So this script picks WHICH page becomes `/`, and refuses to stage anything that
contradicts that choice.

    python site/deploy.py                  # root = the beta page (wip.html)
    python site/deploy.py --root release   # root = the landing page (index.html)

What it does, in order:

  1. runs `build.py`, so the HTML is never stale relative to `facts.json`
  2. copies the chosen page to `_dist/index.html`
  3. copies only the assets that page actually references  (the orphan
     screenshots stay behind instead of being uploaded)
  4. fails if the staged output still contains a `{{PLACEHOLDER}}`, a `file://`
     URL or an absolute path
  5. fails if the beta root somehow carries the installer name or checksum
  6. writes `_headers` (cache + security) and `robots.txt`

Exit code 0 = `_dist/` is ready to upload; 1 = something was wrong, nothing kept.
"""

import argparse
from pathlib import Path
import json
import os
import re
from html import escape, unescape
import shutil
import subprocess
import sys

SITE = os.path.dirname(os.path.abspath(__file__))
DIST = os.path.join(SITE, "_dist")
# Cloudflare's drag-and-drop accepts *either* a folder or a zip, and the folder
# route has a trap: dropping `_dist` itself makes the site live at `/_dist/`
# instead of `/`.  A zip whose entries sit at the root cannot be dropped wrong.
ZIP = os.path.join(SITE, "_dist.zip")

# root name -> (source page, human label)
ROOTS = {
    "beta": ("wip.html", "内测页 (wip.html)"),
    "release": ("index.html", "发布后落地页 (index.html)"),
}

REF_RE = re.compile(r'(?:src|href)="([^"#][^"]*)"')
# og:image is an absolute URL (it has to be -- see facts.json), so it is not
# picked up by REF_RE.  It still has to be uploaded, or every share in WeChat
# and QQ shows a blank card.
OG_RE = re.compile(r'property="og:image"\s+content="([^"]+)"')


def fail(msg):
    print("FAIL: " + msg, file=sys.stderr)
    return 1


def build():
    r = subprocess.run(
        [sys.executable, os.path.join(SITE, "build.py")],
        capture_output=True, text=True, encoding="utf-8",
    )
    if r.returncode != 0:
        sys.stderr.write(r.stdout + r.stderr)
        raise SystemExit(1)
    # build.py prints every fact it resolved; echoing all of it buries the
    # staging output, so only the warnings survive here.
    for line in r.stderr.splitlines():
        if line.startswith("note:"):
            print("  " + line)


def wipe(path):
    """Empty `path`, keeping the directory itself.

    Removing the directory and recreating it is the obvious version, but on
    Windows it fails whenever anything still has it as its working directory --
    a `python -m http.server` left running in there, for instance, which is
    exactly how you preview the staged output.  Deleting the children instead
    means the script works even while a preview server is alive.
    """
    for name in os.listdir(path):
        p = os.path.join(path, name)
        if os.path.isdir(p) and not os.path.islink(p):
            shutil.rmtree(p)
        else:
            os.remove(p)


def make_zip():
    """Zip the *contents* of `_dist`, so `index.html` lands at the archive root.

    Zipping `_dist` as a directory would put everything under an `_dist/`
    prefix, which is the exact mistake the drag-and-drop route is prone to.
    """
    import zipfile
    if os.path.exists(ZIP):
        os.remove(ZIP)
    with zipfile.ZipFile(ZIP, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for dp, dns, fs in os.walk(DIST):
            dns.sort()
            for f in sorted(fs):
                full = os.path.join(dp, f)
                rel = os.path.relpath(full, DIST).replace(os.sep, "/")
                z.write(full, rel)
    with zipfile.ZipFile(ZIP) as archive:
        names = archive.namelist()
    if "index.html" not in names:
        return fail("zip does not have index.html at its root")
    return ZIP


def chinese_home(page):
    """Render the existing plain-text translations for crawlers and no-script visitors."""
    def text(m):
        tag, attrs, chinese, english = m.groups()
        en = escape(unescape(english), quote=True)
        zh = escape(unescape(chinese), quote=False)
        return f'<{tag}{attrs} data-en="{en}">{zh}</{tag}>'

    pattern = r'<([a-z0-9]+)\b([^<>]*? data-zh="([^"]*)"[^<>]*)>([^<]*)</\1>'
    page, count = re.subn(pattern, text, page)
    if count != page.count(' data-zh="'):
        raise ValueError("Each data-zh label must translate a plain-text element")
    page = re.sub(r' alt="([^"]*)" data-zh-alt="([^"]*)"',
                  r' alt="\2" data-zh-alt="\2" data-en-alt="\1"', page)
    en = re.search(r'<title>([^<]*)</title>', page).group(1)
    zh = re.search(r'data-title-zh="([^"]*)"', page).group(1)
    page = page.replace('<html lang="en"', f'<html lang="zh-Hans" data-title-en="{escape(unescape(en))}"', 1)
    page = page.replace(f'<title>{en}</title>', f'<title>{zh}</title>', 1)
    page = re.sub(r'(<meta name="description") content="([^"]*)" data-zh-content="([^"]*)"',
                  r'\1 content="\3" data-zh-content="\3" data-en-content="\2"', page)
    return (page.replace('id="guide-link" href="/guide/"', 'id="guide-link" href="/zh/guide/"')
            .replace('id="showcase-page" href="/showcase/"', 'id="showcase-page" href="/zh/showcase/"'))


def stage(root, factory_media=None):
    if factory_media and root != "release":
        return fail("Factory media is available only for the release page")
    page, label = ROOTS[root]
    src = os.path.join(SITE, page)
    if not os.path.isfile(src):
        return fail(f"{page} does not exist -- run build.py first")

    os.makedirs(DIST, exist_ok=True)
    wipe(DIST)

    with open(src, encoding="utf-8") as page_file:
        html = page_file.read()

    if root == "release" and not factory_media:
        # A source-only checkout can still stage the original player. No silent broken links.
        html = re.sub(r'^<(?:link|script) [^>]*"assets/solo/[^\n]+\n', '', html, flags=re.M)
        html = re.sub(r'<section id="listen" .*?</section>\s*', '', html, flags=re.S)
        html = html.replace('data-zh="音色对比">Sound comparisons</h2>', 'data-zh="音色试听">Sound demos</h2>')
        if "assets/solo/" in html or '<section id="listen"' in html:
            return fail("Unexpected factory preview markup")

    # --- 4. nothing unresolved or machine-local -------------------------------
    left = sorted(set(re.findall(r"\{\{[A-Z0-9_]+\}\}", html)))
    if left:
        return fail(f"{page} still has placeholders: {', '.join(left)}")
    for bad in ("file://", "C:\\", "C:/Users", "localhost", "127.0.0.1"):
        if bad in html:
            return fail(f"{page} contains a machine-local reference: {bad!r}")

    # --- 5. the beta page must not promise a download ------------------------
    # `wip.html` deliberately carries no installer facts.  If someone later
    # pastes a checksum into it, the whole point of having two pages is gone,
    # and the mistake would only show up in front of a visitor.
    if root == "beta":
        for leak in ("ErraSynth_Setup", "ErraSynth_FX_Setup", "md5 ", "SHA256SUMS.txt"):
            if leak in html:
                return fail(
                    f"the beta page carries {leak!r} -- that belongs on the "
                    f"release page only (see wip.template.html header comment)")

        if re.search(r"\b[0-9a-fA-F]{64}\b", html):
            return fail("the beta page must not contain installer digests")

    if root == "release":
        # Also protect --no-build from serving a withdrawn or mismatched ZIP pair.
        import windows_zip
        from build import human
        facts = json.loads((Path(SITE) / "facts.json").read_text(encoding="utf8"))
        pair = windows_zip.render(SITE, facts, human)
        actual = re.findall(r'<details class="zip-package".*?</details>', html, re.S)
        if actual != [block for block in pair.values() if block]:
            return fail("Stale Windows ZIP links. Rebuild the home page.")
        import native_channels
        try:
            channels = native_channels.load(SITE, facts)
            native_channels.render(SITE, html, channels, check=True)
        except (OSError, KeyError, ValueError, TypeError) as exc:
            return fail(f"Native update channel rejected: {exc}")
        # Sessions is independent of the selected application and preview player.
        if facts.get("sessions_tag") or 'id="sessions-download"' in html:
            import release_pages
            try:
                rows = json.loads((Path(SITE) / "release-history.json").read_text(encoding="utf8"))
                release_pages.validate(rows, facts)
                bank = release_pages.sessions_fields(rows, facts)
                for name, key in (("download", "SESSIONS_URL"), ("sums", "SESSIONS_SUMS")):
                    if html.count(f'id="sessions-{name}" href="{bank[key]}"') != 1:
                        return fail("Stale Sessions link. Rebuild the home page.")
            except (KeyError, OSError, TypeError, ValueError) as exc:
                return fail(f"Invalid Sessions download: {exc}")

    with open(os.path.join(DIST, "index.html"), "w",
              encoding="utf-8", newline="\n") as index:
        index.write(html)

    # --- 3. assets, referenced ones only ------------------------------------
    refs = set(REF_RE.findall(html))
    guides = ("/guide/", "/zh/guide/", "/showcase/", "/zh/showcase/",
              "/changelog/", "/zh/changelog/")
    if root == "release":
        for route in guides:
            if route not in refs:
                return fail(f"missing home link to {route}")
            rel = route.strip("/") + "/index.html"
            with open(os.path.join(SITE, rel), encoding="utf-8") as guide:
                page_html = guide.read()
            if "{{" in page_html or "file://" in page_html:
                return fail(f"unresolved guide: {rel}")
            refs.add(rel)
            for url in REF_RE.findall(page_html):
                if url.startswith("/assets/") and ".." not in url:
                    refs.add(url[1:])
                elif url.startswith("/zh/#") and f'id="{url[5:]}"' in html:
                    continue
                elif not (url.startswith(("https://", "/#")) or url in (*guides, "/", "/zh/")):
                    return fail(f"unexpected guide link: {url}")
        refs.difference_update(guides)
        refs = {ref for ref in refs if ref.partition("#")[0] not in guides}
        # Existing public links and cached landing pages use these original
        # image URLs. New pages point to versioned captures under assets/notes/.
        refs.update(("assets/shot-osc.webp", "assets/shot-fx-product.webp"))
        for tab in "osc fx sample modules matrix roll rec transcribe presets ai".split():
            refs.add(f"assets/pages/{tab}.webp")
        # The player requests these files only after a visitor selects a sound.
        # List them explicitly to keep local working files out of the release.
        media = "assets/showcase/01/"
        for key in ("skywire", "afterglow", "low-tide", "porcelain", "rift", "ferrite"):
            refs.add(f"{media}{key}.mid")
            for variant in "ab":
                for extension in ("wav", "ogg", "errasynth"):
                    refs.add(f"{media}{key}-{variant}.{extension}")
        for index in range(1, 7):
            for variant in "ab":
                refs.add(f"{media}case-{index:02}{variant}.mp4")
    refs = {r.partition("?")[0] for r in refs if not re.match(r"^[a-z]+://", r)}

    # og:image points at an absolute URL; take the path part and ship the file
    # it names.  A share card that 404s is worse than no card at all, because
    # it still occupies the space -- just with nothing in it.
    og = OG_RE.search(html)
    og_rel = None
    if og:
        url = og.group(1)
        m = re.match(r"^https://[^/]+(/.*)$", url)
        if not m:
            return fail(f"og:image is not an absolute https url: {url!r}")
        og_rel = m.group(1).partition("?")[0].lstrip("/")
        refs.add(og_rel)

    copied = []
    if root == "release":
        # Pages otherwise falls back to the root document, resolving its files under /zh/assets/.
        # Keep local fragments and the canonical home URL. Share all media with the root page.
        zh = re.sub(r'((?:src|href)=")assets/', r'\1/assets/', html)
        zh = chinese_home(zh)
        # Give the new entry a fresh script URL even when the root script is cached.
        zh = zh.replace('src="/assets/studio.js?', 'src="/assets/studio.js?entry=zh&amp;')
        home = Path(DIST) / "zh" / "index.html"
        home.parent.mkdir(exist_ok=True)
        home.write_text(zh, encoding="utf-8", newline="\n")
        copied.append("zh/index.html")
    if factory_media:
        import factory_media as library
        if library.CATALOG + "?v=" + library.catalog_revision() + '"' not in html:
            return fail("The factory catalog version changed. Rebuild the home page.")
        if library.CATALOG not in refs:
            return fail("Missing factory catalog link")
        refs.remove(library.CATALOG)
        try:
            files = library.stage(factory_media, Path(DIST) / "assets" / "solo")
        except (OSError, ValueError, KeyError) as exc:
            wipe(DIST)
            return fail(f"Factory media rejected: {exc}")
        copied.extend(p.relative_to(DIST).as_posix() for p in files)
    for ref in sorted(refs):
        path = os.path.join(SITE, ref.replace("/", os.sep))
        if not os.path.isfile(path):
            return fail(f"references a file that does not exist: {ref}")
        dst = os.path.join(DIST, ref.replace("/", os.sep))
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copy2(path, dst)
        copied.append(ref)

    # The share card is the one asset whose *dimensions* matter as much as its
    # bytes: platforms crop to 1.91:1, so a card rendered at the wrong size
    # gets chopped.  Reading the PNG header keeps this dependency-free.
    if og_rel:
        og_path = os.path.join(DIST, og_rel.replace("/", os.sep))
        with open(og_path, "rb") as image:
            head = image.read(24)
        if head[:8] != b"\x89PNG\r\n\x1a\n":
            return fail(f"og:image is not a PNG: {og_rel}")
        w = int.from_bytes(head[16:20], "big")
        h = int.from_bytes(head[20:24], "big")
        if (w, h) != (1200, 630):
            return fail(
                f"og:image is {w}x{h}, expected 1200x630 -- re-render it with "
                f"`chrome --headless --window-size=1200,630 --screenshot`")

    # --- 5b. the update check's one file ------------------------------------
    # Every installed copy asks `https://<site>/version.json` and treats a JSON
    # object carrying a `version` as the answer.  Two things here are checked
    # rather than trusted:
    #
    #   * Pages answers *any* unknown path with `index.html` and a 200 -- measured
    #     live, `/nonsense-xyz` returns the home page.  So a missing version.json
    #     does not 404: it returns HTML, the client's parse fails, and every copy
    #     reports "check failed" while the site looks perfectly healthy in a
    #     browser.  Missing file must therefore be a FAIL, not a warning.
    #   * A stale copy is worse than a missing one -- "up to date" for everyone,
    #     forever -- so the version inside it is compared to facts.json.
    #
    # It goes at the ROOT, never under `assets/`: `_headers` gives `/assets/*` a
    # seven-day cache and the whole point of this file is to be read fresh.
    # The `/*` rule (max-age=0, must-revalidate) is what covers it.
    vpath = os.path.join(SITE, "version.json")
    if not os.path.isfile(vpath):
        return fail("version.json is missing -- build.py writes it beside "
                    "index.html, and the update check cannot work without it")
    try:
        with open(vpath, encoding="utf-8") as version_file:
            vdoc = json.load(version_file)
    except json.JSONDecodeError as exc:
        return fail(f"version.json is not valid JSON: {exc}")
    with open(os.path.join(SITE, "facts.json"), encoding="utf-8") as facts_file:
        facts = json.load(facts_file)
    if str(vdoc.get("version", "")) != str(facts["version"]):
        return fail(f"version.json says {vdoc.get('version')!r} but facts.json says "
                    f"{facts['version']!r} -- the site would advertise a version "
                    f"it does not describe")
    if not str(vdoc.get("url", "")).startswith("https://"):
        return fail(f"version.json url is not absolute: {vdoc.get('url')!r}")
    shutil.copy2(vpath, os.path.join(DIST, "version.json"))
    if root == "release":
        for channel in channels:
            # Copy the exact reviewed file from Git, including the measured native commit.
            name = f"version-{channel}.json"
            shutil.copy2(Path(SITE) / name, Path(DIST) / name)
            copied.append(name)

    # --- 6. host config ------------------------------------------------------
    # Cloudflare Pages reads these; other hosts ignore them harmlessly.
    # Cloudflare Pages JOINS the values of any header that two matching rules
    # both set -- `/assets/*` + `/*` both naming Cache-Control produced
    # "max-age=604800, public, max-age=0, must-revalidate" (measured live),
    # and every security header came back twice.  So the shared headers live
    # in `/*` only, and the asset rule detaches Cache-Control before setting
    # its own (the documented `!` syntax).
    # ORDER MATTERS: rules merge in file order and `!Header` only detaches a
    # header an EARLIER matching rule already set.  With `/assets/*` written
    # first, its `! Cache-Control` had nothing to detach, then `/*` appended --
    # measured live 2026-12-13, `assets/og.png` answered
    # "public, max-age=604800, public, max-age=0, must-revalidate" while `/`
    # was clean.  So the broad rule goes first, the narrow one detaches after.
    sec = ("  X-Content-Type-Options: nosniff\n"
           "  Referrer-Policy: strict-origin-when-cross-origin\n"
           "  X-Frame-Options: SAMEORIGIN\n")
    headers = ("/*\n"
               "  Cache-Control: public, max-age=0, must-revalidate\n" + sec +
               "\n/assets/*\n"
               "  ! Cache-Control\n"
               "  Cache-Control: public, max-age=604800\n")
    seen, dupes, rule, detached = {}, [], None, set()
    for line in headers.splitlines():
        if not line.strip():
            continue
        if not line.startswith("  "):
            rule, detached = line.strip(), set()
            continue
        body = line.strip()
        if body.startswith("!"):
            detached.add(body.lstrip("! ").split(":", 1)[0].strip().lower())
            continue
        name = body.split(":", 1)[0].strip().lower()
        if name in detached:
            continue                      # `!` then set = deliberate override
        if name in seen:
            dupes.append(f"{name} in {seen[name]} and {rule}")
        seen.setdefault(name, rule)
    if dupes:
        return fail("_headers sets one header in two rules, which Cloudflare "
                    "Pages comma-joins into an invalid value: "
                    + "; ".join(dupes))
    # The dupes check above cannot catch a misordered file: a rule that opens
    # with `!Header` never records that header in `seen`, so writing the narrow
    # rule first looks clean and still ships a joined value.  Pin the order.
    order = [ln.strip() for ln in headers.splitlines()
             if ln.strip() and not ln.startswith(" ")]
    if not order or order[0] != "/*":
        return fail("the `/*` rule must be written first in _headers: Cloudflare "
                    "merges rules in file order and `!Header` only detaches a "
                    "header an earlier rule already set (measured 2026-12-13, "
                    "assets/og.png came back with two Cache-Control values)")
    with open(os.path.join(DIST, "_headers"), "w", encoding="utf-8", newline="\n") as header_file:
        header_file.write(headers)

    # A beta is a small private group, not something to index.  The release
    # page is the opposite: it is the whole point of having a domain.
    robots = ("User-agent: *\nDisallow: /\n" if root == "beta"
              else "User-agent: *\nAllow: /\n")
    if root == "release":
        origin = facts["site_url"].rstrip("/")
        robots += f"Sitemap: {origin}/sitemap.xml\n"
        with open(os.path.join(DIST, "sitemap.xml"), "w", encoding="utf-8", newline="\n") as sitemap:
            sitemap.write('<?xml version="1.0" encoding="UTF-8"?>\n')
            sitemap.write('<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">\n')
            for route in ("/", *guides):
                sitemap.write(f"  <url><loc>{origin}{route}</loc></url>\n")
            sitemap.write("</urlset>\n")
    with open(os.path.join(DIST, "robots.txt"), "w",
              encoding="utf-8", newline="\n") as robots_file:
        robots_file.write(robots)

    total = sum(os.path.getsize(os.path.join(dp, f))
                for dp, _, fs in os.walk(DIST) for f in fs)
    zip_path = make_zip()
    print(f"\nstaged {label} as _dist/index.html")
    print(f"  index.html  {len(html.encode('utf-8')):,} B")
    for ref in copied:
        print(f"  {ref}  {os.path.getsize(os.path.join(DIST, ref)):,} B")
    print(f"  robots.txt  {'Disallow: /' if root == 'beta' else 'Allow: /'}")
    print(f"  version.json  v{vdoc['version']} -> {vdoc['url']}")
    print(f"  total       {total / 1024 / 1024:.2f} MB  ({len(copied) + 4 + (root == 'release')} files)")
    print(f"\n  -> {DIST}")
    if zip_path:
        print(f"  -> {zip_path}  ({os.path.getsize(zip_path):,} B, "
              f"drag this one into Cloudflare)")
    return 0


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", choices=sorted(ROOTS), default="beta",
                    help="which page becomes / (default: beta)")
    ap.add_argument("--no-build", action="store_true",
                    help="skip build.py (only if the HTML is known fresh)")
    ap.add_argument("--factory-media", type=Path, metavar="DIR",
                    help="verify and include the approved Sessions previews from DIR")
    a = ap.parse_args()
    if not a.no_build:
        build()
    sys.exit(stage(a.root, a.factory_media))
