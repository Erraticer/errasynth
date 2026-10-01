#!/usr/bin/env bash
# Align the per-line git worktrees with main.
#
# WHY THIS EXISTS
#   A git worktree shares .git (objects, refs, config) but NOT the working
#   files: every worktree holds its own physical copy of every source file.
#   Editing one therefore does not update any other.  main is the single
#   source of truth; this script is how a change on main reaches the lines.
#
# USAGE
#   bash scripts/sync-workspaces.sh status     # table: each worktree vs main
#   bash scripts/sync-workspaces.sh down       # merge main into each clean worktree
#   bash scripts/sync-workspaces.sh down -n    # ...only report what it would do
#   bash scripts/sync-workspaces.sh prereqs    # copy gitignored build inputs into lines
#
# WHAT `down` REFUSES TO DO
#   * a worktree with uncommitted changes -> skipped, never touched
#   * a merge that would conflict         -> skipped, conflicting files listed
#   Nothing is force-applied, nothing is stashed, no worktree is reset.
#
# BUILD PREREQUISITES
#   third_party/wasmtime/lib/wasmtime.lib (~84 MB) is gitignored, so a merge
#   brings the headers but never the static body.  CMakeLists.txt does
#   find_library(ERRA_WASMTIME_LIB ... NO_DEFAULT_PATH) and FATAL_ERRORs when
#   it is absent, so `down` copies it in from main (see also `prereqs`).

set -u

# Locate the repo from THIS SCRIPT's directory, never from the caller's cwd -
# a stray .git somewhere up the current directory would otherwise be picked up.
SELF_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
GIT_COMMON="$(git -C "$SELF_DIR" rev-parse --path-format=absolute --git-common-dir 2>/dev/null)" || {
  echo "sync-workspaces: $SELF_DIR is not inside a git repository" >&2; exit 1; }
MAIN="$(dirname "$GIT_COMMON")"
BRANCH="$(git -C "$MAIN" rev-parse --abbrev-ref HEAD)"

CMD="status"; DRY=0
if [ "$#" -gt 0 ]; then CMD="$1"; shift; fi
for a in "$@"; do
  case "$a" in
    -n|--dry-run) DRY=1 ;;
    -h|--help)    CMD="help" ;;
    *) echo "sync-workspaces: unknown option: $a" >&2; exit 2 ;;
  esac
done

PREREQ_REL="third_party/wasmtime/lib/wasmtime.lib"

worktrees() {
  git -C "$MAIN" worktree list --porcelain | awk '/^worktree /{ sub(/^worktree /, ""); print }'
}
dirty_count() { git -C "$1" status --porcelain 2>/dev/null | wc -l | tr -d ' '; }
branch_of()   { git -C "$1" rev-parse --abbrev-ref HEAD 2>/dev/null; }
head_of()     { git -C "$1" rev-parse --short HEAD 2>/dev/null; }
# prints "behind ahead" relative to $BRANCH
behind_ahead() {
  git -C "$1" rev-list --left-right --count "$BRANCH...HEAD" 2>/dev/null | tr '\t' ' '
}
# files that would conflict when $1 merges $BRANCH in (empty = clean)
conflict_files() {
  git -C "$MAIN" merge-tree --write-tree --name-only "$BRANCH" "$1" 2>/dev/null \
    | tail -n +2 | grep -v '^[[:space:]]*$'
}

usage() {
  cat <<'EOS'
Usage: bash scripts/sync-workspaces.sh <command> [-n]

  status    table of every worktree: branch, HEAD, uncommitted, ahead/behind main
  down      merge main into each clean, conflict-free worktree; then `prereqs`
  prereqs   copy gitignored build inputs (wasmtime.lib) into worktrees missing them

  -n, --dry-run   with `down`: report only, change nothing
EOS
}

