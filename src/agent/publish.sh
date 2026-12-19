#!/bin/sh
# Publishes the Linux agents build.sh built as the assets of a GitHub
# release named for the hash of their sources (agents-HASH: check.sh
# --hash), and prints the src/agent/agents.cmake that names them, for a
# pull request (the agents workflow does both, on main).
#
#   src/agent/publish.sh [DIR]            DIR: agents/bin by default
#   src/agent/publish.sh --print [DIR]    the new agents.cmake alone, no release
#   src/agent/publish.sh --write [DIR]    agents.cmake and Formula/blit.rb's
#                                         resources rewritten, no release
#
# Each of the four must be there and built from these sources (check.sh).
# The release is made with gh (GH_REPO, or this checkout's GitHub
# repository); when it is there already, made by an earlier run, it is
# left as it is and agents.cmake names its assets.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
top=$(cd "$here/../.." && pwd)
mode=publish
case "${1:-}" in --print | --write) mode=${1#--}; shift ;; esac
dir=${1:-$top/agents/bin}
arches="x86_64 aarch64 armv7 riscv64"
for arch in $arches; do
    [ -f "$dir/blit-agent-linux-$arch" ] || { echo "no $dir/blit-agent-linux-$arch: src/agent/build.sh" >&2; exit 1; }
done
"$here/check.sh" "$dir" >&2
hash=$("$here/check.sh" --hash)
tag=agents-$hash
sum() { if command -v sha256sum >/dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }
manifest() {
    sed -n '/^set(BLIT_AGENTS_TAG/q;p' "$here/agents.cmake"
    echo "set(BLIT_AGENTS_TAG \"$tag\")"
    for arch in $arches; do
        echo "set(BLIT_AGENT_SHA256_$arch \"$(sum "$dir/blit-agent-linux-$arch")\")"
    done
}
# (The Homebrew formula's resources, the same agents: brew fetches them.)
formula() {
    f=$top/Formula/blit.rb
    awk -v tag="$tag" -v sums="$(for arch in $arches; do printf '%s=%s ' "$arch" "$(sum "$dir/blit-agent-linux-$arch")"; done)" '
        BEGIN { n = split(sums, kv, " "); for (i = 1; i <= n; i++) { split(kv[i], p, "="); s[p[1]] = p[2] } }
        /^  resource "agent-/ { arch = $2; gsub(/"|agent-/, "", arch) }
        arch != "" && /^    url / { sub(/download\/[^\/]*\//, "download/" tag "/") }
        arch != "" && /^    sha256 / { sub(/"[0-9a-f]*"/, "\"" s[arch] "\"") }
        /^  end$/ { arch = "" }
        { print }' "$f" >"$f.new"
    mv "$f.new" "$f"
}
case $mode in
print)
    manifest
    exit 0
    ;;
write)
    manifest >"$here/agents.cmake.new"
    mv "$here/agents.cmake.new" "$here/agents.cmake"
    formula
    echo "src/agent/agents.cmake and Formula/blit.rb: $tag" >&2
    exit 0
    ;;
esac
if gh release view "$tag" >/dev/null 2>&1; then
    # (Made before, by another run: its agents are the ones named, not these,
    # which a build again need not have made byte for byte the same.)
    echo "$tag is there already: agents.cmake names its assets" >&2
    dir=$(mktemp -d)
    trap 'rm -rf "$dir"' EXIT
    gh release download "$tag" --dir "$dir" --pattern 'blit-agent-linux-*'
    "$here/check.sh" "$dir" >&2
else
    files=""
    for arch in $arches; do files="$files $dir/blit-agent-linux-$arch"; done
    # shellcheck disable=SC2086
    gh release create "$tag" $files --title "Linux agents $hash" --prerelease --latest=false \
        --notes "blit's Linux agents (src/agent/build.sh) built from the sources whose hash is $hash (src/agent/check.sh --hash). A configure fetches them (cmake/agents.cmake) and checks each against src/agent/agents.cmake."
fi
manifest
