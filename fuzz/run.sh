#!/bin/sh
# Each fuzzer for SECONDS, from a corpus seeded with the tests' own files:
#
#   fuzz/run.sh BUILD_DIR [SECONDS] [OUT_DIR]
#
# (BUILD_DIR: fuzz/CMakeLists.txt's build.) The corpus each grows is kept
# in OUT_DIR/corpus/NAME (default build-fuzz-out), and an input that
# crashed one in OUT_DIR/crashes/NAME: run the fuzzer on that file alone
# to see it again. Exit 1 if any crashed.
set -u
build=${1:?usage: fuzz/run.sh BUILD_DIR [SECONDS] [OUT_DIR]}
seconds=${2:-120}
out=${3:-build-fuzz-out}
top=$(cd "$(dirname "$0")/.." && pwd)
seed() {  # NAME FILES...: the corpus, seeded once
    name=$1
    shift
    mkdir -p "$out/corpus/$name" "$out/crashes/$name"
    for f in "$@"; do
        [ -f "$f" ] && cp "$f" "$out/corpus/$name/seed-$(basename "$f")"
    done
}
seed vcd "$top"/tests/wave/*.vcd
seed wavewire
seed mat "$top"/tests/matlab/*.mat
seed elf "$top"/tests/elf/*.elf "$top"/tests/faults/*.elf
failed=0
for name in vcd wavewire mat elf; do
    echo "== $name, $seconds s"
    if ! "$build/fuzz_$name" -max_total_time="$seconds" -rss_limit_mb=4096 -timeout=20 -print_final_stats=1 \
        -artifact_prefix="$out/crashes/$name/" "$out/corpus/$name" 2>"$out/$name.log"; then
        failed=1
        echo "fuzz_$name crashed: $(ls "$out/crashes/$name" | head -3)"
        grep -E "^(==[0-9]+==ERROR|SUMMARY)" "$out/$name.log" | head -5
    fi
    tail -12 "$out/$name.log" | grep -E "stat::|cov:" | tail -3
done
exit $failed
