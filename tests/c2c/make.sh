#!/bin/sh
# Makes the files tests/c2c has: ring.cpp for two processors by two compilers,
# and what perf (Linux's) says of samples of each, as blit asks it. They are
# kept in the repository, so that the tests need neither.
#   sh tests/c2c/make.sh   (needs g++-16, clang++, lld, perf, python3 and binutils)
set -e
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp" /tmp/blit-c2c' EXIT
rm -rf /tmp/blit-c2c && mkdir /tmp/blit-c2c
f="-std=c++20 -g -O2 -fno-exceptions -fno-rtti -fno-asynchronous-unwind-tables -ffreestanding -nostdlib -fno-stack-protector -ffile-prefix-map=$PWD=."
g++-16 $f -fno-ipa-icf -fno-inline-small-functions -fno-inline-functions-called-once -static -no-pie -Wl,--build-id=none ring.cpp -o ring-gcc
mkdir "$tmp/gnu" && : >"$tmp/gnu/stubs-32.h"  # (this machine's C library, read for another processor)
clang++ $f -fno-inline-functions --target=aarch64-linux-gnu -isystem /usr/include/c++/16 -isystem /usr/include/x86_64-linux-gnu/c++/16 -isystem /usr/include/x86_64-linux-gnu -isystem "$tmp" -fuse-ld=lld -mno-outline-atomics -static-pie -Wl,--build-id=none ring.cpp -o ring-clang
make() {  # ARCH PROGRAM BASE: ARCH.txt
    cp $2 /tmp/blit-c2c/ring
    objdump --dwarf=decodedline $2 >"$tmp/lines" 2>/dev/null || llvm-objdump --dwarf=decodedline $2 >"$tmp/lines"
    python3 perfdata.py $1 "$tmp/data" $2 /tmp/blit-c2c/ring $3 "$tmp/lines"
    {
        echo "blit: status 0"
        echo "blit: maps"
        perf script -i "$tmp/data" --show-mmap-events -F comm 2>/dev/null | grep PERF_RECORD_MMAP | grep / | sort -u
        echo "blit: report"
        LC_ALL=C perf c2c report -i "$tmp/data" --stdio --full-symbols 2>/dev/null
    } >$1.txt
}
make x86_64 ring-gcc 0
make aarch64 ring-clang 0xaaaac5e10000
ls -l
