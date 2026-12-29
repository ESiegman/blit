#!/bin/sh
# blit's installer and uninstaller, for macOS (Apple silicon) and Linux
# (x86-64 and ARM64): the latest release from GitHub (or the one named), its SHA-256
# checked against the .sha256 published beside it and, where minisign (2.0
# or later) is installed, its signature against the release key below (the
# key every installed blit checks its updates with: key ID 0ACB72C84297816A),
# put where the person alone can write, so that blit can update itself in
# place later on.
#
#   curl -fsSL https://github.com/ESiegman/blit/releases/latest/download/install.sh | sh
#   curl -fsSL https://github.com/ESiegman/blit/releases/latest/download/install.sh | sh -s -- --uninstall
#   blit --uninstall          (the copy of this script inside an installed blit)
#
# What goes where:
#
#   macOS  blit.app in /Applications (or ~/Applications, if /Applications
#          cannot be written to), and the `blit` command linked to it.
#   Linux  the release's tarball unpacked as ~/.local/opt/blit (bin, lib and
#          share kept together), the `blit` command linked to it, and its
#          entry in the applications menu with its icon
#          (~/.local/share/applications, ~/.local/share/icons). With
#          --system (as root): /opt/blit, and /usr/local's bin and share.
#
# The `blit` command goes in /usr/local/bin if that can be written to, else
# ~/.local/bin. Each file put in place is listed in blit's data folder
# (${XDG_DATA_HOME:-~/.local/share}/blit/installed), which is what the
# uninstaller takes out and how blit knows that it may update itself.
#
# Options:
#   --version VERSION  that release (v1.0.0, or 1.0.0), not the latest
#   --dir DIR          macOS: the folder blit.app goes in; Linux: the folder
#                      of blit's own (its bin, lib and share), which each
#                      update replaces whole: a new or empty folder, or one
#                      blit is in already (never ~/opt or ~/.local itself:
#                      ~/opt/blit)
#   --bin DIR          where the `blit` command is linked
#   --no-menu          (Linux) no entry in the applications menu, no icon
#   --system           (Linux, as root) for everyone: /opt/blit, and
#                      /usr/local's bin and share (blit cannot update itself
#                      there; run this again for each new release)
#   --uninstall        take out what an install put in (blit.app or blit's
#                      folder, the command, the menu entry and its icons)
#   --purge            with --uninstall: blit's settings, data (grammars,
#                      local history, plugins), state (profiles, captures,
#                      wave views), caches and the secrets it kept in the
#                      keychain (Mac) or the Secret Service (Linux) too
#   --verify           refuse to install what cannot be checked against the
#                      release key (no minisign, or no signature)
#   -h, --help         this
#
# BLIT_RELEASE_JSON names the release's JSON, as GitHub's API gives it (a
# file:// URL for the tests); BLIT_REPO another repository to install from;
# BLIT_RELEASE_KEY another release key (minisign's base64 line);
# BLIT_APP_DIRS the folders, :-separated, an uninstall with no list looks
# in for blit.app (/Applications:~/Applications; the tests' own, so that
# they never touch the machine's).
set -eu

# The release key's public half (packaging/release-key.pub, minisign 2.0's
# SLH-DSA): each release's files are signed with it (FILE.minisig2).
release_key=${BLIT_RELEASE_KEY-U0xqgZdCyHLLCh0TdEbeJkJCmA2Jwowmv2dxJaYPSU7tGiaS3dD7eWX7}
release_key_id=0ACB72C84297816A

repo=${BLIT_REPO:-ESiegman/blit}
version=
dir=
bin=
menu=1
mode=install
purge=0
system=0
verify=0

say() { printf '%s\n' "$*"; }
warn() { printf 'blit: %s\n' "$*" >&2; }
die() {
    printf 'blit: %s\n' "$*" >&2
    exit 1
}

usage() { sed -n '/^# Options:/,/^#   -h/p' "$0" 2>/dev/null | sed 's/^# \{0,1\}//' || true; }

