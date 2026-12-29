#!/bin/sh
# packaging/install.sh against a release made here: its JSON as GitHub's API
# gives it, and its files beside it, all file:// URLs; the home folder the
# test's own. Installed, updated, refused with the wrong SHA-256, and
# uninstalled (with --purge too), on this machine's kind (macOS: blit.app;
# Linux: the tarball). By default the files are stand-ins; given a real
# release's file (BLIT_ASSET=path, with its .sha256 beside it) that is what
# is installed, and the installed blit is started.
#
#   tests/installer/test.sh [shell]     (sh by default: dash, bash, zsh...)
set -eu
shell=${1:-sh}
here=$(cd "$(dirname "$0")" && pwd)
script=$(cd "$here/../.." && pwd)/packaging/install.sh
# (It installs blit and removes it, for the user it runs as: in a home of its
# own, and even so not in a person's account. tests/testhome.py.)
here=$(cd "$(dirname "$0")" && pwd)
if [ -z "${BLIT_TEST_ROOT:-}" ] && [ "${GITHUB_ACTIONS:-}" != true ] && [ "${BLIT_TEST_AS_ME:-}" != 1 ] && [ ! -e /.dockerenv ] && [ ! -e /run/.containerenv ]; then
    echo "tests/installer/test.sh runs as the runner's account: tests/isolated.py run tests/testhome.py tests/installer/test.sh" >&2
    exit 1
fi
t=$(mktemp -d "${TMPDIR:-/tmp}/blit-installer-test.XXXXXX")
t=$(cd "$t" && pwd -P)  # (as the installer lists it: macOS's /var is /private/var)
trap 'rm -rf "$t"' EXIT
fails=0
checks=0

check() {
    checks=$((checks + 1))
    if [ "$2" = "$3" ]; then
        printf 'ok    %s\n' "$1"
    else
        printf 'FAIL  %s\n      got:  %s\n      want: %s\n' "$1" "$2" "$3"
        fails=$((fails + 1))
    fi
}
yes_no() { if eval "$1"; then echo yes; else echo no; fi; }

os=$(uname -s)
case "$(uname -m)" in aarch64 | arm64) cpu=aarch64 ;; *) cpu=x86_64 ;; esac
export HOME="$t/home"
unset XDG_DATA_HOME XDG_CONFIG_HOME XDG_CACHE_HOME
mkdir -p "$HOME"
PATH="$HOME/.local/bin:$PATH"
export PATH

sum() {
    if command -v sha256sum >/dev/null 2>&1; then sha256sum "$1" | cut -d' ' -f1; else shasum -a 256 "$1" | cut -d' ' -f1; fi
}

