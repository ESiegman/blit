#!/bin/sh
# The shader compilers shaders/build.sh uses, at the versions that made
# shaders/gen: glslang's release build, and SPIRV-Cross built from its
# source. Another version of either gives other bytes, and CI
# (.github/workflows/shaders.yml) checks that shaders/gen is what these
# give. Fetched once into a cache folder; prints the folder their programs
# are in.
#
# To move to newer versions: change them and the checksums here, run
# shaders/build.sh, and commit the new shaders/gen with it.
set -eu
GLSLANG=16.6.0
GLSLANG_LINUX_X64=2c34071f56ecf39d16233294d3739cf43f981fd39080f2fd9dccb782101191ce
GLSLANG_MACOS=4f8c05f2888a73ed0b7b274bc524af9130e09ae94b43c0f3f9ed83cfae852834
SPIRV_CROSS=vulkan-sdk-1.4.363.0
SPIRV_CROSS_SRC=f708982e88b763ef5b0394ed468fc2c3628f68cdab89f2e7a946cd628c04e721

dir=${BLIT_SHADER_TOOLS:-${XDG_CACHE_HOME:-$HOME/.cache}/blit/shader-tools}/glslang-$GLSLANG-$SPIRV_CROSS
bin=$dir/bin
if [ -x "$bin/glslangValidator" ] && [ -x "$bin/spirv-cross" ]; then
    echo "$bin"
    exit 0
fi

sha256() { if command -v sha256sum >/dev/null 2>&1; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }
fetch() { # url, sha256, output
    curl -fsSL --retry 3 -o "$3" "$1"
    got=$(sha256 "$3")
    if [ "$got" != "$2" ]; then
        echo "shaders/tools.sh: $1 has checksum $got, not $2" >&2
        exit 1
    fi
}

case "$(uname -s)-$(uname -m)" in
    Linux-x86_64) platform=linux-x86_64 sum=$GLSLANG_LINUX_X64 ;;
    Darwin-*) platform=macos-universal sum=$GLSLANG_MACOS ;;
    *) echo "shaders/tools.sh: no glslang $GLSLANG release build for $(uname -s) $(uname -m)" >&2; exit 1 ;;
esac

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$bin"

fetch "https://github.com/KhronosGroup/glslang/releases/download/$GLSLANG/glslang-$GLSLANG-$platform-release.tar.gz" "$sum" "$work/glslang.tgz" >&2
tar -xzf "$work/glslang.tgz" -C "$work" bin
cp -L "$work/bin/glslang" "$bin/glslangValidator"  # (glslangValidator is a link to it)

fetch "https://github.com/KhronosGroup/SPIRV-Cross/archive/refs/tags/$SPIRV_CROSS.tar.gz" "$SPIRV_CROSS_SRC" "$work/spirv-cross.tgz" >&2
tar -xzf "$work/spirv-cross.tgz" -C "$work"
jobs=$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)
cmake -S "$work/SPIRV-Cross-$SPIRV_CROSS" -B "$work/build" -DCMAKE_BUILD_TYPE=Release \
    -DSPIRV_CROSS_ENABLE_TESTS=OFF -DSPIRV_CROSS_SHARED=OFF -DSPIRV_CROSS_CLI=ON >/dev/null
cmake --build "$work/build" --target spirv-cross -j "$jobs" >/dev/null
cp "$work/build/spirv-cross" "$bin/"
echo "$bin"