cmd_status() {
  printf '%-16s %-16s %-9s %8s %10s  %s\n' WORKTREE BRANCH HEAD DIRTY AHEAD/BEHIND NOTE
  for wt in $(worktrees); do
    local name br head d ab behind ahead note
    name="$(basename "$wt")"
    br="$(branch_of "$wt")"
    head="$(head_of "$wt")"
    d="$(dirty_count "$wt")"
    ab="$(behind_ahead "$wt")"
    behind="${ab%% *}"; ahead="${ab##* }"
    note="-"
    if [ "$wt" = "$MAIN" ]; then
      note="(main - source of truth)"
    elif [ "$d" != "0" ]; then
      note="uncommitted; down would SKIP"
    elif [ "${ahead:-0}" != "0" ] && [ "${behind:-0}" != "0" ]; then
      note="diverged; own work not merged (${ahead} ahead)"
    elif [ "${ahead:-0}" != "0" ]; then
      note="has ${ahead} commit(s) not in main - merge it in"
    elif [ "${behind:-0}" != "0" ]; then
      note="behind; down will fast-forward"
    else
      note="in sync"
    fi
    printf '%-16s %-16s %-9s %8s %6s/%-3s  %s\n' \
      "$name" "$br" "$head" "$d" "$behind" "$ahead" "$note"
  done
  echo
  echo "main = $MAIN  ($(head_of "$MAIN"))"
}

cmd_prereqs() {
  local donor="$MAIN/$PREREQ_REL"
  if [ ! -f "$donor" ]; then
    echo "prereqs: $BRANCH has no $PREREQ_REL - nothing to distribute"
    echo "         (see third_party/wasmtime/README.md)"
    return 0
  fi
  for wt in $(worktrees); do
    [ "$wt" = "$MAIN" ] && continue
    # only trees that actually reference the wasm runtime need it
    [ -d "$wt/third_party/wasmtime/include" ] || continue
    local dst="$wt/$PREREQ_REL"
    if [ ! -f "$dst" ]; then
      if [ "$DRY" = "1" ]; then
        echo "  would copy -> $dst"
      else
        mkdir -p "$(dirname "$dst")" && cp "$donor" "$dst" && echo "  copied -> $dst"
      fi
    elif [ "$(stat -c%s "$dst" 2>/dev/null)" != "$(stat -c%s "$donor" 2>/dev/null)" ]; then
      echo "  WARN size differs (not overwritten): $dst"
    else
      echo "  ok (present) -> $dst"
    fi
  done
}

cmd_down() {
  local changed=0 skipped=0
  for wt in $(worktrees); do
    [ "$wt" = "$MAIN" ] && continue
    local name br d ab behind ahead
    name="$(basename "$wt")"; br="$(branch_of "$wt")"
    d="$(dirty_count "$wt")"; ab="$(behind_ahead "$wt")"
    behind="${ab%% *}"; ahead="${ab##* }"

    if [ "$d" != "0" ]; then
      echo "SKIP  $name: $d uncommitted change(s) - commit or stash first"
      skipped=$((skipped+1)); continue
    fi
    if [ "${behind:-0}" = "0" ]; then
      echo "OK    $name: already up to date with $BRANCH"
      continue
    fi
    local cf
    cf="$(conflict_files "$(git -C "$wt" rev-parse HEAD)")"
    if [ -n "$cf" ]; then
      echo "SKIP  $name: merge would conflict in:"
      echo "$cf" | sed 's/^/        /'
      skipped=$((skipped+1)); continue
    fi
    if [ "$DRY" = "1" ]; then
      echo "would merge $BRANCH -> $name  (behind $behind, ahead $ahead)"
      continue
    fi
    if git -C "$wt" merge --no-edit "$BRANCH" >/dev/null 2>&1; then
      echo "MERGED $BRANCH -> $name  (now $(head_of "$wt"))"
      changed=$((changed+1))
    else
      echo "FAIL  $name: merge returned non-zero - inspect by hand:"
      echo "        git -C \"$wt\" status"
      skipped=$((skipped+1))
    fi
  done
  echo
  if [ "$changed" -eq 0 ] && [ "$skipped" -eq 0 ]; then
    echo "nothing to do"
  else
    echo "merged: $changed   skipped: $skipped"
  fi
  if [ "$DRY" != "1" ]; then
    echo
    echo "build prerequisites:"
    cmd_prereqs
  fi
}

case "$CMD" in
  status)  cmd_status ;;
  down)    cmd_down ;;
  prereqs) cmd_prereqs ;;
  help|-h) usage ;;
  *) echo "sync-workspaces: unknown command: $CMD" >&2; usage; exit 2 ;;
esac
