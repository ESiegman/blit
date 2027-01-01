#!/bin/sh
# Publishes the agents build.sh built, Linux's, Windows's and the Macs', as the assets of a GitHub
# release named for the hash of their sources (agents-HASH: check.sh
# --hash), and prints the src/agent/agents.cmake that names them, for a
# pull request (the agents workflow makes the release and a branch, on main).
#
#   src/agent/publish.sh [DIR]            DIR: agents/bin by default
#   src/agent/publish.sh --print [DIR]    the new agents.cmake alone, no release
#   src/agent/publish.sh --write [DIR]    agents.cmake rewritten, no release
#
# Each of the seven must be there and built from these sources (check.sh).
# The release is made with gh (GH_REPO, or this checkout's GitHub
# repository); when it is there already, made by an earlier run, it is
# left as it is and agents.cmake names its assets.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
top=$(cd "$here/../.." && pwd)
mode=publish
case "${1:-}" in --print | --write) mode=${1#--}; shift ;; esac
dir=${1:-$top/agents/bin}
arches="x86_64 aarch64 armv7 riscv64 windows darwin_arm64 darwin_x86_64"
file() {
    case $1 in
        windows) echo "$dir/blit-agent-windows-x86_64.exe" ;;
        darwin_*) echo "$dir/blit-agent-darwin-${1#darwin_}" ;;
        *) echo "$dir/blit-agent-linux-$1" ;;
    esac
}
# (All seven are in $dir, none of them empty; else what $1 says.)
whole() {
    for arch in $arches; do
        [ -s "$(file "$arch")" ] || { f=$(file "$arch"); echo "no ${f##*/} $1" >&2; exit 1; }
    done
}
whole "in $dir: src/agent/build.sh"
"$here/check.sh" "$dir" >&2
hash=$("$here/check.sh" --hash)
tag=agents-$hash
sum() { if command -v sha256sum >/dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }
manifest() {
    sed -n '/^set(BLIT_AGENTS_TAG/q;p' "$here/agents.cmake"
    echo "set(BLIT_AGENTS_TAG \"$tag\")"
    for arch in $arches; do
        echo "set(BLIT_AGENT_SHA256_$arch \"$(sum "$(file "$arch")")\")"
    done
}
case $mode in
print)
    manifest
    exit 0
    ;;
write)
    manifest >"$here/agents.cmake.new"
    mv "$here/agents.cmake.new" "$here/agents.cmake"
    echo "src/agent/agents.cmake: $tag" >&2
    exit 0
    ;;
esac
if gh release view "$tag" >/dev/null 2>&1; then
    # (Made before, by another run: its agents are the ones named, not these,
    # which a build again need not have made byte for byte the same.)
    echo "$tag is there already: agents.cmake names its assets" >&2
    dir=$(mktemp -d)
    trap 'rm -rf "$dir"' EXIT
    gh release download "$tag" --dir "$dir" --pattern 'blit-agent-*'
    whole "in the release $tag, which an earlier run left unfinished: delete it (gh release delete $tag --cleanup-tag) and run this again"
    "$here/check.sh" "$dir" >&2
else
    files=""
    for arch in $arches; do files="$files $(file "$arch")"; done
    # shellcheck disable=SC2086
    gh release create "$tag" $files --title "Agents $hash" --prerelease --latest=false \
        --notes "blit's agents for Linux and Windows machines and Macs (src/agent/build.sh) built from the sources whose hash is $hash (src/agent/check.sh --hash). A configure fetches them (cmake/agents.cmake) and checks each against src/agent/agents.cmake."
fi
manifest
