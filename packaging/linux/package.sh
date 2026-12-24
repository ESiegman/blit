#!/bin/sh
# The packages of blit's Linux release, made of the tarballs build.sh left
# (so the program in each is the very one of the tarball):
#
#   packaging/linux/package.sh VERSION [FOLDER]     (FOLDER: out)
#
# For each FOLDER/blit-VERSION-linux-CPU.tar.gz there (CPU: x86_64, aarch64),
# beside it, with their SHA-256:
#
#   blit-VERSION-linux-CPU.deb   Debian, Ubuntu and theirs
#   blit-VERSION-linux-CPU.rpm   Fedora, RHEL and its rebuilds
#
# and, with both tarballs there, blit-VERSION-aur.tar.gz: the PKGBUILD and
# .SRCINFO of the AUR's blit-bin, which fetches the release's tarballs
# (aur/PKGBUILD.in). Flatpak's is flatpak.sh's.
#
# A package holds the tarball's folder whole as /usr/lib/blit, the libraries
# it carries with it (never where another program would find them), and
# /usr/bin/blit, the menu entry, the icon and the license where the system
# has everyone's. share/blit/package in it says which package it is:
# src/core/package.hpp and install.sh read it, and leave blit's updates and
# its removal to the package manager.
#
# Runs on any Linux with dpkg-deb and rpmbuild (Ubuntu: apt install rpm),
# whichever processor the packages are for: nothing in them is run.
set -eu
version=${1:?usage: packaging/linux/package.sh VERSION [FOLDER]}
out=$(cd "${2:-out}" && pwd)
here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
umask 022

maintainer="Eren Siegman <167117035+ESiegman@users.noreply.github.com>"
url=https://github.com/ESiegman/blit
summary="A fast native code editor"
# (1.0.0-rc.1 comes before 1.0.0: ~ says so to dpkg and rpm, and to pacman the letters alone.)
tilde=$(printf %s "$version" | tr - '~')
letters=$(printf %s "$version" | tr -d -)

# The tarball's files laid out as a package puts them, in $root.
stage() {
    kind=$1
    remove=$2
    root=$work/$kind-$cpu
    mkdir -p "$root/usr/lib/blit" "$root/usr/bin" "$root/usr/share/doc"
    tar -xzf "$tarball" -C "$root/usr/lib/blit" --strip-components=1 --no-same-owner
    find "$root/usr/lib/blit" -type d -empty -delete
    ln -s ../lib/blit/bin/blit "$root/usr/bin/blit"
    for d in applications icons metainfo doc/blit; do mv "$root/usr/lib/blit/share/$d" "$root/usr/share/$d"; done
    rmdir "$root/usr/lib/blit/share/doc"
    printf 'kind=%s\ncommand=blit\nremove=%s\n' "$kind" "$remove" >"$root/usr/lib/blit/share/blit/package"
}

deb() {
    case $cpu in x86_64) arch=amd64 ;; aarch64) arch=arm64 ;; esac
    stage deb "sudo apt remove blit"
    cat - "$root/usr/share/doc/blit/NOTICE" >"$root/usr/share/doc/blit/copyright" <<EOF
blit is under the GNU GPL, version 3 or later (/usr/share/common-licenses/GPL-3,
and LICENSE beside this file), with the attribution term below; the libraries
in it under the licenses in THIRD_PARTY_NOTICES.md.
Source: $url

EOF
    mkdir "$root/DEBIAN"
    cat >"$root/DEBIAN/control" <<EOF
Package: blit
Version: $tilde
Architecture: $arch
Maintainer: $maintainer
Installed-Size: $(du -sk "$root/usr" | cut -f1)
Depends: libc6 (>= 2.35), libvulkan1, libfontconfig1, libfreetype6, zlib1g
Recommends: mesa-vulkan-drivers | vulkan-icd, curl, libdecor-0-0, fonts-dejavu-core | fonts-liberation
Suggests: librsvg2-2, poppler-utils, git
Section: editors
Priority: optional
Homepage: $url
Description: $summary
 blit is a code editor drawn on the GPU, with what a project needs built in:
 language servers, a debugger, a terminal, git, builds and tests, and tools
 for embedded, FPGA and compiler work.
