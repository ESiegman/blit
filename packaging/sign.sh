#!/bin/sh
# A release signed with the release key, where that key is kept (never on
# GitHub), then published:
#
#   packaging/sign.sh v1.2.3 [SECRET_KEY]
#
# The release workflow leaves a release a draft when packaging/release-key.pub
# is in the sources. This fetches the draft's files (gh), checks each against
# the SHA-256 published beside it, signs each with minisign (the secret key:
# SECRET_KEY, or minisign's own default, ~/.minisign/minisign.key; minisign
# asks for its password), checks each signature with the public key in the
# sources, uploads the .minisig files beside them, and publishes the release.
# A blit built with the key installs only a file signed so, signed as that
# very file (src/sign.hpp): `blit --verify-release FILE NAME` checks one.
#
# Once, to make the key (keep the secret half off GitHub, and its password
# somewhere safe; a new key means every installed blit must be updated by
# hand once):
#
#   minisign -G -p packaging/release-key.pub -s ~/.minisign/minisign.key
#   git add packaging/release-key.pub   # the public half, built into blit
#
# Needs gh (signed in), minisign (brew install minisign; pacman -S minisign)
# and shasum or sha256sum.
set -eu
tag=${1:?usage: packaging/sign.sh TAG [SECRET_KEY]}
key=${2:-$HOME/.minisign/minisign.key}
top=$(cd "$(dirname "$0")/.." && pwd)
pub="$top/packaging/release-key.pub"
[ -f "$pub" ] || { echo "no $pub: make the key first (see the top of this file)" >&2; exit 1; }
[ -f "$key" ] || { echo "no secret key at $key" >&2; exit 1; }
command -v minisign >/dev/null || { echo "minisign is not installed" >&2; exit 1; }
if command -v sha256sum >/dev/null; then sum() { sha256sum "$1" | cut -d' ' -f1; }; else sum() { shasum -a 256 "$1" | cut -d' ' -f1; }; fi

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
gh release download "$tag" --repo ESiegman/blit --dir files
cd files
signed=0
for f in *; do
    case $f in *.sha256 | *.minisig | install.sh) continue ;; esac
    [ -f "$f.sha256" ] || { echo "no $f.sha256 in the release: not signed" >&2; exit 1; }
    want=$(cut -d' ' -f1 <"$f.sha256" | tr 'A-F' 'a-f')
    [ "$(sum "$f")" = "$want" ] || { echo "$f does not match its SHA-256: not signed" >&2; exit 1; }
    # (The trusted comment names the file as the updater asks: file:NAME.)
    minisign -S -s "$key" -m "$f" -t "timestamp:$(date +%s)	file:$f	hashed"
    minisign -V -p "$pub" -m "$f" >/dev/null
    signed=$((signed + 1))
done
[ "$signed" -gt 0 ] || { echo "nothing to sign in $tag" >&2; exit 1; }
gh release upload "$tag" --repo ESiegman/blit --clobber ./*.minisig
gh release edit "$tag" --repo ESiegman/blit --draft=false
echo "$tag: $signed files signed and the release published"
