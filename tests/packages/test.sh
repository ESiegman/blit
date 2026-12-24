#!/bin/sh
# blit's packages (packaging/linux) on a clean system, the one this runs on:
# installed with what that system installs packages with, started, and taken
# out again with nothing left.
#
#   tests/packages/test.sh FOLDER            the .deb, .rpm or PKGBUILD, by the system
#   tests/packages/test.sh FOLDER flatpak    the Flatpak
#
# FOLDER has the release's files. It changes the system it runs on, as root,
# so only in a container or on a CI machine:
#
#   docker run --rm -v "$PWD:/src:ro" -w /src debian:12 tests/packages/test.sh out
#
# Only a Vulkan driver is put there first, and only on Arch, where pacman
# leaves the choice of one to the user: whatever else blit needs, its package
# has to bring.
set -eu
files=$(cd "${1:?usage: tests/packages/test.sh FOLDER [flatpak]}" && pwd)
if [ "${GITHUB_ACTIONS:-}" != true ] && [ ! -e /.dockerenv ] && [ ! -e /run/.containerenv ]; then
    echo "tests/packages/test.sh installs and removes packages: run it in a container (its first lines say how)" >&2
    exit 1
fi
if [ "${2:-}" = flatpak ]; then kind=Flatpak
elif command -v apt-get >/dev/null 2>&1; then kind=deb
elif command -v pacman >/dev/null 2>&1; then kind=AUR
elif command -v dnf >/dev/null 2>&1; then kind=rpm
else echo "no package manager here that blit has a package for" >&2; exit 1; fi
cpu=$(uname -m)
id=io.github.esiegman.blit
fails=0
checks=0
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

check() {
    checks=$((checks + 1))
    if [ "$2" = "$3" ]; then
        printf 'ok    %s\n' "$1"
    else
        printf 'FAIL  %s\n      got:  %s\n      want: %s\n' "$1" "$2" "$3"
        fails=$((fails + 1))
    fi
}
the() {  # (the one file of the release of that name)
    for f in "$files"/$1; do [ -f "$f" ] && { echo "$f"; return; }; done
    echo "no $1 in $files" >&2
    exit 1
}

