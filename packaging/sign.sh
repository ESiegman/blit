#!/bin/sh
# A release signed with the release key, where that key is kept (never on
# GitHub), then published:
#
#   packaging/sign.sh v1.2.3 [SECRET_KEY]
#
# The release workflow leaves a release a draft when packaging/release-key.pub
# is in the sources. This fetches the draft's files (gh), checks each against
# the SHA-256 published beside it, signs them all with minisign at once (one
# password asked; the secret key: SECRET_KEY, or else minisign's own
# default, ~/.minisign/minisign2.key, or ~/.minisign/minisign.key), checks
# each signature with the public key in the sources, uploads the signatures
# beside the files, and publishes the release. A blit built with the key
# installs only a file signed so, signed as that very file (src/sign.hpp):
# `blit --verify-release FILE NAME` checks one, as does
# `minisign -V -p packaging/release-key.pub -m FILE`.
#
# The key is minisign 2.0's default kind, SLH-DSA (post-quantum), whose
# signatures are FILE.minisig2; blit takes an Ed25519 key's FILE.minisig
# too (minisign -G -E, or a minisign before 2.0). Each signature's trusted
# comment is minisign's own, "timestamp:N<tab>file:NAME<tab>hashed": the
# updater takes a signature only for the file it names.
#
# Once, to make the key (keep the secret half off GitHub, and its password
# somewhere safe; a new key means every installed blit must be updated by
# hand once):
#
#   minisign -G -p packaging/release-key.pub -s ~/.minisign/minisign.key
#   git add packaging/release-key.pub   # the public half, built into blit
#
# Needs gh (signed in), minisign (2.0 or later for an SLH-DSA key: brew
# install minisign; pacman -S minisign) and shasum or sha256sum.
set -eu
tag=${1:?usage: packaging/sign.sh TAG [SECRET_KEY]}
key=${2:-}
if [ -z "$key" ]; then
    key=$HOME/.minisign/minisign2.key
    [ -f "$key" ] || key=$HOME/.minisign/minisign.key
fi
top=$(cd "$(dirname "$0")/.." && pwd)
pub="$top/packaging/release-key.pub"
[ -f "$pub" ] || { echo "no $pub: make the key first (see the top of this file)" >&2; exit 1; }
[ -f "$key" ] || { echo "no secret key at $key" >&2; exit 1; }
command -v minisign >/dev/null || { echo "minisign is not installed" >&2; exit 1; }
# (An SLH-DSA key's base64 starts "U0" and one of w to z, its "SL": minisign 2.0 or later signs with it.)
if grep -q '^U0[w-z]' "$pub"; then
    major=$(minisign -v 2>/dev/null | sed -n 's/^minisign \([0-9]*\).*/\1/p')
    [ "${major:-0}" -ge 2 ] || { echo "the release key is SLH-DSA: minisign 2.0 or later signs with it ($(minisign -v 2>&1 | head -1) here)" >&2; exit 1; }
fi
if command -v sha256sum >/dev/null; then sum() { sha256sum "$1" | cut -d' ' -f1; }; else sum() { shasum -a 256 "$1" | cut -d' ' -f1; }; fi

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
gh release download "$tag" --repo ESiegman/blit --dir files
cd files
rm -f ./*.minisig ./*.minisig2  # (signatures a run before left: made again)
set --
for f in *; do
    case $f in *.sha256 | install.sh) continue ;; esac
    [ -f "$f.sha256" ] || { echo "no $f.sha256 in the release: not signed" >&2; exit 1; }
    want=$(cut -d' ' -f1 <"$f.sha256" | tr 'A-F' 'a-f')
    [ "$(sum "$f")" = "$want" ] || { echo "$f does not match its SHA-256: not signed" >&2; exit 1; }
    set -- "$@" "$f"
done
[ "$#" -gt 0 ] || { echo "nothing to sign in $tag" >&2; exit 1; }
# (All at once: the password asked once, minisign checking each against the public key before it writes it.)
minisign -S -s "$key" -p "$pub" -m "$@"
signed=$#
for f in "$@"; do minisign -V -p "$pub" -m "$f" >/dev/null; done
set --
for s in ./*.minisig2 ./*.minisig; do [ -f "$s" ] && set -- "$@" "$s"; done
[ "$#" -eq "$signed" ] || { echo "$signed files, but $# signatures made" >&2; exit 1; }
gh release upload "$tag" --repo ESiegman/blit --clobber "$@"
gh release edit "$tag" --repo ESiegman/blit --draft=false
echo "$tag: $signed files signed and the release published"
