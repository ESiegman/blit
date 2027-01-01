#!/bin/sh
# blit built and tested on Linux, inside the image .github/ci/linux.Dockerfile
# makes (tests.yml's and nightly.yml's linux jobs, and by hand: see the
# Dockerfile):
#
#   .github/ci/linux.sh build [CMAKE_FLAG...]        configure and build build-debug, the grammars installed
#   .github/ci/linux.sh pin PARTS                    the tests split over PARTS machines, kept in build-debug for
#                                                    every one of them (.github/ci/part.py --pin)
#   .github/ci/linux.sh test PART PARTS [LABEL] [CTEST_ARG...]
#                                                    part PART of PARTS of the tests (.github/ci/part.py)
#
# Run from the top of the sources. HOME is the sources' .ci-home, so the
# grammars blit installs there go with the build from one job to the next.
# BLIT_CI_BUILD names another build folder (a sanitizer's, coverage's);
# BLIT_CI_JOBS how many tests run at once (all the CPUs when unset), and
# CCACHE_MAXSIZE the ccache's size (1G).
set -eu
export HOME="$PWD/.ci-home"
mkdir -p "$HOME"
export CCACHE_DIR="$PWD/.ccache" CCACHE_BASEDIR="$PWD" CCACHE_MAXSIZE="${CCACHE_MAXSIZE:-1G}" CCACHE_COMPILERCHECK=content
build=${BLIT_CI_BUILD:-build-debug}

case "${1:-}" in
build)
    shift
    cmake -S . -B "$build" -G Ninja \
        -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++ \
        -DCMAKE_BUILD_TYPE=Debug -DBLIT_OPTIMIZE_DEBUG=ON -DBLIT_LTO=OFF -DBLIT_NATIVE=OFF \
        -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache "$@"
    ccache --zero-stats
    cmake --build "$build" -j "$(nproc)"
    ccache --show-stats
    # (GitHub answers 503 for some seconds now and then: those not there yet once more, after a pause.)
    "$build"/blit --install-grammar all || { sleep 60; "$build"/blit --install-grammar all; }
    "$build"/blit --grammars
    ;;
pin)
    python3 .github/ci/part.py --pin "$build" "${2:?parts}"
    ;;
test)
    part=${2:?part}
    parts=${3:?parts}
    label=${4:-linux}
    shift 3
    [ $# -gt 0 ] && shift
    # (What the machine is: the Vulkan device the tests draw with, lavapipe.)
    "$build"/blit --info || true
    tests=$(python3 .github/ci/part.py "$build" "$part" "$parts")
    python3 .github/ci/ctest.py "$build" "$tests" "$label $part/$parts" -j "${BLIT_CI_JOBS:-$(nproc)}" "$@"
    ;;
*)
    echo "usage: .github/ci/linux.sh build [CMAKE_FLAG...] | pin PARTS | test PART PARTS [LABEL] [CTEST_ARG...]" >&2
    exit 2
    ;;
esac
