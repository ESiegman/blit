#!/bin/sh
# Builds blit's agent (blit-agent.cpp, with blit_agentcore's sources,
# src/agentcore/sources.txt, libfst and SQLite) for Linux servers, x86_64, arm64, armv7 and riscv64
# (a board's: a Raspberry Pi's 32-bit system, a RISC-V board), and for
# Windows (windows, one for x86_64, which Windows on arm64 runs too, its
# own part in src/agent/windows): with GCC 16, the compiler
# blit itself is built with, in Docker, and linked statically so that it
# runs on any Linux whatever its C library; and for Macs (darwin-arm64,
# darwin-x86_64), on a Mac with no Docker, for macOS 14 on: Apple silicon's
# on such a Mac with its GCC 16 (gcc-16 and g++-16), Intel's on either kind
# with Apple's own clang, since Homebrew has no GCC 16 built for Intel Macs
# (src/agentcore/portable.hpp has what its library lacks). x86_64 and aarch64 are built
# in Docker's official gcc:16 image for their own processor (native on a
# machine of that processor, under QEMU on another). armv7 and riscv64 are
# cross-compiled, so with no QEMU, in an image for this machine's own
# processor, blit-gcc:cross, which this script makes when Docker has not
# got it: Debian sid's GCC 16 cross compilers (arm-linux-gnueabihf-g++-16,
# whose defaults are those of gcc:16's arm/v7 image, armv7-a, VFPv3-D16,
# Thumb-2, hard float; riscv64-linux-gnu-g++-16, rv64gc lp64d) with each
# one's zlib (zlib1g-dev:armhf and zlib1g-dev:riscv64, for the static
# libz.a). Windows's is cross-compiled in blit-gcc:windows, made the same
# way from Ubuntu's MinGW-w64 GCC 16 (x86_64-w64-mingw32ucrt-g++, for the C
# library Windows 10 and later have). The binaries go in agents/bin (at the top of the sources, not
# kept in git), which a configure takes over the fetched ones
# (cmake/agents.cmake), so Docker is needed only to work on the agent;
# blit embeds them. A release of them is made by publish.sh (the agents
# workflow, on main).
#
#   src/agent/build.sh                 every kind (a Mac's: on a Mac)
#   src/agent/build.sh armv7 riscv64   those named (the agents workflow
#                                      builds each in a job of its own)
#
# Each carries the hash of the sources it was built from, which
# src/agent/check.sh compares with the sources (CI: agents.yml, which also
# builds them all on each change).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
src=$(cd "$here/.." && pwd)
bin=$(cd "$src/.." && pwd)/agents/bin
mkdir -p "$bin"
# libfst (third_party/libfst), for the waves read where they are, compiled
# as C, as CMake compiles it for blit, and linked with the image's own
# static zlib (libz.a); SQLite
# (third_party/sqlite), for kQuery.
fst=$(cd "$src/../third_party/libfst" && pwd)
sql=$(cd "$src/../third_party/sqlite" && pwd)
# (The sources' hash, built into each agent: check.sh reads it back.)
source_hash=$("$here/check.sh" --hash)
# The agent's file and blit_agentcore's sources (src/agentcore/sources.txt:
# all of them, Linux's too), as the container sees them.
core=$(sed -e 's/#.*//' -e '/^[[:space:]]*$/d' "$src/agentcore/sources.txt" | awk '{print "/src/agentcore/" $1}' | tr '\n' ' ')
obj=$(mktemp -d)
trap 'rm -rf "$obj"' EXIT
# (A Mac's is built on a Mac, the others need Docker alone.)
machine="$(uname -s) $(uname -m)"
for name in x86_64 aarch64 armv7 riscv64 windows darwin-arm64 darwin-x86_64; do
    if [ $# -gt 0 ]; then
        wanted=no
        for n in "$@"; do [ "$n" = "$name" ] && wanted=yes; done
        [ $wanted = yes ] || continue
    fi
    case $name in
        darwin-*)
            case "$name $machine" in
                "darwin-arm64 Darwin arm64") cc=gcc-16 cxx=g++-16 options=-mcpu=apple-m1 ;;
                "darwin-x86_64 Darwin "*) cc=clang cxx=clang++ options='-arch x86_64' ;;
                *)
                    [ $# -gt 0 ] || { echo "blit-agent for $name: not on this machine"; continue; }
                    echo "blit-agent for $name is built on a Mac (Apple silicon's on such a one)" >&2
                    exit 1
                    ;;
            esac
            echo "blit-agent for $name"
            # (The folders build-in.sh knows, under one of their own.)
            at=$obj/$name
            mkdir -p "$at/obj"
            ln -s "$src" "$at/src"
            ln -s "$sql" "$at/sql"
            ln -s "$fst" "$at/fst"
            ln -s "$bin" "$at/out"
            # (sources.txt's "linux" ones are left out.)
            # shellcheck disable=SC2046
            CC=$cc CXX=$cxx MACOSX_DEPLOYMENT_TARGET=${MACOSX_DEPLOYMENT_TARGET:-14.0} BLIT_AT=$at BLIT_MAC=$options \
                sh "$src/agent/build-in.sh" "$name" "$source_hash" "$at/src/agent/blit-agent.cpp" \
                $(sed -e 's/#.*//' -e '/^[[:space:]]*$/d' "$src/agentcore/sources.txt" | awk -v at="$at" '$2 != "linux" { print at "/src/agentcore/" $1 }')
            continue
            ;;
    esac
    kind=linux-$name windows=''
    case $name in
        windows) image=blit-gcc:windows platform='' cc=x86_64-w64-mingw32ucrt-gcc cxx=x86_64-w64-mingw32ucrt-g++ kind=windows-x86_64 windows=1 ;;
        x86_64) image=gcc:16 platform=--platform=linux/amd64 cc=gcc cxx=g++ ;;
        aarch64) image=gcc:16 platform=--platform=linux/arm64 cc=gcc cxx=g++ ;;
        armv7) image=blit-gcc:cross platform='' cc=arm-linux-gnueabihf-gcc-16 cxx=arm-linux-gnueabihf-g++-16 ;;
        *) image=blit-gcc:cross platform='' cc=riscv64-linux-gnu-gcc-16 cxx=riscv64-linux-gnu-g++-16 ;;
    esac
    # (blit-gcc:cross, made the first time it is wanted, from Debian sid
    # for this machine's own processor: --pull, whatever debian:sid Docker
    # has already.)
    if [ "$image" = blit-gcc:cross ] && ! docker image inspect blit-gcc:cross >/dev/null 2>&1; then
        echo "blit-gcc:cross, the cross compilers' image"
        printf '%s\n' 'FROM debian:sid' \
            'RUN dpkg --add-architecture armhf && dpkg --add-architecture riscv64 && apt-get update && apt-get install -y --no-install-recommends g++-16-arm-linux-gnueabihf g++-16-riscv64-linux-gnu zlib1g-dev:armhf zlib1g-dev:riscv64 && rm -rf /var/lib/apt/lists/*' |
            docker build --pull -q -t blit-gcc:cross - >/dev/null
    fi
    if [ "$image" = blit-gcc:windows ] && ! docker image inspect blit-gcc:windows >/dev/null 2>&1; then
        echo "blit-gcc:windows, the Windows cross compiler's image"
        printf '%s\n' 'FROM ubuntu:26.10' \
            'RUN apt-get update && apt-get install -y --no-install-recommends g++-mingw-w64-ucrt64 libz-mingw-w64-dev && rm -rf /var/lib/apt/lists/*' |
            docker build --pull -q -t blit-gcc:windows - >/dev/null
    fi
    echo "blit-agent for $kind"
    mkdir -p "$obj/$name"
    # (Every source at once, as many as the machine has processors:
    # build-in.sh, inside the container, with these compilers.)
    # shellcheck disable=SC2086
    docker run --rm $platform -e CC="$cc" -e CXX="$cxx" -e BLIT_WINDOWS="$windows" -e WINDRES=x86_64-w64-mingw32ucrt-windres -v "$src:/src:ro" -v "$sql:/sql:ro" -v "$fst:/fst:ro" -v "$obj/$name:/obj" -v "$bin:/out" "$image" \
        sh /src/agent/build-in.sh "$kind" "$source_hash" /src/agent/blit-agent.cpp $core
done
ls -l "$bin"
# (Each is checked for size: blit carries them all inside itself.)
for f in "$bin"/blit-agent-*; do
    size=$(wc -c <"$f")
    [ "$size" -lt 8000000 ] || { echo "$f is $size bytes: more than 8 MB" >&2; exit 1; }
done
# (and each, built just now, from these sources)
[ $# -gt 0 ] || "$here/check.sh"
