#!/bin/sh
# blit's Linux release, built on AlmaLinux 9 so that what it makes runs on
# any Linux with glibc 2.35 or later (Ubuntu 22.04, Debian 12, Fedora 36 and
# newer) and on RHEL 9 and its rebuilds (2.34, with the one 2.35 function
# GCC's unwinder asks for, _dl_find_object, brought back). Run inside an almalinux:9 container, from the top of
# the sources:
#
#   docker run --rm --network host -v "$PWD:/src" -w /src almalinux:9 packaging/linux/build.sh 0.2.0
#
# For the processor it runs on, x86-64 or ARM64 (CPU below: x86_64 or
# aarch64, as uname says). package.sh and flatpak.sh make the packages of
# what it leaves.
#
# GCC 16 is Red Hat's toolset (libstdc++ linked in, as on every Linux
# build). SDL3 is built from its sources, at the version blit is tested
# with; Lua, tree-sitter, Vulkan's headers, HarfBuzz and Hunspell are in
# third_party and compiled in (with Hunspell's en_US dictionary in
# share/blit/hunspell, and the grammars for syntax colours, built at the
# revisions src/syntax/grammars.cpp pins, in share/blit/parsers); SDL3 and the picture readers (libpng,
# libjpeg-turbo, giflib, libwebp) are carried beside the program. glibc, the Vulkan loader, fontconfig and FreeType are
# the system's, and so are librsvg and poppler, which blit loads only when
# an SVG or a PDF is opened. Leaves
# out/blit-VERSION-CPU.AppImage, out/blit-VERSION-linux-CPU.tar.gz,
# their SHA-256 and out/linux-glibc.txt (the newest glibc symbol it uses).
set -eu
version=${1:?usage: packaging/linux/build.sh VERSION}
cpu=$(uname -m)
SDL=release-3.4.20
deps=/opt/blit-deps
top=$(pwd)
work=$(mktemp -d)

dnf -q -y install dnf-plugins-core
dnf config-manager --set-enabled crb
dnf -q -y install gcc-toolset-16-gcc-c++ gcc-toolset-16-libstdc++-devel gcc-toolset-16-binutils \
    git file make diffutils tar gzip findutils python3-pip \
    freetype-devel fontconfig-devel zlib-devel vulkan-loader-devel \
    libpng-devel turbojpeg-devel giflib-devel libwebp-devel cairo-devel librsvg2-devel poppler-glib-devel \
    libX11-devel libXext-devel libXrandr-devel libXcursor-devel libXi-devel libXScrnSaver-devel libXfixes-devel libXtst-devel \
    libxkbcommon-devel wayland-devel wayland-protocols-devel mesa-libEGL-devel libdecor-devel
# (Pinned: what builds a release is what was tried, not whatever is newest.)
pip3 install -q 'cmake==3.31.6' 'ninja==1.13.2'
tools=/opt/rh/gcc-toolset-16/root/usr/bin
export PATH="/usr/local/bin:$tools:$PATH" CC="$tools/gcc" CXX="$tools/g++"
# (cc and c++ by those names too: what blit builds the grammars it carries with)
for n in cc:gcc c++:g++; do [ -e "$tools/${n%%:*}" ] || ln -sf "$tools/${n#*:}" "/usr/local/bin/${n%%:*}"; done

# linuxdeploy, at a tagged build checked against the SHA-256 kept here (not
# its "continuous" build, which changes under the same name): it runs with
# the release's files in hand.
LINUXDEPLOY=1-alpha-20250213-2
case $cpu in
x86_64) LINUXDEPLOY_SHA256=4648f278ab3ef31f819e67c30d50f462640e5365a77637d7e6f2ad9fd0b4522a ;;
aarch64) LINUXDEPLOY_SHA256=06706ac8189797dccd36bd384105892cb5e6e71f784f4df526cc958adc223cd6 ;;
*) echo "blit's Linux releases are for x86_64 and aarch64, not $cpu" >&2; exit 1 ;;
esac

# SDL3: the video and events blit uses (no sound, camera or joysticks to bring their libraries along).
# (SDL3 and blit each made with the RPATH linuxdeploy would give them, so
# that its patchelf has nothing to move: to make room for a longer one it
# moves sections about, and on x86-64 it left SDL3's .init where the loader
# no longer finds it, a blit that crashed before main.)
git clone -q --depth 1 -b "$SDL" https://github.com/libsdl-org/SDL.git "$work/SDL"
# shellcheck disable=SC2016 # ($ORIGIN is the loader's)
cmake -S "$work/SDL" -B "$work/SDL/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$deps" -DCMAKE_INSTALL_LIBDIR=lib \
    -DCMAKE_INSTALL_RPATH='$ORIGIN' -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF \
    -DSDL_AUDIO=OFF -DSDL_CAMERA=OFF -DSDL_JOYSTICK=OFF -DSDL_HAPTIC=OFF -DSDL_HIDAPI=OFF -DSDL_SENSOR=OFF -DSDL_POWER=OFF
cmake --build "$work/SDL/build"
cmake --install "$work/SDL/build"