EOF
    (cd "$root" && find usr -type f -exec md5sum {} +) >"$root/DEBIAN/md5sums"
    # (xz: every dpkg reads it, zstd only the newer ones.)
    dpkg-deb -Zxz --root-owner-group --build "$root" "$out/blit-$version-linux-$cpu.deb"
}

rpm_package() {
    stage rpm "sudo dnf remove blit"
    # (Nothing in it is changed on its way in: no stripping, no debug package.
    # What it needs of the system is read out of the program itself, but for
    # the libraries it carries, which are not offered to others either.)
    cat >"$work/blit.spec" <<EOF
%global debug_package %{nil}
%global __os_install_post %{nil}
%global _build_id_links none
%global _binary_payload w19.zstdio
%global __provides_exclude_from ^/usr/lib/blit/.*\$
%global __requires_exclude ^lib(SDL3|png16|gif|turbojpeg|webp|webpdemux)\\\\.so
Name: blit
Version: $tilde
Release: 1
Summary: $summary
License: GPL-3.0-or-later
URL: $url
Recommends: mesa-vulkan-drivers
Recommends: /usr/bin/curl
Recommends: libdecor
Suggests: librsvg2
Suggests: poppler-utils
Suggests: git
%description
blit is a code editor drawn on the GPU, with what a project needs built in:
language servers, a debugger, a terminal, git, builds and tests, and tools
for embedded, FPGA and compiler work.
%install
cp -a "$root/." "%{buildroot}/"
%files
%defattr(-,root,root,-)
/usr/bin/blit
/usr/lib/blit
/usr/share/applications/blit.desktop
/usr/share/icons/hicolor/*/apps/blit.png
/usr/share/metainfo/io.github.esiegman.blit.metainfo.xml
%license /usr/share/doc/blit
EOF
    rpmbuild --quiet -bb --target "$cpu-linux" --define "_topdir $work/rpmbuild-$cpu" --define "_rpmdir $work/rpms" "$work/blit.spec"
    mv "$work/rpms/$cpu/"blit-*.rpm "$out/blit-$version-linux-$cpu.rpm"
}

sum_of() { sha256sum "$1" | cut -d' ' -f1; }

aur() {
    mkdir "$work/blit-bin"
    for f in PKGBUILD SRCINFO; do
        sed -e "s/@VERSION@/$version/g" -e "s/@PKGVER@/$letters/g" \
            -e "s/@SHA256_X86_64@/$(sum_of "$out/blit-$version-linux-x86_64.tar.gz")/" \
            -e "s/@SHA256_AARCH64@/$(sum_of "$out/blit-$version-linux-aarch64.tar.gz")/" "$here/aur/$f.in" >"$work/blit-bin/$f"
    done
    mv "$work/blit-bin/SRCINFO" "$work/blit-bin/.SRCINFO"
    tar -czf "$out/blit-$version-aur.tar.gz" --owner=0 --group=0 -C "$work" blit-bin
}

n=0
for cpu in x86_64 aarch64; do
    tarball=$out/blit-$version-linux-$cpu.tar.gz
    [ -f "$tarball" ] || continue
    n=$((n + 1))
    deb
    rpm_package
done
[ "$n" -gt 0 ] || { echo "no blit-$version-linux-CPU.tar.gz in $out: packaging/linux/build.sh $version makes it" >&2; exit 1; }
if [ "$n" = 2 ]; then aur; else echo "(One processor's tarball alone: no PKGBUILD, which names both.)"; fi
(cd "$out" && for f in "blit-$version"-linux-*.deb "blit-$version"-linux-*.rpm "blit-$version"-aur.tar.gz; do if [ -f "$f" ]; then sha256sum "$f" >"$f.sha256"; fi; done)
ls -l "$out"
