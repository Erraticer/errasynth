#!/usr/bin/env bash
#
# Mirror this repository's tracked tree into the public snapshot repo.
#
# STATUS 2026-12-13: frozen. This repository itself is public now, so the mirror
# is no longer what people read; it is kept only so that old links keep working.
# Nothing below needs to run again unless the mirror is deliberately revived.
#
# Why this existed: errasynth-public shares no history with this repo, so every
# release used to be a hand-picked file copy done from a throwaway clone. That is
# how the 0.4.1 public tree ended up three commits behind: its installer/*.iss had
# no occupancy probe at all, so anyone building from the mirror would ship a setup
# that closes the user's DAW without asking. A sync you cannot verify is a sync you
# have not done.
#
#   scripts/sync-public.sh              # sync, commit, push
#   scripts/sync-public.sh --check      # verify only, touch nothing
#   scripts/sync-public.sh --no-push    # sync and commit locally
#
# The mirror is the *whole* tracked tree. Nothing is filtered out, because nothing
# that must stay private is tracked: internal notes live in _notes/ and build output
# in releases/, both gitignored. If that ever stops being true, the guards below
# fail before anything is pushed.
#
# After committing, the script compares the two trees blob by blob and exits
# non-zero on any difference, so "the mirror is current" is a checkable claim.
#
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
PUBLIC="${PUBLIC_DIR:-D:/errasynth-public}"
REMOTE_MATCH="${PUBLIC_REMOTE_MATCH:-errasynth-public}"

MODE=sync
case "${1:-}" in
  --check)   MODE=check ;;
  --no-push) MODE=nopush ;;
  "")        ;;
  *)         printf 'usage: %s [--check|--no-push]\n' "$0" >&2; exit 2 ;;
esac

say()  { printf '%s\n' "$*"; }
fail() { printf 'ERROR: %s\n' "$*" >&2; exit 1; }

# ---- guards on the source side --------------------------------------------

cd "$ROOT"
[ -f LICENSE ] && [ -f NOTICE.md ] || fail "not at the repo root: $ROOT"

dirty=$(git status --porcelain --untracked-files=no)
[ -z "$dirty" ] || fail "tracked files are modified; commit or stash first:
$dirty"

# Paths that must never reach a public mirror. Everything here is expected to be
# gitignored; if one shows up as tracked, the publish decision changed and a human
# has to look, not a script.
leaked=$(git ls-files | grep -E '^(_notes/|releases/|_ws/|build/|build-[^/]*/)|\.(pfx|p12|snk|key)$|(^|/)\.env' || true)
[ -z "$leaked" ] || fail "these tracked paths must not be mirrored:
$leaked"

# Real home paths leak into docs and comments easily. Placeholders such as
# C:/Users/me/ or C:\Users\... are fine, so match the actual account name from the
# environment rather than hard-coding it here (this file is published too).
case "${USERNAME:-}" in
  ""|user|admin|runner|root) : ;;   # too generic to be evidence either way
  *)
    home_hits=$(git grep -nIF "$USERNAME" -- . || true)
    [ -z "$home_hits" ] || fail "local account name '$USERNAME' appears in tracked files:
$home_hits"
    ;;
esac

SRC_SHA=$(git rev-parse HEAD)
SRC_SHORT=$(git rev-parse --short HEAD)
SRC_SUBJECT=$(git log -1 --format=%s)

# The mirror is published, so only ever publish what is on main. A worktree branch
# can hold a half-finished experiment nobody outside has seen yet.
git fetch --quiet origin 2>/dev/null || say "WARNING: could not reach the remote; using the local origin/main ref."
if git rev-parse --verify --quiet origin/main >/dev/null; then
  main_sha=$(git rev-parse origin/main)
  [ "$main_sha" = "$SRC_SHA" ] || fail "HEAD is $SRC_SHORT but origin/main is $(git rev-parse --short origin/main): push to main first"
fi

# ---- guards on the mirror side --------------------------------------------

case "$PUBLIC" in
  /|[A-Za-z]:|[A-Za-z]:/|"$HOME") fail "refusing to write into $PUBLIC" ;;