while [ $# -gt 0 ]; do
    case "$1" in
    --version) [ $# -ge 2 ] || die "--version needs a value"; version=$2; shift ;;
    --version=*) version=${1#*=} ;;
    --dir) [ $# -ge 2 ] || die "--dir needs a value"; dir=$2; shift ;;
    --dir=*) dir=${1#*=} ;;
    --bin) [ $# -ge 2 ] || die "--bin needs a value"; bin=$2; shift ;;
    --bin=*) bin=${1#*=} ;;
    --no-menu) menu=0 ;;
    --system) system=1 ;;
    --uninstall) mode=uninstall ;;
    --purge) purge=1 ;;
    --verify) verify=1 ;;
    -h | --help)
        say "usage: install.sh [--version VERSION] [--dir DIR] [--bin DIR] [--no-menu] [--system] [--verify]"
        say "       install.sh --uninstall [--purge]"
        usage
        exit 0
        ;;
    *) die "unknown option $1 (--help lists them)" ;;
    esac
    shift
done

[ -n "${HOME:-}" ] || die "HOME is not set"
os=$(uname -s)
arch=$(uname -m)

data_dir=${XDG_DATA_HOME:-$HOME/.local/share}/blit
config_dir=${XDG_CONFIG_HOME:-$HOME/.config}/blit
if [ "$os" = Darwin ]; then
    cache_dir=$HOME/Library/Caches/blit
    state_dir="$HOME/Library/Application Support/blit"
else
    cache_dir=${XDG_CACHE_HOME:-$HOME/.cache}/blit
    state_dir=${XDG_STATE_HOME:-$HOME/.local/state}/blit
fi
# (BLIT_STATE_DIR, as blit itself takes it: src/core/fsio.cpp's blit_state_dir.)
state_dir=${BLIT_STATE_DIR:-$state_dir}
manifest=$data_dir/installed
# (In each folder of blit's own on Linux, written by the installer and by
# blit's updater: what says that the folder may be replaced whole.)
marker=share/blit/installed-by-blit

