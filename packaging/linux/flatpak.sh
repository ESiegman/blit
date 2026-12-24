#!/bin/sh
# blit's Flatpak, made of the tarball build.sh left for this processor:
#
#   packaging/linux/flatpak.sh VERSION [FOLDER]     (FOLDER: out)
#
# Leaves FOLDER/blit-VERSION-linux-CPU.flatpak, one file that
# `flatpak install` takes (the runtime it needs comes from Flathub), and its
# SHA-256. Needs flatpak and flatpak-builder, and dl.flathub.org, where the
# runtime is fetched from (into Flatpak's folder of this user).
#
# flatpak/io.github.esiegman.blit.yml says what the sandbox lets through;
# share/blit/package says to blit that it is a Flatpak (src/core/package.hpp).
set -eu
version=${1:?usage: packaging/linux/flatpak.sh VERSION [FOLDER]}
out=$(cd "${2:-out}" && pwd)
here=$(cd "$(dirname "$0")" && pwd)
cpu=$(uname -m)
id=io.github.esiegman.blit
flathub=https://dl.flathub.org/repo/flathub.flatpakrepo
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

mkdir "$work/tree"
tar -xzf "$out/blit-$version-linux-$cpu.tar.gz" -C "$work/tree" --strip-components=1 --no-same-owner
find "$work/tree" -type d -empty -delete
printf 'kind=Flatpak\ncommand=flatpak run %s\nremove=flatpak uninstall %s\n' "$id" "$id" >"$work/tree/share/blit/package"
# (Its menu entry goes by its id there: the manifest's rename-desktop-file.)
sed -i "s|>blit.desktop</launchable>|>$id.desktop</launchable>|" "$work/tree/share/metainfo/$id.metainfo.xml"
cp "$here/flatpak/$id.yml" "$work/"

flatpak remote-add --user --if-not-exists flathub "$flathub"
cd "$work"
flatpak-builder --user --install-deps-from=flathub --disable-rofiles-fuse --state-dir="$work/state" --repo="$work/repo" "$work/build" "$id.yml"
flatpak build-bundle --runtime-repo="$flathub" "$work/repo" "$out/blit-$version-linux-$cpu.flatpak" "$id"
(cd "$out" && sha256sum "blit-$version-linux-$cpu.flatpak" >"blit-$version-linux-$cpu.flatpak.sha256")
ls -l "$out/blit-$version-linux-$cpu.flatpak"
