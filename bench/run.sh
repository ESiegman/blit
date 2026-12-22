#!/bin/sh
# Runs the whole benchmark suite and writes bench/results/LABEL.jsonl (not
# committed: only the latest baseline, r32-dock-after.jsonl, is; the older
# runs are assets of the bench-results-2026-11 release).
#   bench/run.sh LABEL [--no-window]
# Offscreen runs draw into a texture with no window. Window runs open a real
# window for a few seconds each (startup, frame pacing, idle).
set -eu
cd "$(dirname "$0")/.."
label=${1:?usage: bench/run.sh LABEL [--no-window]}
window=1
[ "${2:-}" = "--no-window" ] && window=0
out=bench/results/$label.jsonl
data=bench/data
# Benchmarks exist only in a Debug build, and only mean something when that
# build is optimized like a release:
#   cmake -S . -B build-bench -G Ninja -DCMAKE_BUILD_TYPE=Debug -DBLIT_OPTIMIZE_DEBUG=ON
#   cmake --build build-bench
build=${BLIT_BUILD:-build-bench}
bench=./$build/blit_bench
size=2560x1600
if [ ! -x $bench ]; then
    echo "no $bench: configure $build with -DCMAKE_BUILD_TYPE=Debug -DBLIT_OPTIMIZE_DEBUG=ON and build it" >&2
    exit 1
fi
if ! grep -q "BLIT_OPTIMIZE_DEBUG:BOOL=ON" $build/CMakeCache.txt; then
    echo "$build is not optimized (BLIT_OPTIMIZE_DEBUG is off): its numbers would mean nothing" >&2
    exit 1
fi

# The frame scenarios (and their settings, as init.lua files in
# $build/bench-init) are defined in bench/scenarios.py, which bench/compare
# and bench/nightly run too; `bench/scenarios.py list` names them. The text
# core below measures the defaults, with no language server started.
mkdir -p $data
printf 'blit.opt.lsp.enabled = false\nblit.opt.editor.modal = false\nblit.opt.editor.tab_bar = false\nblit.opt.editor.line_numbers = false\nblit.opt.editor.indent_guides = false\n' >$data/bench.lua
export BLIT_INIT=$PWD/$data/bench.lua
export BLIT_NO_OPEN=1 BLIT_SUDO=/usr/bin/false  # (no Finder, browser or administrator prompt while it runs)
scen() { python3 bench/scenarios.py run --build $build --data $data "$@" >>"$out"; }

[ -f $data/log-1g.txt ] || $bench gen $data
: >"$out"

echo "== text core (headless)"
for f in code-1m code-100m log-1g longline-64m utf8-16m; do
    $bench run $data/$f.txt >>"$out"
done

# With BLIT_BENCH_FONT naming a font that has ligatures (for example
# "Victor Mono"), also measure the grid fill with ligatures on.
if [ -n "${BLIT_BENCH_FONT:-}" ]; then
    for f in code-100m log-1g; do
        BLIT_BENCH_LIGATURES=1 $bench run $data/$f.txt fill >>"$out"
    done
fi

# Syntax highlighting, on real C++ (blit's own source, repeated). Needs a C++
# tree-sitter grammar; without one these lines are simply absent.
# (Each library's .cpp files, then their .hpp, by their names, as
# bench/scenarios.py puts them together.)
(cd src && for ext in cpp hpp; do ls ./*/*.$ext | grep -v '^\./agent/' | LC_ALL=C sort -t/ -k3; done) | (cd src && xargs cat) >$data/real-200k.cpp
for i in 1 2 3 4 5 6 7 8 9 10; do cat $data/real-200k.cpp; done >$data/real-2m.cpp
for f in real-200k real-2m; do
    $bench run $data/$f.cpp syntax >>"$out"
done

echo "== language server client (against the test server)"
$bench run $data/real-200k.cpp lsp >>"$out"
# Typing with a server attached, and frames with every kind of popup open.
scen assist popups

echo "== notes (10,000 of them indexed, changed and searched)"
$bench notes $data >>"$out"

echo "== frames (offscreen $size)"
# The text view alone (no tab bar, line numbers or indent lines, so that the
# numbers compare with earlier rounds), typing as it arrives (without Vim,
# in Vim's Insert mode, and Normal-mode motions), then the same scroll with
# the looks on, with everything on, in four splits, and at 4608x2592.
scen suite_frames

if [ $window = 1 ]; then
    echo "== window"
    scen window
fi
echo "wrote $out ($(wc -l <"$out") results)"
