#!/bin/sh
# Each fuzzer for SECONDS, from a corpus seeded with the tests' own files:
#
#   fuzz/run.sh BUILD_DIR [SECONDS] [OUT_DIR] [AT_ONCE]
#
# (BUILD_DIR: fuzz/CMakeLists.txt's build.) The corpus each grows is kept
# in OUT_DIR/corpus/NAME (default build-fuzz-out), and an input that
# crashed one in OUT_DIR/crashes/NAME: run the fuzzer on that file alone
# to see it again. fuzz/seeds/NAME holds inputs made to seed one (where
# the tests' own files are not enough). fuzz/corpus/NAME holds inputs that crashed one once (put
# one there when its bug is fixed): each is tried first, and seeds the
# corpus. AT_ONCE of them run side by side (default: one for each CPU).
# Exit 1 if any crashed.
set -u
export UBSAN_OPTIONS="${UBSAN_OPTIONS:-print_stacktrace=1}"  # (what is undefined says where it was called from too)
build=${1:?usage: fuzz/run.sh BUILD_DIR [SECONDS] [OUT_DIR] [AT_ONCE]}
seconds=${2:-120}
out=${3:-build-fuzz-out}
at_once=${4:-$(nproc 2>/dev/null || sysctl -n hw.ncpu)}
top=$(cd "$(dirname "$0")/.." && pwd)
# One of them, NAME: its inputs, those that crashed it once, then the fuzzing.
one() {
    name=$1
    failed=0
    mkdir -p "$out/corpus/$name" "$out/crashes/$name"
    # (fuzz/seeds/NAME: inputs made for it, where the tests have none)
    for f in "$top"/fuzz/seeds/"$name"/*; do
        [ -f "$f" ] && cp "$f" "$out/corpus/$name/seed-$(basename "$f")"
    done
    # (the inputs that crashed it before, each first, alone: still fixed?)
    for f in "$top"/fuzz/corpus/"$name"/*; do
        [ -f "$f" ] || continue
        cp "$f" "$out/corpus/$name/regress-$(basename "$f")"
        if ! "$build/fuzz_$name" -rss_limit_mb=4096 -timeout=20 "$f" >"$out/$name-regress.log" 2>&1; then
            failed=1
            echo "fuzz_$name crashes again on fuzz/corpus/$name/$(basename "$f")"
            grep -E "^(==[0-9]+==ERROR|SUMMARY)" "$out/$name-regress.log" | head -5
        fi
    done
    echo "== $name, $seconds s"
    if ! "$build/fuzz_$name" -max_total_time="$seconds" -rss_limit_mb=4096 -timeout=20 -print_final_stats=1 \
        -artifact_prefix="$out/crashes/$name/" "$out/corpus/$name" 2>"$out/$name.log"; then
        failed=1
        echo "fuzz_$name crashed: $(ls "$out/crashes/$name" | head -3)"
        grep -E "^(==[0-9]+==ERROR|SUMMARY|fuzz/.*: not so)" "$out/$name.log" | head -5
        # (Where, and its input if it is short: enough to see it again from the log alone.)
        grep -E "^ +#[0-9]+ .*/(src|fuzz|agent)/" "$out/$name.log" | head -12
        for f in "$out/crashes/$name"/*; do
            [ -f "$f" ] && [ "$(wc -c <"$f")" -le 6000 ] && echo "$(basename "$f") (Base64): $(base64 <"$f" | tr -d '\n')"
        done | head -3
    fi
    tail -12 "$out/$name.log" | grep -E "stat::|cov:" | tail -3
    return $failed
}
if [ -n "${BLIT_FUZZ_ONE:-}" ]; then
    one "$4"
    exit
fi
seed() {  # NAME FILES...: the corpus, seeded once with the tests' own files
    name=$1
    shift
    mkdir -p "$out/corpus/$name"
    for f in "$@"; do
        [ -f "$f" ] && cp "$f" "$out/corpus/$name/seed-$(basename "$f")"
    done
}
seed vcd "$top"/tests/wave/*.vcd
seed mat "$top"/tests/matlab/*.mat
seed arrow "$top"/tests/arrow/*.arrow
seed matlab "$top"/tests/matlab/checks/*.m
seed elf "$top"/tests/elf/*.elf "$top"/tests/faults/*.elf
seed exr "$top"/tests/images/*.exr
seed json "$top"/tests/*.json "$top"/tests/*/*.json "$top"/tests/*/*.ipynb "$top"/tests/*/*.sarif
seed archive "$top"/tests/*/*.zip
seed nest "$top"/tests/nest/*.* "$top"/tests/nest/packed/*
seed markdown "$top"/README.md "$top"/docs/*.md "$top"/tests/markdown/*.md
seed notelive "$top"/README.md "$top"/docs/*.md "$top"/tests/markdown/*.md
seed xml "$top"/tests/*/*.svd "$top"/tests/*/*.xml "$top"/tests/*/*.slx
seed fwimage "$top"/tests/elf/*.elf
seed binfile "$top"/tests/binaries/*.* "$top"/tests/elf/*.elf "$top"/tests/sizemap/*.map "$top"/fuzz/seeds/fwimage/*
seed kicad "$top"/tests/kicad/*.kicad_sch "$top"/tests/kicad/*.net
seed ioc "$top"/tests/stm32/*.ioc "$top"/tests/stm32/*.xml "$top"/tests/kicad/*.ioc
seed texture "$top"/tests/images/*.png
seed graphics "$top"/tests/graphics/*.rdc "$top"/tests/graphics/*.xml
seed rgp "$top"/tests/graphics/*.rgp
seed picture "$top"/tests/images/*.png "$top"/tests/images/*.gif "$top"/tests/images/*.svg "$top"/docs/*.png
seed pdf "$top"/tests/images/*.pdf
seed fst "$top"/tests/wave/*.fst
names=$(cd "$build" && ls fuzz_* 2>/dev/null | sed 's/^fuzz_//')
[ -n "$names" ] || { echo "no fuzz_* in $build" >&2; exit 1; }
# (Each is this script again, for that one alone; what it says is kept whole.)
export BLIT_FUZZ_ONE=1
printf '%s\n' $names | xargs -P "$at_once" -I NAME sh -c 'said=$(sh "$@" 2>&1); r=$?; printf "%s\n" "$said"; exit $r' sh "$0" "$build" "$seconds" "$out" NAME || exit 1