# A path with ~ for the home folder, as it is shown.
shown() {
    # shellcheck disable=SC2088 # (the ~ is what is shown)
    case "$1" in
    "$HOME"/*) printf '~/%s' "${1#"$HOME"/}" ;;
    *) printf '%s' "$1" ;;
    esac
}

# The folder a path names, with its links followed (for comparing).
real_dir() { (cd "$1" 2>/dev/null && pwd -P); }

# Whether a folder is blit's own, to be replaced or taken out whole: one the
# installer or the updater put there (it has the marker), or, from before
# the marker, one named blit laid out as a release is. Never a folder that
# merely has blit in it, such as ~/.local or /usr/local.
ours() {
    d=$1
    case "$d" in
    *.app) [ "$(basename "$d")" = blit.app ] && [ -d "$d/Contents/MacOS" ] && return 0 ;;
    esac
    [ -d "$d" ] && [ ! -L "$d" ] || return 1
    [ -f "$d/$marker" ] && return 0
    [ "$(basename "$d")" = blit ] && [ -x "$d/bin/blit" ] && [ -f "$d/share/blit/install.sh" ]
}

# Whether a folder can be written to, or would be made where it can.
writable() {
    d=$1
    while [ ! -e "$d" ]; do d=$(dirname "$d"); done
    [ -d "$d" ] && [ -w "$d" ]
}

on_path() {
    case ":${PATH:-}:" in
    *":$1:"*) return 0 ;;
    esac
    return 1
}

default_bin() {
    if writable /usr/local/bin && [ -d /usr/local/bin ]; then
        say /usr/local/bin
    else
        say "$HOME/.local/bin"
    fi
}

# ---------------------------------------------------------------- uninstall

# A link taken out only if it is one, and to blit's own files.
unlink_ours() {
    l=$1
    want=$2
    [ -L "$l" ] || return 0
    to=$(readlink "$l")
    case "$to" in
    "$want" | "$want"/*)
        rm -f "$l"
        say "removed $(shown "$l")"
        ;;
    esac
}

remove_tree() {
    [ -e "$1" ] || [ -L "$1" ] || return 0
    rm -rf "$1"
    say "removed $(shown "$1")"
}

lsreg=/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister

# (Out of Launchpad, Spotlight and "Open With" as it goes.)
unregister_app() {
    if [ -x "$lsreg" ]; then "$lsreg" -u "$1" >/dev/null 2>&1 || true; fi
}

# The secrets blit kept (passphrases, tokens: src/editor/secret.cpp), all under the
# service "blit": the keychain's on a Mac, the Secret Service's on Linux.
purge_secrets() {
    if [ "$os" = Darwin ]; then
        command -v security >/dev/null 2>&1 || return 0
        n=0
        while [ "$n" -lt 200 ] && security delete-generic-password -s blit >/dev/null 2>&1; do n=$((n + 1)); done
        [ "$n" = 0 ] || say "removed $n secrets blit kept in the keychain"
    else
        command -v secret-tool >/dev/null 2>&1 || return 0
        if secret-tool search --all service blit 2>/dev/null | grep -q .; then
            secret-tool clear service blit 2>/dev/null && say "removed the secrets blit kept in the Secret Service"
        fi
    fi
}

uninstall() {
    found=0
    if [ -f "$manifest" ]; then
        found=1
        home_of=
        while IFS= read -r line; do
            case "$line" in
            app=* | prefix=*) home_of=${line#*=} ;;
            esac
        done <"$manifest"
        while IFS= read -r line; do
            v=${line#*=}
            case "$line" in
            link=*) if [ -n "$home_of" ]; then unlink_ours "$v" "$home_of"; fi ;;
            file=*) if [ -f "$v" ]; then rm -f "$v" && say "removed $(shown "$v")"; fi ;;
            esac
        done <"$manifest"
        if [ -n "$home_of" ]; then
            if ours "$home_of"; then
                case "$home_of" in *.app) unregister_app "$home_of" ;; esac
                remove_tree "$home_of"
            elif [ -e "$home_of" ]; then
                warn "$(shown "$home_of") is not a folder of blit's own (it has no $marker): it was left as it is; take blit's files out of it by hand"
            fi
        fi
        rm -f "$manifest"
    else
        # (No list: installed by hand from the Releases page, or before the
        # list was kept. blit where the installer would have put it.)
        if [ "$os" = Darwin ]; then
            app_dirs=${BLIT_APP_DIRS:-/Applications:$HOME/Applications}
            old_ifs=$IFS
            IFS=:
            for app_dir in $app_dirs; do
                IFS=$old_ifs
                app=$app_dir/blit.app
                [ -d "$app" ] || continue
                found=1
                for l in /usr/local/bin/blit "$HOME/.local/bin/blit"; do unlink_ours "$l" "$app"; done
                unregister_app "$app"
                remove_tree "$app"
            done
            IFS=$old_ifs
        else
            for p in "$HOME/.local/opt/blit" /opt/blit; do
                [ -x "$p/bin/blit" ] || continue
                ours "$p" || continue
                found=1
                for l in /usr/local/bin/blit "$HOME/.local/bin/blit"; do unlink_ours "$l" "$p"; done
                remove_tree "$p"
            done
            for share in "${XDG_DATA_HOME:-$HOME/.local/share}" /usr/local/share; do
                d=$share/applications/blit.desktop
                if [ -f "$d" ] && grep -q '/blit/bin/blit' "$d"; then
                    rm -f "$d" && say "removed $(shown "$d")"
                    for s in 256 512; do
                        i=$share/icons/hicolor/${s}x${s}/apps/blit.png
                        if [ -f "$i" ]; then rm -f "$i" && say "removed $(shown "$i")"; fi
                    done
                fi
            done
        fi
    fi
    # (The blit kept from before the last update, to go back to: it goes with it.)
    if [ "$found" = 1 ]; then remove_tree "$data_dir/previous"; fi
    if [ "$os" != Darwin ]; then
        for share in "${XDG_DATA_HOME:-$HOME/.local/share}" /usr/local/share; do
            if [ -w "$share/applications" ] && command -v update-desktop-database >/dev/null 2>&1; then
                update-desktop-database -q "$share/applications" 2>/dev/null || true
            fi
        done
    fi
    if [ "$purge" = 1 ]; then
        for d in "$config_dir" "$data_dir" "$state_dir" "$cache_dir"; do remove_tree "$d"; done
        purge_secrets
    fi
    # (A blit from a package, run as `blit --uninstall`: the package's own
    # file beside this script names what takes it out. packaging/linux/package.sh)
    package=
    if [ "$(basename "$0")" = install.sh ] && [ -f "$(dirname "$0")/package" ]; then package=$(dirname "$0")/package; fi
    if [ "$found" = 0 ] && [ -n "$package" ]; then
        [ "$purge" = 1 ] || say "Its settings, data and kept secrets stay: --purge takes them out."
    elif [ "$found" = 0 ]; then
        say "No blit installed by this installer was found."
    else
        say "blit is uninstalled."
        [ "$purge" = 1 ] || say "Its settings ($(shown "$config_dir")), data ($(shown "$data_dir")), state ($(shown "$state_dir")) and kept secrets stay: --purge takes them out too."
    fi
    if [ -n "$package" ]; then
        say "This blit came in a package ($(sed -n 's/^kind=//p' "$package")): $(sed -n 's/^remove=//p' "$package") takes it out."
    elif command -v pacman >/dev/null 2>&1; then
        for p in blit blit-bin; do
            if pacman -Qq "$p" >/dev/null 2>&1; then say "A blit from pacman is installed too: sudo pacman -R $p takes it out."; fi
        done
    fi
}

if [ "$mode" = uninstall ]; then
    uninstall
    exit 0
fi

# ---------------------------------------------------------------- install

case "$os/$arch" in
Darwin/arm64) kind=mac ;;
Darwin/*) die "blit's releases are for Apple silicon Macs; on this one, build it from its sources (https://github.com/$repo#get-it)" ;;
Linux/x86_64 | Linux/amd64) kind=linux cpu=x86_64 ;;
Linux/aarch64 | Linux/arm64) kind=linux cpu=aarch64 ;;
Linux/*) die "blit's Linux releases are for x86-64 and ARM64; on $arch, build it from its sources (https://github.com/$repo#get-it)" ;;
*) die "blit's releases are for macOS and Linux, not $os" ;;
esac

command -v curl >/dev/null 2>&1 || die "curl is needed to fetch blit"
if command -v sha256sum >/dev/null 2>&1; then
    sha() { sha256sum "$1" | cut -d' ' -f1; }
elif command -v shasum >/dev/null 2>&1; then
    sha() { shasum -a 256 "$1" | cut -d' ' -f1; }
else
    die "sha256sum (or shasum) is needed to check what is fetched"
fi
if [ "$kind" = linux ] && ! command -v tar >/dev/null 2>&1; then die "tar is needed to unpack blit"; fi

work=$(mktemp -d "${TMPDIR:-/tmp}/blit-install.XXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' INT TERM

fetch() { curl -fsSL --proto '=https,file' --retry 2 -o "$2" "$1"; }

# The release: its tag, and each file's address.
if [ -n "${BLIT_RELEASE_JSON:-}" ]; then
    json_url=$BLIT_RELEASE_JSON
elif [ -n "$version" ]; then
    json_url=https://api.github.com/repos/$repo/releases/tags/v${version#v}
else
    json_url=https://api.github.com/repos/$repo/releases/latest
fi
fetch "$json_url" "$work/release.json" || die "could not ask GitHub for the release ($json_url)"
# (Each "key": "value" on a line of its own, however the JSON was laid out.)
# shellcheck disable=SC2020
tr ',{}' '\n\n\n' <"$work/release.json" >"$work/release.txt"
tag=$(sed -n 's/^[[:space:]]*"tag_name"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' "$work/release.txt" | head -1)
[ -n "$tag" ] || die "the release's answer had no tag_name ($json_url)"
v=${tag#v}
case "$kind" in
mac) asset=blit-$v-macos-arm64.zip ;;
linux) asset=blit-$v-linux-$cpu.tar.gz ;;
esac
url_of() { sed -n 's/^[[:space:]]*"browser_download_url"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' "$work/release.txt" | grep "/$1\$" | head -1; }
url=$(url_of "$asset")
sum_url=$(url_of "$asset.sha256")
[ -n "$url" ] && [ -n "$sum_url" ] || die "blit $v has no $asset (and its .sha256) to install"

say "Fetching blit $v ($asset)..."
fetch "$url" "$work/$asset" || die "could not fetch $url"
fetch "$sum_url" "$work/$asset.sha256" || die "could not fetch $sum_url"
want=$(tr -s ' \t' '  ' <"$work/$asset.sha256" | cut -d' ' -f1 | tr 'A-F' 'a-f' | head -1)
got=$(sha "$work/$asset")
[ -n "$want" ] && [ "$got" = "$want" ] || die "$asset came with the wrong SHA-256 (it is $got, the release says $want): nothing installed"

# The signature, against the release key: what the SHA-256 beside it cannot
# say (anyone who could change the release could change both). minisign
# checks it; without minisign 2.0 or later it is said that it was not.
signed=0
sig_url=$(url_of "$asset.minisig2")
[ -n "$sig_url" ] || sig_url=$(url_of "$asset.minisig")
mini_major=0
if command -v minisign >/dev/null 2>&1; then
    mini_major=$(minisign -v 2>/dev/null | sed -n 's/^minisign \([0-9]*\).*/\1/p' | head -1)
    mini_major=${mini_major:-0}
fi
if [ -z "$release_key" ]; then
    say "(No release key: checked by its SHA-256 alone.)"
elif [ -z "$sig_url" ]; then
    [ "$verify" = 0 ] || die "blit $v is not signed (no $asset.minisig2 in the release): nothing installed (--verify)"
    warn "blit $v is not signed (no $asset.minisig2 in the release): checked by its SHA-256 alone"
elif [ "$mini_major" -lt 2 ]; then
    [ "$verify" = 0 ] || die "minisign 2.0 or later is needed to check the signature (--verify): nothing installed"
    say "Signature not checked: install minisign (2.0 or later) to check releases against blit's key, $release_key_id."
else
    sig=$work/$asset.sig
    fetch "$sig_url" "$sig" || die "could not fetch $sig_url"
    # (-Q: the trusted comment alone, which names the file it was made for.)
    if ! said=$(minisign -Q -V -P "$release_key" -m "$work/$asset" -x "$sig" 2>&1); then
        die "$asset's signature is not good ($(printf '%s' "$said" | head -1)): nothing installed"
    fi
    case "$said" in
    *"file:$asset"*) ;;
    *) die "$asset's signature is for another file ($said): nothing installed" ;;
    esac
    signed=1
    say "Signature good: signed with blit's release key, $release_key_id."