# What was put in place, and what of it is still there.
places() { find /usr/bin/blit /usr/lib/blit /usr/share/applications/blit.desktop /usr/share/doc/blit /usr/share/licenses/blit* \
    /usr/share/metainfo/$id.metainfo.xml /usr/share/icons/hicolor/*/apps/blit.png -maxdepth 0 2>/dev/null | wc -l | tr -d ' '; }

case $kind in
deb)
    export DEBIAN_FRONTEND=noninteractive
    file=$(the "blit-*-linux-$cpu.deb")
    apt-get update -q
    cp "$file" "$work/blit.deb" && chmod 755 "$work"  # (apt reads it as its own user)
    apt-get install -y -q "$work/blit.deb"
    remove="sudo apt remove blit"
    ;;
rpm)
    file=$(the "blit-*-linux-$cpu.rpm")
    # (With what it recommends, a driver to draw with among it, as on a desktop:
    # a container image may have that turned off.)
    dnf install -y -q --setopt=install_weak_deps=True "$file"
    remove="sudo dnf remove blit"
    ;;
AUR)
    file=$(the "blit-*-aur.tar.gz")
    # (pacman's own sandbox wants more than a container gives it.)
    grep -q '^DisableSandbox' /etc/pacman.conf || sed -i 's/^\[options\]/[options]\nDisableSandbox/' /etc/pacman.conf
    pacman -Syu --noconfirm --needed base-devel vulkan-swrast ttf-dejavu >"$work/log" 2>&1 || { tail -40 "$work/log"; exit 1; }
    tar -xzf "$file" -C "$work"
    # (--nodeps: what it depends on is pacman -U's to bring, below. The
    # release's tarball beside the PKGBUILD: not published yet, and
    # makepkg takes it for fetched, checking its SHA-256.)
    cp "$files"/blit-*-linux-"$cpu".tar.gz "$work/blit-bin/"
    useradd -m builder
    chmod 755 "$work" && chown -R builder "$work/blit-bin"
    (cd "$work/blit-bin" && runuser -u builder -- makepkg --printsrcinfo >"$work/srcinfo" && runuser -u builder -- env PKGEXT=.pkg.tar makepkg --nodeps)
    check "the .SRCINFO: makepkg's own" "$(diff "$work/srcinfo" "$work/blit-bin/.SRCINFO" | head -5)" ""
    pacman -U --noconfirm "$work"/blit-bin/blit-bin-*.pkg.tar
    remove="sudo pacman -R blit-bin"
    ;;
Flatpak)
    file=$(the "blit-*-linux-$cpu.flatpak")
    flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
    flatpak install --user -y --noninteractive "$file"
    remove="flatpak uninstall $id"
    ;;
esac

# Installed.
if [ $kind = Flatpak ]; then
    blit() { flatpak run "$id" "$@"; }
    inside() { flatpak run --command="$1" "$id" "$2"; }
    exported=$HOME/.local/share/flatpak/exports/share
    check "installed: in the menu" "$([ -e "$exported/applications/$id.desktop" ] && echo yes)" yes
    check "installed: its icon" "$([ -e "$exported/icons/hicolor/256x256/apps/$id.png" ] && echo yes)" yes
    prog=/app/bin/blit
    parsers=/app/share/blit/parsers
    # shellcheck disable=SC2016 # (expanded inside the sandbox)
    check "inside: a compiler, CMake, a debugger, Python and git" "$(flatpak run --command=sh "$id" -c 'for p in cc cmake gdb python3 git; do command -v $p; done' | wc -l | tr -d ' ')" 5
else
    inside() { "$1" "$2"; }
    # (Fedora's /usr/sbin is a link to /usr/bin, and may come first on the PATH.)
    check "installed: the command" "$(command -v blit | sed s/sbin/bin/)" /usr/bin/blit
    check "installed: in the menu" "$([ -f /usr/share/applications/blit.desktop ] && echo yes)" yes
    check "installed: its icon" "$([ -f /usr/share/icons/hicolor/256x256/apps/blit.png ] && echo yes)" yes
    prog=/usr/lib/blit/bin/blit
    parsers=/usr/lib/blit/share/blit/parsers
fi
inside ldd "$prog" >"$work/ldd"
check "installed: every library there" "$(grep 'not found' "$work/ldd" || true)" ""

# Started: its version and which package it is, the window's side (Vulkan,
# the fonts) with no display, and the grammars it carries.
version=$(blit --version | head -1)
echo "$version"
case $version in *"$kind package") r=yes ;; *) r=no ;; esac
check "started: knows its package" "$r" yes
if [ $kind = rpm ] && ! dnf -q list mesa-vulkan-drivers >/dev/null 2>&1; then
    # (RHEL 9 and its rebuilds have no such package for ARM64, so nothing to
    # draw with in a container: there blit says what is missing.)
    echo "no mesa-vulkan-drivers for this system"
    blit --info >"$work/info" 2>&1 || true
    check "started: --info, no driver to be had, said" "$(grep -c "^blit: no Vulkan .*install Mesa's lavapipe" "$work/info")" 1
else
    blit --info >"$work/info" 2>&1 || { cat "$work/info"; fails=$((fails + 1)); }
    check "started: --info, a font found" "$(grep -c '^font ' "$work/info")" 1
fi
check "started: its grammars" "$(inside ls "$parsers" | grep -c '^cpp.so$')" 1
blit --grammars | head -3

# `blit --uninstall`: the package manager's to do, and said how.
blit --uninstall >"$work/out" 2>&1 || true
check "--uninstall: says how" "$(grep -c "$remove takes it out" "$work/out")" 1
check "--uninstall: still there" "$(blit --version | head -1)" "$version"
check "--go-back: the package manager's" "$(blit --go-back 2>&1 | grep -c "your package manager's to put back" || true)" 1

# Taken out: nothing of it left.
case $kind in
deb) apt-get remove -y -q blit ;;
rpm) dnf remove -y -q blit ;;
AUR) pacman -R --noconfirm blit-bin ;;
Flatpak) flatpak uninstall --user -y --noninteractive "$id" ;;
esac
if [ $kind = Flatpak ]; then
    check "removed: not listed" "$(flatpak list --user --app --columns=application | grep -c "$id" || true)" 0
    check "removed: not in the menu" "$([ -e "$exported/applications/$id.desktop" ] && echo there)" ""
else
    check "removed: nothing left" "$(places)" 0
fi

echo "$checks checks, $fails failed ($kind, $cpu)"
[ "$fails" = 0 ]