# A release of version $1, of stand-ins (or BLIT_ASSET's file, renamed).
release() {
    v=$1
    rel=$t/rel
    rm -rf "$rel"
    mkdir -p "$rel/stage"
    if [ "$os" = Darwin ]; then
        asset=blit-$v-macos-arm64.zip
        if [ -n "${BLIT_ASSET:-}" ]; then
            cp "$BLIT_ASSET" "$rel/$asset"
        else
            a=$rel/stage/blit.app/Contents
            mkdir -p "$a/MacOS" "$a/Resources"
            printf '#!/bin/sh\necho "blit %s"\n' "$v" >"$a/MacOS/blit"
            chmod 755 "$a/MacOS/blit"
            cp "$script" "$a/Resources/install.sh"
            (cd "$rel/stage" && ditto -c -k --keepParent blit.app "$rel/$asset")
        fi
    else
        asset=blit-$v-linux-$cpu.tar.gz
        if [ -n "${BLIT_ASSET:-}" ]; then
            cp "$BLIT_ASSET" "$rel/$asset"
        else
            d=$rel/stage/blit-$v-linux-$cpu
            mkdir -p "$d/bin" "$d/lib" "$d/share/applications" "$d/share/blit" "$d/share/icons/hicolor/256x256/apps" "$d/share/icons/hicolor/512x512/apps"
            printf '#!/bin/sh\necho "blit %s"\n' "$v" >"$d/bin/blit"
            chmod 755 "$d/bin/blit"
            cp "$here/../../res/blit.desktop" "$d/share/applications/blit.desktop"
            echo png >"$d/share/icons/hicolor/256x256/apps/blit.png"
            echo png >"$d/share/icons/hicolor/512x512/apps/blit.png"
            cp "$script" "$d/share/blit/install.sh"
            tar -czf "$rel/$asset" -C "$rel/stage" "blit-$v-linux-$cpu"
        fi
    fi
    printf '%s  %s\n' "$(sum "$rel/$asset")" "$asset" >"$rel/$asset.sha256"
    u=file://$rel
    # (Signed with the test's own key, when SIGN_KEY names one.)
    sig_json=
    if [ -n "${SIGN_KEY:-}" ]; then
        minisign -S -s "$SIGN_KEY" -m "$rel/$asset" -x "$rel/$asset.minisig2" >/dev/null
        sig_json=$(printf ',\n    {\n      "name": "%s.minisig2",\n      "browser_download_url": "%s/%s.minisig2"\n    }' "$asset" "$u" "$asset")
    fi
    # (Laid out as GitHub lays it out, and the second release all on one line.)
    cat >"$rel/latest.json" <<EOF
{
  "url": "https://api.github.com/repos/ESiegman/blit/releases/1",
  "tag_name": "v$v",
  "name": "blit $v",
  "body": "notes, with \"quotes\", commas, and a {brace}",
  "assets": [
    {
      "name": "$asset",
      "browser_download_url": "$u/$asset"
    },
    {
      "name": "$asset.sha256",
      "browser_download_url": "$u/$asset.sha256"
    }$sig_json
  ]
}
EOF
    if [ "$v" = 9.0.1 ]; then tr -d '\n' <"$rel/latest.json" >"$rel/x" && mv "$rel/x" "$rel/latest.json"; fi
    BLIT_RELEASE_JSON=file://$rel/latest.json
    export BLIT_RELEASE_JSON
}

install() { "$shell" "$script" --bin "$HOME/.local/bin" "$@" >"$t/out" 2>&1; }

if [ "$os" = Darwin ]; then
    home_of=$HOME/Applications/blit.app
    prog=$home_of/Contents/MacOS/blit
    extra="--dir $HOME/Applications"
    # (Only the test's own: never the machine's /Applications/blit.app.)
    BLIT_APP_DIRS=$HOME/Applications
    export BLIT_APP_DIRS
else
    home_of=$HOME/.local/opt/blit
    prog=$home_of/bin/blit
    extra=
fi

# Installed.
release 9.0.0
# shellcheck disable=SC2086
install $extra || { cat "$t/out"; exit 1; }
check "installed: blit there" "$(yes_no "[ -x '$prog' ]")" yes
check "installed: the command linked to it" "$(readlink "$HOME/.local/bin/blit")" "$prog"
check "installed: said" "$(grep -c 'blit 9.0.0 is installed' "$t/out")" 1
check "installed: not signed, said" "$(grep -c 'is not signed' "$t/out")" 1
check "installed: listed" "$(grep -c "^link=$HOME/.local/bin/blit\$" "$HOME/.local/share/blit/installed")" 1
if [ -z "${BLIT_ASSET:-}" ]; then
    check "installed: it runs" "$(blit)" "blit 9.0.0"
else
    "$prog" --help | head -1
    check "installed: it runs" "$("$prog" --help | head -1 | cut -c1-11)" "usage: blit"
fi
if [ "$os" != Darwin ]; then
    desk=$HOME/.local/share/applications/blit.desktop
    check "the menu entry: there" "$(yes_no "[ -f '$desk' ]")" yes
    check "the menu entry: runs it" "$(grep '^Exec=' "$desk")" "Exec=$prog %F"
    check "the icon: there" "$(yes_no "[ -f '$HOME/.local/share/icons/hicolor/256x256/apps/blit.png' ]")" yes
    check "the updater's prefix: listed" "$(grep '^prefix=' "$HOME/.local/share/blit/installed")" "prefix=$home_of"
    check "the uninstaller: inside it" "$(yes_no "[ -f '$home_of/share/blit/install.sh' ]")" yes
