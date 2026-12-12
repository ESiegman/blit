#!/bin/sh
# Whether the Linux agents kept in bin/ were built from these sources.
#
#   src/agent/check.sh          each bin/blit-agent-linux-* checked: exit 1
#                               if one was built from other sources
#   src/agent/check.sh --hash   the sources' hash alone (what build.sh
#                               builds into each agent)
#
# The hash is of the files build.sh compiles (agent_sources below) and of
# the headers beside them (the same names' .hpp, and agent/*.hpp), in
# order; build.sh writes it into each agent ("blit-agent-source HASH", a
# string in the binary, so that it is read without running it, whatever its
# processor). CI runs this (.github/workflows/agents.yml), so that a change
# to the agent's sources without its binaries rebuilt is seen.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
src=$(cd "$here/.." && pwd)
# (The agent's sources, from src/: as build.sh compiles them.)
agent_sources="agent/blit-agent.cpp finder.cpp fuzzy.cpp pty.cpp usb.cpp serial.cpp serial_linux.cpp pump.cpp sample.cpp table.cpp regex.cpp buffer.cpp safewrite.cpp timeline.cpp wave.cpp waveila.cpp wavefst.cpp wavewire.cpp"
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
stale=0
for f in "$here"/bin/blit-agent-linux-*; do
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
