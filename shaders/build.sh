#!/bin/sh
# Compiles the GLSL sources for each GPU backend (src/gpu/gpu.h):
#   SPIR-V for Vulkan, MSL source for Metal, and compiled Metal libraries
#   (.metallib) when Xcode's Metal compiler is there.
# Results land in shaders/gen and are checked in, so a normal build of blit
# needs none of these tools. A build of blit uses the .metallib files when
# they are there, and compiles the MSL when it starts otherwise.
#
#   shaders/build.sh           regenerate shaders/gen
#   shaders/build.sh --check   regenerate the SPIR-V and MSL into a
#                              temporary folder and fail if shaders/gen
#                              differs (CI: .github/workflows/shaders.yml)
#
# A shader may say #include "include/x.glsl": the file is put in in its
# place (and so may include others) before the compiler sees the source.
#
# Needs glslangValidator and spirv-cross at the versions shaders/tools.sh
# names, which it fetches (and builds) once into a cache folder; other
# versions give other bytes, which --check reports. GLSLANG_VALIDATOR and
# SPIRV_CROSS name other programs to use instead. For .metallib, Xcode
# (xcrun metal; in newer Xcodes the Metal toolchain is a separate download:
# xcodebuild -downloadComponent MetalToolchain); it is not checked by
# --check, which runs where there is no Metal compiler.
# The libraries are built for Metal 3.0 (macOS 13 and later), not the
# newest version the compiler knows: one built for the newest runs only on
# the newest macOS (macOS 26's GPUs refused a library of Metal 4.1, which
# macOS 27's compiler makes by default).
set -eu
cd "$(dirname "$0")"
# Xcode's Metal compiler, even when the system's developer folder is the
# Command Line Tools (which have none).
if ! xcrun -sdk macosx metal --version >/dev/null 2>&1 && [ -d /Applications/Xcode.app/Contents/Developer ]; then
    export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer
fi
check=0
case "${1:-}" in
    --check) check=1 ;;
    "") ;;
    *) echo "usage: shaders/build.sh [--check]" >&2; exit 2 ;;
esac
if [ -z "${GLSLANG_VALIDATOR:-}" ] || [ -z "${SPIRV_CROSS:-}" ]; then
    tools=$(./tools.sh)
    : "${GLSLANG_VALIDATOR:=$tools/glslangValidator}" "${SPIRV_CROSS:=$tools/spirv-cross}"
fi
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
if [ "$check" = 1 ]; then out=$tmp/gen; else out=gen; fi
mkdir -p "$out" "$tmp/src"

# A source with its #include lines replaced by the files they name
# (relative to shaders/), then, after #version, the lines given (\n
# between lines).
expand() { # source, lines to put after #version
    awk -v extra="$2" '
        function put(file,  line, parts) {
            while ((getline line < file) > 0) {
                if (line ~ /^#include "/) { split(line, parts, "\""); put(parts[2]) }
                else print line
            }
            close(file)
        }
        NR == 1 { print; if (extra != "") print extra; next }
        /^#include "/ { split($0, parts, "\""); put(parts[2]); next }
        { print }' "$1"
}

# grid.vert draws the full-screen triangle for every fragment shader:
# grid.frag is the text view, popup.frag the boxes drawn over it, image.frag
# a picture.
# The fragment shaders are each built again with BLIT_FX defined, and the
# text view's once more with BLIT_DIM as well: grid_fx.frag, grid_dim.frag
# and popup_fx.frag are made here from the one source of each.
for shader in grid.vert grid.frag popup.frag image.frag; do
    expand "$shader" "" >"$tmp/src/$shader"
done
expand grid.frag "#define BLIT_FX 1" >"$tmp/src/grid_fx.frag"
expand grid.frag '#define BLIT_FX 1\n#define BLIT_DIM 1' >"$tmp/src/grid_dim.frag"
expand popup.frag "#define BLIT_FX 1" >"$tmp/src/popup_fx.frag"

metal=0
if [ "$check" = 0 ] && xcrun -sdk macosx metal --version >/dev/null 2>&1; then metal=1; fi
for shader in grid.vert grid.frag popup.frag grid_fx.frag grid_dim.frag popup_fx.frag image.frag; do
    "$GLSLANG_VALIDATOR" -V -S "${shader##*.}" -o "$out/$shader.spv" "$tmp/src/$shader" >/dev/null
    "$SPIRV_CROSS" --msl --msl-version 20100 --msl-decoration-binding \
        --output "$out/$shader.msl" "$out/$shader.spv"
    if [ "$metal" = 1 ]; then
        xcrun -sdk macosx metal -x metal -std=metal3.0 -mmacosx-version-min=13.0 -c "$out/$shader.msl" -o "$tmp/$shader.air"
        xcrun -sdk macosx metallib "$tmp/$shader.air" -o "$out/$shader.metallib"
    fi
done

if [ "$check" = 1 ]; then
    stale=$( { ls "$out"; ls gen | grep -E '\.(spv|msl)$'; } | sort -u | while read -r f; do
        cmp -s "$out/$f" "gen/$f" || echo "  shaders/gen/$f"
    done)
    if [ -n "$stale" ]; then
        echo "shaders/gen is not what the shader sources give:" >&2
        echo "$stale" >&2
        echo "Run shaders/build.sh (on a Mac with Xcode, for the .metallib files too) and commit shaders/gen." >&2
        exit 1
    fi
    echo "shaders/gen is what the shader sources give."
    exit 0
fi
ls -l gen
