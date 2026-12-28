#!/bin/sh
# Puts the pictures make.sh made (docs/media/*.png and *.webp) on the gh-pages
# branch, under shots/, where README.md and docs/*.md show them from:
#
#   docs/media/publish.sh [--push]
#
# Only the pictures here are copied, over the ones of the same name; the
# others on gh-pages stay. Commits on gh-pages in a scratch worktree (this
# checkout's branch and files are not touched); --push pushes it to origin.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
repo=$(git -C "$here" rev-parse --show-toplevel)
set -- "$@" ""
push=$1
ls "$here"/*.png "$here"/*.webp >/dev/null 2>&1 || { echo "no pictures in $here: run make.sh first" >&2; exit 1; }
work=$(mktemp -d /tmp/blit-pages.XXXXXX)
trap 'git -C "$repo" worktree remove --force "$work" 2>/dev/null; rm -rf "$work"' EXIT
git -C "$repo" fetch -q origin gh-pages 2>/dev/null || true
if git -C "$repo" rev-parse -q --verify origin/gh-pages >/dev/null; then
    git -C "$repo" worktree add -q --detach "$work" origin/gh-pages
else
    git -C "$repo" worktree add -q --detach "$work" gh-pages
fi
mkdir -p "$work/shots"
cp "$here"/*.png "$here"/*.webp "$work/shots/" 2>/dev/null || true
git -C "$work" add shots
if git -C "$work" diff --cached --quiet; then
    echo "gh-pages already has these pictures"
    exit 0
fi
git -C "$work" commit -qm "The docs' pictures, from docs/media/make.sh"
echo "committed on gh-pages: $(git -C "$work" log -1 --format=%h)"
if [ "$push" = "--push" ]; then
    git -C "$work" push -q origin HEAD:gh-pages
    echo "pushed"
else
    git -C "$repo" update-ref refs/heads/gh-pages "$(git -C "$work" rev-parse HEAD)"
    echo "the local gh-pages branch has it; push with: git push origin gh-pages"
fi
