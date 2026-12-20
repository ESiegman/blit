#!/bin/sh
# Whether the Linux agents were built from these sources, and whether
# they are the ones src/agent/agents.cmake names.
#
#   src/agent/check.sh [DIR]    each DIR/blit-agent-linux-* checked (DIR:
#                               agents/bin, where build.sh builds them, when
#                               there is one, else build/agents, where
#                               cmake/agents.cmake fetches them): exit 1 if
#                               one was built from other sources
#   src/agent/check.sh --manifest [DIR]
#                               each against its SHA-256 in agents.cmake:
#                               exit 1 if one differs or is missing
#   src/agent/check.sh --hash   the sources' hash alone (what build.sh
#                               builds into each agent, and what names the
#                               release publish.sh makes)
#
# The hash is of the files build.sh compiles (agent_sources below) and of
# the headers beside them (the same names' .hpp, and agent/*.hpp), each
# its path under src/ and its contents, in order; build.sh writes it into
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
# (The agent's sources, from src/: as build.sh compiles them.)
agent_sources="agent/blit-agent.cpp core/finder.cpp core/fuzzy.cpp core/jobqueue.cpp core/pty.cpp core/usb.cpp editor/serial.cpp editor/serial_linux.cpp editor/pump.cpp core/sample.cpp editor/table.cpp core/regex.cpp core/buffer.cpp core/safewrite.cpp core/timeline.cpp core/wave.cpp core/waveila.cpp core/wavefst.cpp core/wavewire.cpp"
hash() {
    (
        cd "$src"
        for f in $agent_sources; do
            echo "$f"
            h=${f%.cpp}.hpp
            [ -f "$h" ] && echo "$h"
        done
        for h in agent/*.hpp; do echo "$h"; done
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
    for arch in x86_64 aarch64 armv7 riscv64; do
        f=$dir/blit-agent-linux-$arch
        want=$(sed -n "s/^set(BLIT_AGENT_SHA256_$arch \"\([0-9a-f]*\)\")$/\1/p" "$here/agents.cmake")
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
for f in "$bin"/blit-agent-linux-*; do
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