fi

if [ -z "$bin" ]; then
    if [ "$system" = 1 ]; then bin=/usr/local/bin; else bin=$(default_bin); fi
fi
list=$work/installed
: >"$list"

# What was there put back if the new one cannot go in: NEW becomes DEST.
swap_in() {
    new=$1
    dest=$2
    old=$dest.blit-old
    rm -rf "$old"
    if [ -e "$dest" ]; then mv "$dest" "$old"; fi
    if ! mv "$new" "$dest"; then
        if [ -e "$old" ]; then mv "$old" "$dest"; fi
        rm -rf "$new"
        die "could not put blit in $(shown "$dest")"
    fi
    rm -rf "$old"
}

link_command() {
    target=$1
    mkdir -p "$bin" || die "could not make $(shown "$bin")"
    l=$bin/blit
    if [ -e "$l" ] && [ ! -L "$l" ]; then
        warn "there is a file at $(shown "$l") already: it was left as it is, and no blit command was made"
        return 0
    fi
    rm -f "$l"
    ln -s "$target" "$l" || die "could not link $(shown "$l")"
    say "link=$l" >>"$list"
}

if [ "$kind" = mac ]; then
    if [ -z "$dir" ]; then
        if writable /Applications; then dir=/Applications; else dir=$HOME/Applications; fi
    fi
    mkdir -p "$dir" || die "could not make $(shown "$dir")"
    writable "$dir" || die "$(shown "$dir") cannot be written to (--dir names another folder)"
    command -v ditto >/dev/null 2>&1 || die "ditto is needed to unpack blit.app"
    # (Unpacked apart, and brought here under a name that is no app's:
    # Spotlight lists any folder here named .app, a hidden one too, as a
    # second blit.)
    fresh=$dir/.blit-install
    rm -rf "$fresh"
    mkdir "$work/new"
    ditto -x -k "$work/$asset" "$work/new" || die "could not unpack $asset"
    [ -d "$work/new/blit.app" ] || die "$asset had no blit.app in it"
    # (Fetched by curl it has no quarantine, but a copy that came another
    # way might: taken off only once its signature was checked, so that
    # Gatekeeper still asks of one that could not be.)
    if [ "$signed" = 1 ]; then xattr -dr com.apple.quarantine "$work/new/blit.app" 2>/dev/null || true; fi
    app=$(real_dir "$dir")/blit.app
    mv "$work/new/blit.app" "$work/new/blit"
    if ! mv "$work/new/blit" "$fresh"; then
        rm -rf "$fresh"
        die "could not put blit in $(shown "$dir")"
    fi
    swap_in "$fresh" "$app"
    say "app=$app" >>"$list"
    prog=$app/Contents/MacOS/blit
    link_command "$prog"
    # (In Launchpad, Spotlight and "Open With" now, not at the first start.)
    if [ -x "$lsreg" ]; then "$lsreg" -f "$app" >/dev/null 2>&1 || true; fi
    where=$app
