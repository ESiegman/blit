#!/bin/sh
# Builds blit's agent (blit-agent.cpp, with the finder it uses, its pumps,
# libfst and SQLite) for Linux servers, x86_64 and arm64: with GCC 16, the compiler
# blit itself is built with, in Docker's official gcc:16 image, and linked
# statically so that it runs on any Linux whatever its C library. The
# binaries go in bin/ beside this script and are kept with the sources (as
# the compiled shaders are), so Docker is needed only when the agent
# changes; blit embeds them.
#
#   src/agent/build.sh
set -eu
here=$(cd "$(dirname "$0")" && pwd)
src=$(cd "$here/.." && pwd)
mkdir -p "$here/bin"
# libfst (third_party/libfst), for the waves read where they are: compiled
# as C, as CMake compiles it for blit, and linked with the image's own
# static zlib (libz.a, zlib 1.3.1 in gcc:16's Debian, Nov 2026).
fst=$(cd "$src/../third_party/libfst" && pwd)
sql=$(cd "$src/../third_party/sqlite" && pwd)
obj=$(mktemp -d)
trap 'rm -rf "$obj"' EXIT
for pair in amd64:x86_64 arm64:aarch64; do
    platform=${pair%%:*}
    name=${pair##*:}
    echo "blit-agent for Linux $name"
    docker run --rm --platform "linux/$platform" -v "$fst:/fst:ro" -v "$obj:/obj" gcc:16 \
        sh -c 'for f in fstapi lz4 fastlz; do gcc -O2 -DFST_INCLUDE_CONFIG -I/fst -c /fst/$f.c -o /obj/$f.o || exit 1; done'
    # SQLite (third_party/sqlite), for kQuery: as C, with blit_sqlite's flags (CMakeLists.txt).
    docker run --rm --platform "linux/$platform" -v "$sql:/sql:ro" -v "$obj:/obj" gcc:16 \
        gcc -O2 -w -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_DEFAULT_MEMSTATUS=0 -DSQLITE_THREADSAFE=2 -DSQLITE_OMIT_DEPRECATED \
            -DSQLITE_OMIT_SHARED_CACHE -DSQLITE_LIKE_DOESNT_MATCH_BLOBS -c /sql/sqlite3.c -o /obj/sqlite3.o
    docker run --rm --platform "linux/$platform" -v "$src:/src:ro" -v "$sql:/sql:ro" -v "$obj:/obj:ro" -v "$here/bin:/out" gcc:16 \
        g++ -std=c++26 -O2 -static -s -pthread -DBLIT_AGENT=1 -I/src -I/sql -o "/out/blit-agent-linux-$name" \
            /src/agent/blit-agent.cpp /src/finder.cpp /src/fuzzy.cpp /src/pty.cpp /src/usb.cpp \
            /src/serial.cpp /src/serial_linux.cpp /src/pump.cpp /src/sample.cpp \
            /src/table.cpp /src/regex.cpp /src/buffer.cpp \
            /obj/fstapi.o /obj/lz4.o /obj/fastlz.o /obj/sqlite3.o -lz
done
ls -l "$here/bin"
