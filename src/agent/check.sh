#!/bin/sh
# Whether the agents were built from these sources, and whether
# they are the ones src/agent/agents.cmake names.
#
#   src/agent/check.sh [DIR]    each DIR/blit-agent-* checked (DIR:
#                               agents/bin, where build.sh builds them, when
#                               there is one, else build/agents, where
#                               cmake/agents.cmake fetches them): exit 1 if
#                               one was built from other sources
#   src/agent/check.sh --manifest [DIR]
#                               each against its SHA-256 in agents.cmake:
#                               exit 1 if one differs or is missing (one
#                               agents.cmake names no sum of is passed over)
#   src/agent/check.sh --hash   the sources' hash alone (what build.sh
#                               builds into each agent, and what names the
#                               release publish.sh makes)
#
# The hash is of the agent's sources, src/agent's and src/agentcore's, with
# the headers of src/base they include, SQLite and libfst (see hash()
# below), each its path and its contents, in order;
# build.sh writes it into
# each agent ("blit-agent-source HASH", a string in the binary, so that it
# is read without running it, whatever its processor). CI runs this
# (.github/workflows/agents.yml), so that a change to the agent's sources
# without its binaries rebuilt is seen.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
src=$(cd "$here/.." && pwd)
top=$(cd "$src/.." && pwd)
bin=$top/agents/bin
[ -d "$bin" ] || bin=$top/build/agents
# (The headers of src/base that the files given include, and those these
# include in turn, by name, from src/.)
base_headers() {
    more=$*
    seen=
    while [ -n "$more" ]; do
        found=
        # shellcheck disable=SC2086
        for h in $(sed -n 's/^#[[:space:]]*include[[:space:]]*"\([A-Za-z0-9_]*\.hpp\)".*/\1/p' $more | LC_ALL=C sort -u); do
            [ -f "base/$h" ] || continue
            case " $seen " in *" base/$h "*) continue ;; esac
            seen="$seen base/$h"
            found="$found base/$h"
        done
        more=$found
    done
    # shellcheck disable=SC2086
    printf '%s\n' $seen
}
# (The agent's sources, from src/: its own (agent/*.cpp and agent/*.hpp, and
# all of Windows's part, agent/windows/; not this folder's scripts or agents.cmake, which names the agents built
# from them) and all of blit_agentcore's (agentcore/, its source list
# with them), and what the two are built with: src/base's headers they
# include, SQLite and libfst (build-in.sh); each its path and its contents, in order.)
hash() {
    (
        cd "$src"
        for f in agent/*.cpp agent/*.hpp agent/windows/* agent/windows/include/* agent/windows/include/*/* agentcore/*.cpp agentcore/*.hpp agentcore/sources.txt \
            ../third_party/sqlite/*.[ch] ../third_party/libfst/*.[ch]; do
            [ -f "$f" ] && echo "$f"
        done
        base_headers agent/*.cpp agent/*.hpp agent/windows/*.?pp agentcore/*.cpp agentcore/*.hpp
    ) | LC_ALL=C sort -u | while read -r f; do
        printf '%s\n' "$f"
        cat "$src/$f"
    done | if command -v sha256sum >/dev/null; then sha256sum; else shasum -a 256; fi | cut -c1-16
}
want=$(hash)
if [ "${1:-}" = --hash ]; then
    echo "$want"
    exit 0
fi
if [ "${1:-}" = --manifest ]; then
    dir=${2:-$bin}
    bad=0
    for arch in x86_64 aarch64 armv7 riscv64 windows darwin_arm64 darwin_x86_64; do
        case $arch in
            windows) f=$dir/blit-agent-windows-x86_64.exe ;;
            darwin_*) f=$dir/blit-agent-darwin-${arch#darwin_} ;;
            *) f=$dir/blit-agent-linux-$arch ;;
        esac
        want=$(sed -n "s/^set(BLIT_AGENT_SHA256_$arch \"\([0-9a-f]*\)\")$/\1/p" "$here/agents.cmake")
        if [ -z "$want" ]; then
            echo "none   ${f##*/}: agents.cmake's release has none"
            continue
        fi
        if [ ! -f "$f" ]; then
            echo "none   ${f##*/}: not in $dir"
            bad=1
            continue
        fi
        got=$(if command -v sha256sum >/dev/null; then sha256sum "$f"; else shasum -a 256 "$f"; fi | cut -d' ' -f1)
        if [ "$got" = "$want" ]; then
            echo "ok     ${f##*/}"
        else
            echo "other  ${f##*/}: SHA-256 $got, not agents.cmake's $want"
            bad=1
        fi
    done
    exit $bad
fi
[ $# -gt 0 ] && bin=$1
[ -d "$bin" ] || { echo "no agents in $bin: src/agent/build.sh builds them, a configure fetches them" >&2; exit 1; }
stale=0
for f in "$bin"/blit-agent-*; do
    got=$(LC_ALL=C grep -a -o 'blit-agent-source [0-9a-f]*' "$f" | head -1 | cut -d' ' -f2)
    if [ "$got" = "$want" ]; then
        echo "ok     ${f##*/}"
    else
        echo "stale  ${f##*/}: built from ${got:-sources older than this check}, not these ($want)"
        stale=1
    fi
done
[ "$stale" = 0 ] || echo "Rebuild them from these sources: src/agent/build.sh (or the agents workflow's artifact)" >&2
exit $stale