else
    check "the updater's app: listed" "$(grep '^app=' "$HOME/.local/share/blit/installed")" "app=$home_of"
    check "the uninstaller: inside it" "$(yes_no "[ -f '$home_of/Contents/Resources/install.sh' ]")" yes
fi

# A newer one over it (the JSON on one line), nothing left beside it; on a
# Mac, with no other folder named .app beside it at any step (mv and ditto look).
release 9.0.1
path=$PATH
if [ "$os" = Darwin ]; then
    mkdir -p "$t/look"
    for p in mv ditto; do
        cat >"$t/look/$p" <<EOF
#!/bin/sh
$(command -v $p) "\$@" || exit 1
for f in "$HOME/Applications"/.[!.]*.app "$HOME/Applications"/.[!.]*/*.app; do [ ! -e "\$f" ] || echo "\$f" >>"$t/seen"; done
EOF
        chmod 755 "$t/look/$p"
    done
    PATH=$t/look:$PATH
fi
# shellcheck disable=SC2086
install $extra || { cat "$t/out"; exit 1; }
PATH=$path
check "updated: never a second app beside it" "$(cat "$t/seen" 2>/dev/null)" ""
[ -n "${BLIT_ASSET:-}" ] || check "updated: the new one runs" "$(blit)" "blit 9.0.1"
# shellcheck disable=SC2012
check "updated: nothing left beside it" "$(ls -A "$(dirname "$home_of")" | tr '\n' ' ')" "$(basename "$home_of") "

# The wrong SHA-256: refused, what was there kept.
release 9.0.2
echo "0000000000000000000000000000000000000000000000000000000000000000  x" >"$t/rel/$asset.sha256"
# shellcheck disable=SC2086
if install $extra; then r=0; else r=$?; fi
check "the wrong SHA-256: refused" "$r" 1
check "the wrong SHA-256: said" "$(grep -c 'came with the wrong SHA-256' "$t/out")" 1
[ -n "${BLIT_ASSET:-}" ] || check "the wrong SHA-256: the old one kept" "$(blit)" "blit 9.0.1"

# A file at the command's place: kept, and said.
mkdir -p "$t/bin2"
echo mine >"$t/bin2/blit"
release 9.0.3
# shellcheck disable=SC2086
"$shell" "$script" $extra --bin "$t/bin2" >"$t/out" 2>&1
check "a file where the command goes: kept" "$(cat "$t/bin2/blit")" mine
check "a file where the command goes: said" "$(grep -c 'left as it is' "$t/out")" 1
# shellcheck disable=SC2086
install $extra

# Uninstalled: all of it, the settings kept; a link not to blit kept.
mkdir -p "$HOME/.config/blit"
echo "-- mine" >"$HOME/.config/blit/init.lua"
mkdir -p "$HOME/.local/share/blit/previous/copy"
"$shell" "$script" --uninstall >"$t/out" 2>&1
check "uninstalled: the kept one from before gone" "$(yes_no "[ -e '$HOME/.local/share/blit/previous' ]")" no
check "uninstalled: blit gone" "$(yes_no "[ -e '$home_of' ]")" no
check "uninstalled: the command gone" "$(yes_no "[ -e '$HOME/.local/bin/blit' ] || [ -L '$HOME/.local/bin/blit' ]")" no
check "uninstalled: the list gone" "$(yes_no "[ -e '$HOME/.local/share/blit/installed' ]")" no
check "uninstalled: the settings kept" "$(cat "$HOME/.config/blit/init.lua")" "-- mine"
check "uninstalled: said" "$(grep -c 'blit is uninstalled' "$t/out")" 1
if [ "$os" != Darwin ]; then
    check "uninstalled: the menu entry gone" "$(yes_no "[ -e '$HOME/.local/share/applications/blit.desktop' ]")" no
    check "uninstalled: the icon gone" "$(yes_no "[ -e '$HOME/.local/share/icons/hicolor/256x256/apps/blit.png' ]")" no
fi
"$shell" "$script" --uninstall >"$t/out" 2>&1
check "uninstalled twice: nothing there" "$(grep -c 'No blit installed' "$t/out")" 1

# Installed, then uninstalled by the copy inside it, with --purge.
# shellcheck disable=SC2086
install $extra
mkdir -p "$HOME/.local/share/blit/grammars"
if [ "$os" = Darwin ]; then
    inside=$home_of/Contents/Resources/install.sh
    cache=$HOME/Library/Caches/blit
else
    inside=$home_of/share/blit/install.sh
    cache=$HOME/.cache/blit
fi
mkdir -p "$cache" "$HOME/.local/state/blit/profiles"
if [ "$os" = Darwin ]; then state="$HOME/Library/Application Support/blit"; mkdir -p "$state"; else state=$HOME/.local/state/blit; fi
"$shell" "$inside" --uninstall --purge >"$t/out" 2>&1 || { cat "$t/out"; exit 1; }
check "purged: the state gone" "$(yes_no "[ -e '$state' ]")" no
check "purged: blit gone" "$(yes_no "[ -e '$home_of' ]")" no
check "purged: the settings gone" "$(yes_no "[ -e '$HOME/.config/blit' ]")" no
check "purged: the data gone" "$(yes_no "[ -e '$HOME/.local/share/blit' ]")" no
check "purged: the cache gone" "$(yes_no "[ -e '$cache' ]")" no

# The copy inside a package (packaging/linux/package.sh): what the package
# manager put there is left to it, and its command said.
if [ "$os" != Darwin ]; then
    mkdir -p "$t/pkg/share/blit"
    cp "$script" "$t/pkg/share/blit/install.sh"
    printf 'kind=deb\ncommand=blit\nremove=sudo apt remove blit\n' >"$t/pkg/share/blit/package"
    "$shell" "$t/pkg/share/blit/install.sh" --uninstall >"$t/out" 2>&1
    check "in a package: its own command said" "$(grep -c 'came in a package (deb): sudo apt remove blit takes it out' "$t/out")" 1
    check "in a package: left there" "$(yes_no "[ -f '$t/pkg/share/blit/install.sh' ]")" yes
fi

# Installed by hand (no list): found where the installer puts it.
if [ "$os" != Darwin ]; then
    install
    rm "$HOME/.local/share/blit/installed"
    "$shell" "$script" --uninstall >"$t/out" 2>&1
    check "no list: blit gone" "$(yes_no "[ -e '$home_of' ]")" no
    check "no list: the command gone" "$(yes_no "[ -L '$HOME/.local/bin/blit' ]")" no
    check "no list: the menu entry gone" "$(yes_no "[ -e '$HOME/.local/share/applications/blit.desktop' ]")" no
fi

# --dir (Linux: the folder of blit's own, replaced whole at each update):
# never one with others' files in it, which would go with it.
if [ "$os" != Darwin ]; then
    "$shell" "$script" --uninstall --purge >/dev/null 2>&1
    mkdir -p "$HOME/opt/othertool"
    echo keep >"$HOME/opt/othertool/data"
    if install --dir "$HOME/opt"; then r=0; else r=$?; fi
    check "--dir with others' files: refused" "$r" 1
    check "--dir with others' files: kept" "$(cat "$HOME/opt/othertool/data")" keep
    check "--dir with others' files: said" "$(grep -c 'has other things in it' "$t/out")" 1
    check "--dir with others' files: nothing listed" "$(yes_no "[ -e '$HOME/.local/share/blit/installed' ]")" no
    # shellcheck disable=SC2012
    check "--dir with others' files: nothing beside them" "$(ls -A "$HOME/opt" | tr '\n' ' ')" "othertool "
    install --dir "$HOME/opt/blit" || { cat "$t/out"; exit 1; }
    check "--dir of its own: installed" "$(yes_no "[ -x '$HOME/opt/blit/bin/blit' ]")" yes
    check "--dir of its own: marked" "$(yes_no "[ -f '$HOME/opt/blit/share/blit/installed-by-blit' ]")" yes
    check "--dir of its own: the others' kept" "$(cat "$HOME/opt/othertool/data")" keep
    release 9.0.4
    install --dir "$HOME/opt/blit" || { cat "$t/out"; exit 1; }
    [ -n "${BLIT_ASSET:-}" ] || check "--dir of its own: updated" "$(blit)" "blit 9.0.4"
    "$shell" "$script" --uninstall >"$t/out" 2>&1
    check "--dir of its own: uninstalled" "$(yes_no "[ -e '$HOME/opt/blit' ]")" no
    check "--dir of its own, uninstalled: the others' kept" "$(cat "$HOME/opt/othertool/data")" keep
    # An empty folder: blit's from then on.
    mkdir -p "$HOME/empty"
    install --dir "$HOME/empty" || { cat "$t/out"; exit 1; }
    check "--dir empty: installed" "$(yes_no "[ -x '$HOME/empty/bin/blit' ]")" yes
    "$shell" "$script" --uninstall >/dev/null 2>&1
    # A file there: refused.
    echo mine >"$HOME/afile"
    if install --dir "$HOME/afile"; then r=0; else r=$?; fi
    check "--dir a file: refused" "$r" 1
    check "--dir a file: kept" "$(cat "$HOME/afile")" mine
    # A list (from an older installer's --dir ~/opt) naming a folder that is
    # not blit's own: the uninstaller leaves it, and says so.
    mkdir -p "$HOME/.local/share/blit" "$HOME/opt/bin"
    echo old >"$HOME/opt/bin/blit"
    printf 'prefix=%s\n' "$HOME/opt" >"$HOME/.local/share/blit/installed"
    "$shell" "$script" --uninstall >"$t/out" 2>&1
    check "a listed folder not blit's own: kept" "$(cat "$HOME/opt/othertool/data")" keep
    check "a listed folder not blit's own: said" "$(grep -c 'not a folder of blit' "$t/out")" 1
fi

# The signature: --verify refuses a release it cannot check against the
# release key; with minisign 2.0 here, a good signature is said and a bad
# one refused (with the test's own key as the release key).
"$shell" "$script" --uninstall --purge >/dev/null 2>&1
release 9.1.0
# shellcheck disable=SC2086
if install $extra --verify; then r=0; else r=$?; fi
check "--verify, not signed: refused" "$r" 1
check "--verify, not signed: nothing installed" "$(yes_no "[ -e '$prog' ]")" no
major=$(minisign -v 2>/dev/null | sed -n 's/^minisign \([0-9]*\).*/\1/p' | head -1)
if [ "${major:-0}" -ge 2 ]; then
    minisign -G -W -f -p "$t/test.pub" -s "$t/test.key" >/dev/null 2>&1
    BLIT_RELEASE_KEY=$(tail -1 "$t/test.pub")
    export BLIT_RELEASE_KEY
    SIGN_KEY=$t/test.key release 9.1.1
    # shellcheck disable=SC2086
    install $extra --verify || { cat "$t/out"; exit 1; }
    check "signed: said good" "$(grep -c 'Signature good' "$t/out")" 1
    check "with minisign 2.0: the key named" "$(grep -c '0ACB72C84297816A' "$t/out")" 1
    check "signed: installed" "$(yes_no "[ -x '$prog' ]")" yes
    # Another key's signature: refused, what was there kept.
    minisign -G -W -f -p "$t/other.pub" -s "$t/other.key" >/dev/null 2>&1
    SIGN_KEY=$t/other.key release 9.1.2
    # shellcheck disable=SC2086
    if install $extra; then r=0; else r=$?; fi
    check "another key's signature: refused" "$r" 1
    check "another key's signature: said" "$(grep -c 'signature is not good' "$t/out")" 1
    [ -n "${BLIT_ASSET:-}" ] || check "another key's signature: the old one kept" "$(blit)" "blit 9.1.1"
    unset BLIT_RELEASE_KEY
else
    echo "(no minisign 2.0 here: the signature's own checks skipped)"
    # shellcheck disable=SC2086
    install $extra || { cat "$t/out"; exit 1; }
    check "without minisign 2.0: the key named" "$(grep -c '0ACB72C84297816A\|not signed' "$t/out")" 1
fi

echo "$checks checks, $fails failed ($shell, $os)"
[ "$fails" = 0 ]