esac
[ -d "$PUBLIC/.git" ] || fail "no git repo at $PUBLIC (set PUBLIC_DIR)"
mirror_url=$(git -C "$PUBLIC" remote get-url origin)
case "$mirror_url" in
  *"$REMOTE_MATCH"*) ;;
  *) fail "origin of $PUBLIC is '$mirror_url', expected something matching '$REMOTE_MATCH'" ;;
esac
# The mirror is machine-managed: only the last sync's content belongs there, so
# tracked drift is repaired by the reset below rather than treated as an error.
# An untracked file is different - a human put it there, and a reset with a clean
# would eat it silently.
untracked=$(git -C "$PUBLIC" ls-files --others --exclude-standard)
[ -z "$untracked" ] || fail "mirror has untracked files:
$untracked"

manifest() { git -C "$1" ls-tree -r --full-tree "$2" | sed 's/^[0-9]\{6\} blob //' | awk -F'\t' '{print $2"\t"$1}' | LC_ALL=C sort -k1,1; }
compare()  { manifest "$ROOT" "$SRC_SHA" > "$1.local"; manifest "$PUBLIC" "$2" > "$1.public"; diff -u "$1.local" "$1.public"; }

TMP="${TMPDIR:-/tmp}/errasynth-sync.$$"
mkdir -p "$TMP"
cleanup() { find "$TMP" -type f -delete 2>/dev/null || true; rmdir "$TMP" 2>/dev/null || true; }
trap cleanup EXIT

if ! git -C "$PUBLIC" fetch --quiet origin; then
  say "WARNING: could not reach the remote; comparing against the local mirror ref."
fi

if [ "$MODE" != check ]; then
  git -C "$PUBLIC" checkout --quiet main
  git -C "$PUBLIC" reset --quiet --hard origin/main
fi

if [ "$MODE" = check ]; then
  if compare "$TMP/m" origin/main >"$TMP/diff" 2>&1; then
    say "OK: mirror at $PUBLIC matches $SRC_SHORT file for file."
    exit 0
  fi
  say "MIRROR IS STALE — differences (< $SRC_SHORT, > mirror):"
  sed 's/^/  /' "$TMP/diff" | head -40
  exit 1
fi

# ---- replace the mirror tree ----------------------------------------------

for entry in "$PUBLIC"/* "$PUBLIC"/.[!.]*; do
  [ -e "$entry" ] || continue
  case "$(basename "$entry")" in .git) continue ;; esac
  rm -rf "$entry"
done
git -C "$ROOT" archive --format=tar HEAD | tar -x -C "$PUBLIC"

git -C "$PUBLIC" add -A
if git -C "$PUBLIC" diff --cached --quiet; then
  say "Mirror already identical to $SRC_SHORT; nothing to commit."
else
  git -C "$PUBLIC" commit --quiet -m "sync: mirror of $SRC_SHORT ($SRC_SUBJECT)"
  say "Committed $(git -C "$PUBLIC" rev-parse --short HEAD) in $PUBLIC"
fi

# ---- verify before publishing ---------------------------------------------

if compare "$TMP/v" HEAD >"$TMP/vdiff" 2>&1; then
  say "OK: $PUBLIC matches $SRC_SHORT file for file."
else
  sed 's/^/  /' "$TMP/vdiff" | head -40
  fail "mirror does not match the source tree; not pushing"
fi

# A stale installer script is the exact failure this script exists to prevent.
for iss in ErraSynth.iss ErraSynthFX.iss; do
  f="$PUBLIC/installer/$iss"
  [ -f "$f" ] || continue
  n=$(grep -c 'InUseBody\|HostLoaded\|LoadedByHost' "$f" || true)
  [ "$n" -gt 0 ] || fail "installer/$iss in the mirror has no occupancy probe"
done

if [ "$MODE" = nopush ]; then
  say "Not pushed (--no-push). Run 'git -C $PUBLIC push' when ready."
  exit 0
fi

git -C "$PUBLIC" push --quiet origin main
say "Pushed $(git -C "$PUBLIC" rev-parse --short HEAD) to $mirror_url"