# blit.
# shellcheck disable=SC2016
cmake -S "$top" -B "$work/blit" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr -DBLIT_NATIVE=OFF \
    -DCMAKE_PREFIX_PATH="$deps" -DBLIT_VERSION="$version" -DBLIT_REQUIRE_AGENTS=ON \
    -DCMAKE_INSTALL_RPATH='$ORIGIN/../lib'
cmake --build "$work/blit"
rm -rf "$work/AppDir"
DESTDIR="$work/AppDir" cmake --install "$work/blit"

# The grammars for syntax colours, built at the revisions src/syntax/grammars.cpp
# pins and carried in share/blit (parsers/ and queries/), so that a fresh
# install has colours without a C compiler (blit looks there after its own
# grammar folder).
# (GitHub answers 503 for some seconds now and then: those not there yet once more, after a pause.)
grammars() { BLIT_GRAMMAR_INSTALL_DIR="$work/AppDir/usr/share/blit" LD_LIBRARY_PATH="$deps/lib" "$work/AppDir/usr/bin/blit" --install-grammar all; }
grammars || { sleep 60; grammars; }
rm -rf "$work/AppDir/usr/share/blit/build"
ls "$work"/AppDir/usr/share/blit/parsers/cpp.so "$work"/AppDir/usr/share/blit/parsers/python.so "$work"/AppDir/usr/share/blit/queries >/dev/null

# The AppImage, SDL3 carried inside it (and beside the program in the tarball).
curl -sSfL -o "$work/linuxdeploy" "https://github.com/linuxdeploy/linuxdeploy/releases/download/$LINUXDEPLOY/linuxdeploy-$cpu.AppImage"
echo "$LINUXDEPLOY_SHA256  $work/linuxdeploy" | sha256sum -c - || { echo "linuxdeploy $LINUXDEPLOY is not the file whose SHA-256 is kept here" >&2; exit 1; }
chmod +x "$work/linuxdeploy"
cd "$work"
APPIMAGE_EXTRACT_AND_RUN=1 ARCH=$cpu LINUXDEPLOY_OUTPUT_VERSION="$version" LD_LIBRARY_PATH="$deps/lib" ./linuxdeploy --appdir AppDir \
    --executable AppDir/usr/bin/blit \
    --desktop-file AppDir/usr/share/applications/blit.desktop \
    --icon-file AppDir/usr/share/icons/hicolor/256x256/apps/blit.png \
    --exclude-library 'libvulkan.so*' \
    --exclude-library 'libglib-2.0.so*' --exclude-library 'libpcre*.so*' --exclude-library 'libgraphite2.so*' \
    --exclude-library 'libxml2.so*' --exclude-library 'liblzma.so*' --exclude-library 'libbz2.so*' --exclude-library 'libbrotli*.so*' \
    --output appimage
# Only what few systems have, or have at the version blit was built with:
# what the system's FreeType, HarfBuzz and fontconfig need is the system's
# (an older GLib beside blit would be the one its dlopen() of librsvg and
# poppler found, under the system's newer ones).
for f in AppDir/usr/lib/*; do
    case "${f##*/}" in
        libSDL3.so* | libpng16.so* | libgif.so* | libturbojpeg.so* | libwebp.so* | libwebpdemux.so*) ;;
        *) echo "not meant to be carried: ${f##*/}" >&2; exit 1 ;;
    esac
    # (and each with its license in the notices)
    stem=${f##*/}
    stem=${stem%%.so*}
    grep -q "\`$stem\`" "$top/THIRD_PARTY_NOTICES.md" || { echo "carried without its notice in THIRD_PARTY_NOTICES.md: $stem" >&2; exit 1; }
done
ls AppDir/usr/share/doc/blit/LICENSE AppDir/usr/share/doc/blit/NOTICE AppDir/usr/share/doc/blit/THIRD_PARTY_NOTICES.md >/dev/null
ls AppDir/usr/share/blit/hunspell/en_US.aff AppDir/usr/share/blit/hunspell/en_US.dic AppDir/usr/share/blit/install.sh >/dev/null

# Started as it is packed, not as it was compiled: linuxdeploy has been over
# every file since.
AppDir/usr/bin/blit --version || { echo "the packed blit does not start" >&2; exit 1; }

mkdir -p "$top/out"
dir="blit-$version-linux-$cpu"
rm -rf "$dir" && mkdir "$dir"
cp -a AppDir/usr/bin AppDir/usr/lib AppDir/usr/share "$dir/"
tar -czf "$top/out/$dir.tar.gz" "$dir"
mv ./blit*.AppImage "$top/out/blit-$version-$cpu.AppImage"
for f in AppDir/usr/bin/blit AppDir/usr/lib/*.so* AppDir/usr/share/blit/parsers/*.so; do objdump -T "$f" | grep -o 'GLIBC_[0-9.]*'; done | sort -uV | tail -1 > "$top/out/linux-glibc.txt"
(cd "$top/out" && for f in blit-*; do case "$f" in *.sha256) ;; *) sha256sum "$f" > "$f.sha256" ;; esac; done)
ls -l "$top/out" AppDir/usr/lib
echo "needs $(cat "$top/out/linux-glibc.txt")"
