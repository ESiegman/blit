#!/bin/sh
# Builds blit's agent (blit-agent.cpp, with the finder it uses, its pumps,
# libfst and SQLite) for Linux servers, x86_64, arm64, armv7 and riscv64
# (a board's: a Raspberry Pi's 32-bit system, a RISC-V board): with GCC 16, the compiler
# blit itself is built with, in Docker's official gcc:16 image (gcc:16 has
# no riscv64 image: that one is Debian sid's g++, in an image made once,
# blit-gcc:riscv64, below), and linked
# statically so that it runs on any Linux whatever its C library. The
# binaries go in agents/bin (at the top of the sources, not kept in git),
# which a configure takes over the fetched ones (cmake/agents.cmake), so
# Docker is needed only to work on the agent; blit embeds them. A release
# of them is made by publish.sh (the agents workflow, on main).
#
#   src/agent/build.sh                 every kind
#   src/agent/build.sh armv7 riscv64   those named
#
# Each carries the hash of the sources it was built from, which
# src/agent/check.sh compares with the sources (CI: agents.yml, which also
# builds them all, with QEMU for the other processors, on each change).
#
# blit-gcc:riscv64, made once (Debian sid for riscv64, its g++ and zlib):
#   printf 'FROM debian:sid\nRUN apt-get update && apt-get install -y --no-install-recommends g++ zlib1g-dev && rm -rf /var/lib/apt/lists/*\n' |
#       docker build --platform linux/riscv64 -t blit-gcc:riscv64 -
set -eu
here=$(cd "$(dirname "$0")" && pwd)
src=$(cd "$here/.." && pwd)
bin=$(cd "$src/.." && pwd)/agents/bin
mkdir -p "$bin"
# libfst (third_party/libfst), for the waves read where they are: compiled
# as C, as CMake compiles it for blit, and linked with the image's own
# static zlib (libz.a, zlib 1.3.1 in gcc:16's Debian, Nov 2026).
fst=$(cd "$src/../third_party/libfst" && pwd)
sql=$(cd "$src/../third_party/sqlite" && pwd)
# (The sources' hash, built into each agent: check.sh reads it back.)
source_hash=$("$here/check.sh" --hash)
obj=$(mktemp -d)
trap 'rm -rf "$obj"' EXIT
for pair in amd64:x86_64 arm64:aarch64 arm/v7:armv7 riscv64:riscv64; do
    platform=${pair%%:*}
    name=${pair##*:}
    if [ $# -gt 0 ]; then
        wanted=no
        for n in "$@"; do [ "$n" = "$name" ] && wanted=yes; done
        [ $wanted = yes ] || continue
    fi
    case $name in riscv64) image=blit-gcc:riscv64 ;; *) image=gcc:16 ;; esac
    echo "blit-agent for Linux $name"
    docker run --rm --platform "linux/$platform" -v "$fst:/fst:ro" -v "$obj:/obj" "$image" \
        sh -c 'for f in fstapi lz4 fastlz; do gcc -O2 -DFST_INCLUDE_CONFIG -I/fst -c /fst/$f.c -o /obj/$f.o || exit 1; done'
    # SQLite (third_party/sqlite), for kQuery: as C, with blit_sqlite's flags (CMakeLists.txt).
    docker run --rm --platform "linux/$platform" -v "$sql:/sql:ro" -v "$obj:/obj" "$image" \
        gcc -O2 -w -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_DEFAULT_MEMSTATUS=0 -DSQLITE_THREADSAFE=2 -DSQLITE_OMIT_DEPRECATED \
            -DSQLITE_OMIT_SHARED_CACHE -DSQLITE_LIKE_DOESNT_MATCH_BLOBS -c /sql/sqlite3.c -o /obj/sqlite3.o
    docker run --rm --platform "linux/$platform" -v "$src:/src:ro" -v "$sql:/sql:ro" -v "$fst:/fst:ro" -v "$obj:/obj:ro" -v "$bin:/out" "$image" \
        g++ -std=c++26 -O2 -static -s -pthread -DBLIT_AGENT=1 -DBLIT_AGENT_SOURCE="\"$source_hash\"" -I/src/agent -I/src/base -I/src/core -I/src/editor -I/sql -isystem /fst -o "/out/blit-agent-linux-$name" \
            /src/agent/blit-agent.cpp /src/core/finder.cpp /src/core/fuzzy.cpp /src/core/jobqueue.cpp /src/core/pty.cpp /src/core/usb.cpp \
            /src/editor/serial.cpp /src/editor/serial_linux.cpp /src/editor/pump.cpp /src/core/sample.cpp \
            /src/editor/table.cpp /src/core/regex.cpp /src/core/buffer.cpp /src/core/safewrite.cpp \
            /src/core/timeline.cpp /src/core/wave.cpp /src/core/waveila.cpp /src/core/wavefst.cpp /src/core/wavewire.cpp \
            /obj/fstapi.o /obj/lz4.o /obj/fastlz.o /obj/sqlite3.o -lz
done
ls -l "$bin"
# (Each is checked for size: blit carries them all inside itself.)
for f in "$bin"/blit-agent-linux-*; do
    size=$(wc -c <"$f")
    [ "$size" -lt 8000000 ] || { echo "$f is $size bytes: more than 8 MB" >&2; exit 1; }
done
# (and each, built just now, from these sources)
[ $# -gt 0 ] || "$here/check.sh"
