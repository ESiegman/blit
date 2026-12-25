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
# processor, blit-gcc:armv7 or blit-gcc:riscv64, which this script makes when
# Docker has not got it: Ubuntu's GCC 16 cross compiler, told the processor
# (armv7-a, VFPv3-D16, Thumb-2, hard float; rv64gc lp64d), with the headers
# and static libraries (C, C++, GCC's own, zlib) of Docker's official
# buildpack-deps image of Debian 14 for that processor. They are copied out
# of that image, which never runs: Ubuntu's own for riscv64 are made for
# RVA23, which few boards have, and Debian sid's cross compilers can't be
# installed on a day when its packages disagree. Windows's is
# cross-compiled in blit-gcc:windows, made the same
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
        armv7) image=blit-gcc:armv7 platform='' cc=cross-gcc cxx=cross-g++ ;;
        *) image=blit-gcc:riscv64 platform='' cc=cross-gcc cxx=cross-g++ ;;
    esac
    # (blit-gcc:armv7 and blit-gcc:riscv64, each made the first time it is
    # wanted, for this machine's own processor: --pull, whatever of its two
    # images Docker has already. cross-gcc and cross-g++ are the compiler
    # with that processor's files, under /there, in place of Ubuntu's.)
    case $name in
        armv7) cpu=arm/v7 triple=arm-linux-gnueabihf options='-march=armv7-a+fp -mthumb -mfloat-abi=hard' ;;
        riscv64) cpu=riscv64 triple=riscv64-linux-gnu options='-march=rv64gc -mabi=lp64d' ;;
        *) cpu='' ;;
    esac
    if [ -n "$cpu" ] && ! docker image inspect "$image" >/dev/null 2>&1; then
        echo "$image, the cross compiler's image"
        lib=/there/usr/lib inc=/there/usr/include
        options="$options --sysroot=/there -B$lib/gcc/$triple/16 -B$lib/$triple -L$lib/gcc/$triple/16 -L$lib/$triple -nostdinc"
        plus="-isystem $inc/c++/16 -isystem $inc/$triple/c++/16 -isystem $inc/c++/16/backward"
        c="-isystem $lib/gcc/$triple/16/include -isystem $inc/$triple -isystem $inc"
        docker build --pull -t "$image" - <<END
FROM --platform=linux/$cpu buildpack-deps:forky AS there
FROM ubuntu:26.10
RUN apt-get update && apt-get install -y --no-install-recommends g++-16-$triple && rm -rf /var/lib/apt/lists/*
COPY --from=there /usr/include $inc
COPY --from=there /usr/lib/linux $lib/linux
COPY --from=there /usr/lib/gcc/$triple $lib/gcc/$triple
COPY --from=there /usr/lib/$triple $lib/$triple
RUN printf '#!/bin/sh\nexec %s "\$@"\n' '$triple-gcc-16 $options $c' >/usr/local/bin/cross-gcc
RUN printf '#!/bin/sh\nexec %s "\$@"\n' '$triple-g++-16 $options $plus $c' >/usr/local/bin/cross-g++
RUN chmod +x /usr/local/bin/cross-gcc /usr/local/bin/cross-g++
END
    fi
    if [ "$image" = blit-gcc:windows ] && ! docker image inspect blit-gcc:windows >/dev/null 2>&1; then
        echo "blit-gcc:windows, the Windows cross compiler's image"
        printf '%s\n' 'FROM ubuntu:26.10' \
            'RUN apt-get update && apt-get install -y --no-install-recommends g++-mingw-w64-ucrt64 libz-mingw-w64-dev && rm -rf /var/lib/apt/lists/*' |
            docker build --pull -t blit-gcc:windows -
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