else
    if [ -z "$dir" ]; then
        if [ "$system" = 1 ]; then dir=/opt/blit; else dir=$HOME/.local/opt/blit; fi
    fi
    parent=$(dirname "$dir")
    mkdir -p "$parent" || die "could not make $(shown "$parent")"
    writable "$parent" || die "$(shown "$parent") cannot be written to (--dir names another folder)"
    dir=$(real_dir "$parent")/$(basename "$dir")
    # (What is in DIR goes at each update and at --uninstall: so only a
    # folder of blit's own, never ~/opt or ~/.local with others' files.)
    if [ -e "$dir" ] && [ ! -d "$dir" ]; then die "$(shown "$dir") is a file, not a folder: nothing installed (--dir names a folder of blit's own)"; fi
    if [ -d "$dir" ] && [ -n "$(ls -A "$dir" 2>/dev/null)" ] && ! ours "$dir"; then
        die "$(shown "$dir") has other things in it, and blit's folder is replaced whole at each update: nothing installed. --dir names a folder of blit's own, such as --dir $(shown "$dir")/blit"
    fi
    fresh=$dir.blit-new
    rm -rf "$fresh"
    mkdir "$fresh"
    tar -xzf "$work/$asset" -C "$fresh" || die "could not unpack $asset"
    top=
    for t in "$fresh"/blit-*; do if [ -x "$t/bin/blit" ]; then top=$t; fi; done
    [ -n "$top" ] || { rm -rf "$fresh"; die "$asset had no bin/blit in it"; }
    mkdir -p "$top/share/blit"
    printf '%s\n' "This folder is blit's own: its installer and its updates replace it whole, and blit --uninstall takes it out. Keep nothing else in it." >"$top/$marker"
    swap_in "$top" "$dir"
    rm -rf "$fresh"
    say "prefix=$dir" >>"$list"
    prog=$dir/bin/blit
    link_command "$prog"
    if [ "$menu" = 1 ]; then
        if [ "$system" = 1 ]; then share=/usr/local/share; else share=${XDG_DATA_HOME:-$HOME/.local/share}; fi
        if [ -f "$dir/share/applications/blit.desktop" ]; then
            mkdir -p "$share/applications"
            case "$prog" in
            *[[:space:]]*) exec_line="\"$prog\"" ;;
            *) exec_line=$prog ;;
            esac
            sed "s|^Exec=blit|Exec=$exec_line|" "$dir/share/applications/blit.desktop" >"$share/applications/blit.desktop"
            say "file=$share/applications/blit.desktop" >>"$list"
        fi
        for s in 256 512; do
            i=$dir/share/icons/hicolor/${s}x${s}/apps/blit.png
            [ -f "$i" ] || continue
            mkdir -p "$share/icons/hicolor/${s}x${s}/apps"
            cp "$i" "$share/icons/hicolor/${s}x${s}/apps/blit.png"
            say "file=$share/icons/hicolor/${s}x${s}/apps/blit.png" >>"$list"
        done
        if command -v update-desktop-database >/dev/null 2>&1; then update-desktop-database -q "$share/applications" 2>/dev/null || true; fi
        if command -v gtk-update-icon-cache >/dev/null 2>&1; then gtk-update-icon-cache -q -t "$share/icons/hicolor" 2>/dev/null || true; fi
    fi
    where=$dir
