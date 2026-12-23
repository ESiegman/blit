#!/bin/sh
# Makes what tests/abi has besides its sources: a small C++ library in two
# versions (v1, v2), each as libabigail (.abi) and abi-dumper (.dump) write
# it down, the two checkers' reports of the difference, and their reports of
# a C library with one of most kinds of change (more1, more2). They are kept
# in the repository, so that the tests need no compiler and no checker.
#   sh make.sh    (g++, abigail-tools, abi-dumper, abi-compliance-checker)
set -e
cd "$(dirname "$0")"
here=$PWD
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
flags="-g -Og -shared -fPIC -nostdlib -fno-ident -fcf-protection=none -Wl,-z,noseparate-code -Wl,--build-id=none"
report() { # NAME: $tmp/1 and $tmp/2's libraries compared by both
    (
        cd "$tmp"
        for n in 1 2; do
            abidw --out-file $n.abi $n/lib.so
            abi-dumper $n/lib.so -o $n.dump -lver $n >/dev/null 2>&1
        done
        abidiff --leaf-changes-only --impacted-interfaces --no-show-relative-offset-changes 1.abi 2.abi >"$here/$1.abidiff" || [ $? -ge 4 ]
        abi-compliance-checker -l library -old 1.dump -new 2.dump -xml -report-path report.xml >/dev/null </dev/null || [ $? = 1 ]
        cp report.xml "$here/$1.xml"
    )
}
for n in 1 2; do
    mkdir -p "$tmp/$n" "$tmp/build"
    rm -rf "$tmp/build/"*
    cp -r v$n/inc v$n/src "$tmp/build"
    (cd "$tmp/build" && g++ $flags -ffile-prefix-map="$PWD"=. -Wl,-soname,libshape.so.1 -Iinc src/shape.cpp -o "$tmp/$n/lib.so")
done
report shape
for n in 1 2; do
    cp "$tmp/$n/lib.so" v$n/libshape.so
    cp "$tmp/$n.abi" v$n/libshape.abi
    cp "$tmp/$n.dump" v$n/libshape.dump
done
for n in 1 2; do
    rm -rf "$tmp/build/"*
    cp more$n.h "$tmp/build/more.h"
    cp more$n.c "$tmp/build/more.c"
    (cd "$tmp/build" && gcc $flags -ffile-prefix-map="$PWD"=. -Wl,-soname,libmore.so.$n more.c -o "$tmp/$n/lib.so")
done
report more
