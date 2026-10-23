#!/usr/bin/env python3
"""Stage `site/` into `site/_dist/` -- the directory you actually upload.

`site/` is a source tree: templates, a build script, a facts file, notes, and a
parked layout.  None of that belongs on a web server, and one file in it must
never be served before the release: `index.html` (the post-release landing page)
advertises an installer name, its size and its md5.  Publishing it today would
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
import os
import re
import shutil
import subprocess
import sys

SITE = os.path.dirname(os.path.abspath(__file__))
DIST = os.path.join(SITE, "_dist")

# root name -> (source page, human label)
ROOTS = {
    "beta": ("wip.html", "内测页 (wip.html)"),
    "release": ("index.html", "发布后落地页 (index.html)"),
}

REF_RE = re.compile(r'(?:src|href)="([^"#][^"]*)"')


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


def stage(root):
    page, label = ROOTS[root]
    src = os.path.join(SITE, page)
    if not os.path.isfile(src):
        return fail(f"{page} does not exist -- run build.py first")

    os.makedirs(DIST, exist_ok=True)
    wipe(DIST)

    html = open(src, encoding="utf-8").read()

    # --- 4. nothing unresolved or machine-local -------------------------------
    left = sorted(set(re.findall(r"\{\{[A-Z_]+\}\}", html)))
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
        for leak in ("ErraSynth_Setup", "md5 "):
            if leak in html:
                return fail(
                    f"the beta page carries {leak!r} -- that belongs on the "
                    f"release page only (see wip.template.html header comment)")

    open(os.path.join(DIST, "index.html"), "w",
         encoding="utf-8", newline="\n").write(html)

    # --- 3. assets, referenced ones only ------------------------------------
    copied = []
    for ref in sorted(set(REF_RE.findall(html))):
        if re.match(r"^[a-z]+://", ref):
            continue
        path = os.path.join(SITE, ref.replace("/", os.sep))
        if not os.path.isfile(path):
            return fail(f"references a file that does not exist: {ref}")
        dst = os.path.join(DIST, ref.replace("/", os.sep))
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copy2(path, dst)
        copied.append(ref)

    # --- 6. host config ------------------------------------------------------
    # Cloudflare Pages reads these; other hosts ignore them harmlessly.
    sec = ("  X-Content-Type-Options: nosniff\n"
           "  Referrer-Policy: strict-origin-when-cross-origin\n"
           "  X-Frame-Options: SAMEORIGIN\n")
    open(os.path.join(DIST, "_headers"), "w", encoding="utf-8", newline="\n").write(
        "/assets/*\n"
        "  Cache-Control: public, max-age=604800\n" + sec +
        "\n/*\n"
        "  Cache-Control: public, max-age=0, must-revalidate\n" + sec)

    # A beta is a small private group, not something to index.  The release
    # page is the opposite: it is the whole point of having a domain.
    robots = ("User-agent: *\nDisallow: /\n" if root == "beta"
              else "User-agent: *\nAllow: /\n")
    open(os.path.join(DIST, "robots.txt"), "w",
         encoding="utf-8", newline="\n").write(robots)

    total = sum(os.path.getsize(os.path.join(dp, f))
                for dp, _, fs in os.walk(DIST) for f in fs)
    print(f"\nstaged {label} as _dist/index.html")
    print(f"  index.html  {len(html.encode('utf-8')):,} B")
    for ref in copied:
        print(f"  {ref}  {os.path.getsize(os.path.join(DIST, ref)):,} B")
    print(f"  robots.txt  {'Disallow: /' if root == 'beta' else 'Allow: /'}")
    print(f"  total       {total / 1024 / 1024:.2f} MB  ({len(copied) + 3} files)")
    print(f"\n  -> {DIST}")
    return 0


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", choices=sorted(ROOTS), default="beta",
                    help="which page becomes / (default: beta)")
    ap.add_argument("--no-build", action="store_true",
                    help="skip build.py (only if the HTML is known fresh)")
    a = ap.parse_args()
    if not a.no_build:
        build()
    sys.exit(stage(a.root))