fi

mkdir -p "$data_dir"
mv "$list" "$manifest"

say "blit $v is installed in $(shown "$where")."
if [ -L "$bin/blit" ]; then
    if on_path "$bin"; then
        say "Run it with: blit"
    else
        say "$(shown "$bin") is not on your PATH; add it (in ~/.zshrc, ~/.bashrc or the like):"
        say "  export PATH=\"$bin:\$PATH\""
    fi
    first=$(command -v blit 2>/dev/null || true)
    if [ -n "$first" ] && [ "$first" != "$bin/blit" ] && on_path "$bin"; then
        say "(Another blit comes first on the PATH: $first)"
    fi
fi

# What Linux has to have that blit does not carry.
if [ "$kind" = linux ]; then
    missing=
    if command -v ldd >/dev/null 2>&1; then
        missing=$(ldd "$prog" 2>/dev/null | sed -n 's/^[[:space:]]*\([^ ]*\) => not found.*/\1/p' | tr '\n' ' ')
    fi
    icd=0
    for d in /usr/share/vulkan/icd.d /etc/vulkan/icd.d /usr/local/share/vulkan/icd.d; do
        if ls "$d"/*.json >/dev/null 2>&1; then icd=1; fi
    done
    if [ -n "$missing" ] || [ "$icd" = 0 ]; then
        if [ -n "$missing" ]; then warn "these libraries are not installed: $missing"; fi
        if [ "$icd" = 0 ]; then warn "no Vulkan driver was found (blit draws with Vulkan)"; fi
        if command -v pacman >/dev/null 2>&1; then
            warn "on Arch: sudo pacman -S --needed vulkan-icd-loader fontconfig freetype2, and vulkan-radeon, vulkan-intel or nvidia-utils for the GPU"
        elif command -v apt-get >/dev/null 2>&1; then
            warn "on Debian or Ubuntu: sudo apt install libvulkan1 mesa-vulkan-drivers libfontconfig1 libfreetype6"
        elif command -v dnf >/dev/null 2>&1; then
            warn "on Fedora: sudo dnf install vulkan-loader mesa-vulkan-drivers fontconfig freetype"
        fi
    fi
fi
# Syntax colours: the release's own grammars, carried beside the program;
# an older release without them builds each with a C compiler.
if [ "$kind" = linux ]; then carried=$where/share/blit/parsers; else carried=$where/Contents/Resources/parsers; fi
if ! ls "$carried"/*.so >/dev/null 2>&1; then
    if command -v cc >/dev/null 2>&1; then
        say "Syntax colours: blit --install-grammar all fetches and builds the grammars (or each file's, when blit offers it)."
    else
        say "Syntax colours: blit builds its grammars with a C compiler, and there is none here (cc): install one (Xcode's command line tools, gcc or clang), then run blit --install-grammar all."
    fi
fi
say "blit updates itself from GitHub's releases (blit.opt.updates.auto = false in ~/.config/blit/init.lua to be asked first)."
say "To uninstall: blit --uninstall (--purge takes its settings and data too)."
