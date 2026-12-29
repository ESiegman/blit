#!/bin/sh
# A release signed with the release key, where that key is kept (never on
# GitHub), then published:
#
#   packaging/sign.sh [--resign] [--no-provenance] v1.2.3 [SECRET_KEY]
#
# The release workflow leaves a release a draft when packaging/release-key.pub
# is in the sources. This fetches the draft's files (gh), checks each against
# the SHA-256 published beside it and against the build provenance the
# release workflow attested for it (gh attestation verify: made by
# .github/workflows/release.yml in ESiegman/blit, from which commit, said
# before anything is signed; so a file put in the draft by anyone else, or
# changed after the workflow made it, is refused, however good its SHA-256),
# signs them all with minisign at once (one
# password asked; the secret key: SECRET_KEY, or else minisign's own
# default, ~/.minisign/minisign2.key, or ~/.minisign/minisign.key), checks
# each signature with the public key in the sources, uploads the signatures
# beside the files, and publishes the release. A blit built with the key
# installs only a file signed so, signed as that very file (src/sign/sign.hpp):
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
# somewhere safe; a new key that is not one of those built in means every
# installed blit must be updated by hand once):
#
#   minisign -G -p packaging/release-key.pub -s ~/.minisign/minisign.key
#   git add packaging/release-key.pub   # the public half, built into blit
#
# And a backup key, kept offline apart from the first (another machine, a
# USB stick in a drawer): its public half after the first's in the same
# file, so that every blit built from then on takes a release signed by
# either. Lose the first, and sign with the backup (this script's second
# argument); no installed blit is stranded.
#
#   minisign -G -p backup.pub -s /media/offline/minisign-backup.key
#   tail -n 2 backup.pub >> packaging/release-key.pub   # (its comment and base64 lines)
#
# The installer (install.sh) is signed too, so that it can be checked
# before it is run (README's install section).
#
# A release that has signatures already is signed again only if they are
# still good for its files: signatures that are not (the files changed after
# they were signed, as a release workflow run again over the release leaves
# it) are refused, unless --resign says to sign the files as they are now.
# --no-provenance signs a release made before its files were attested.
#
# Needs gh (signed in; 2.49 or later for gh attestation), minisign (2.0 or
# later for an SLH-DSA key: brew install minisign; pacman -S minisign) and
# shasum or sha256sum.
set -eu
resign=0
provenance=1
while [ $# -gt 0 ]; do
    case "$1" in
    --resign) resign=1 ;;
    --no-provenance) provenance=0 ;;
    -*) echo "unknown option $1" >&2; exit 2 ;;
    *) break ;;
    esac
    shift
done
repo=ESiegman/blit
tag=${1:?usage: packaging/sign.sh [--resign] [--no-provenance] TAG [SECRET_KEY]}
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

if [ "$provenance" = 1 ]; then
    gh attestation --help >/dev/null 2>&1 || { echo "this gh has no attestation command (2.49 or later has): update gh, or --no-provenance" >&2; exit 1; }
fi

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
# (Each public key of the file on its own, the release key first, then any
# backups: the one the secret key signs for is the one it is checked by, and
# a signature a run before left is good if any of them takes it.)
awk -v dir="$work" '/^untrusted comment:/ { n++ } n { print > (dir "/key-" n ".pub") }' "$pub"
good_sig() {
    for p in "$work"/key-*.pub; do
        [ -f "$p" ] && minisign -V -p "$p" -m "$1" -x "$2" >/dev/null 2>&1 && return 0
    done
    return 1
}
gh release download "$tag" --repo "$repo" --dir files
cd files
# Signatures a run before left: still good for these very files, or the
# files changed after they were signed.
for s in ./*.minisig2 ./*.minisig; do
    [ -f "$s" ] || continue
    f=${s%.minisig2}
    f=${f%.minisig}
    if [ -f "$f" ] && good_sig "$f" "$s"; then continue; fi
    if [ "$resign" = 0 ]; then
        echo "$tag has a signature that is not good for its file now ($s): its files changed after they were signed. Look at why (a release workflow run again?), then --resign to sign them as they are" >&2
        exit 1
    fi
done
rm -f ./*.minisig ./*.minisig2  # (made again, all at once)
set --
for f in *; do
    case $f in *.sha256) continue ;; esac
    [ -f "$f.sha256" ] || { echo "no $f.sha256 in the release: not signed" >&2; exit 1; }
    want=$(cut -d' ' -f1 <"$f.sha256" | tr 'A-F' 'a-f')
    [ "$(sum "$f")" = "$want" ] || { echo "$f does not match its SHA-256: not signed" >&2; exit 1; }
    set -- "$@" "$f"
done
[ "$#" -gt 0 ] || { echo "nothing to sign in $tag" >&2; exit 1; }
# Where each file came from: the release workflow's attestation of it, made
# in this repository, from the commit it names (said, so a tag that points
# somewhere unexpected is seen before it is signed). A file that came out the
# same in several builds (install.sh) has one attestation from each: one of
# them must be from the tag's commit.
if [ "$provenance" = 1 ]; then
    # (A release made by hand has no tag until it is published: GitHub makes it then, at the draft's target.)
    tagged=$(gh api "repos/$repo/commits/$tag" --jq .sha 2>/dev/null) || tagged=$(gh release view "$tag" --repo "$repo" --json targetCommitish --jq .targetCommitish)
    echo "$tag is at $tagged"
    for f in "$@"; do
        if ! out=$(gh attestation verify "$f" --repo "$repo" --signer-workflow "$repo/.github/workflows/release.yml" --format json 2>&1); then
            echo "$f has no good build provenance from $repo's release workflow: not signed" >&2
            printf '%s\n' "$out" | head -5 >&2
            exit 1
        fi
        commits=$(printf '%s' "$out" | grep -o '"sourceRepositoryDigest": *"[0-9a-f]*"' | sed 's/.*"\([0-9a-f]*\)"$/\1/' | sort -u | tr '\n' ' ')
        case " $commits" in
        *" $tagged "*) ;;
        *) echo "$f was built from ${commits:-a commit its attestation does not say}, not from $tag ($tagged): not signed" >&2; exit 1 ;;
        esac
    done
    echo "each file was built by $repo's release workflow from that commit"
fi
mine=
for p in "$work"/key-*.pub; do
    [ -f "$p" ] || continue
    # (All at once: the password asked once, minisign checking each against the public key before it writes it.)
    if minisign -S -s "$key" -p "$p" -m "$@"; then mine=$p; break; fi
done
[ -n "$mine" ] || { echo "$key is not the secret half of any key in $pub" >&2; exit 1; }
signed=$#
for f in "$@"; do minisign -V -p "$mine" -m "$f" >/dev/null; done
set --
for s in ./*.minisig2 ./*.minisig; do [ -f "$s" ] && set -- "$@" "$s"; done
[ "$#" -eq "$signed" ] || { echo "$signed files, but $# signatures made" >&2; exit 1; }
gh release upload "$tag" --repo "$repo" --clobber "$@"
# (A pre-release's tag, v1.2.0-rc.1: for the preview channel alone, never GitHub's latest.)
case "$tag" in *-*) preview=true ;; *) preview=false ;; esac
gh release edit "$tag" --repo "$repo" --draft=false --prerelease="$preview"
echo "$tag: $signed files signed and the release published"
