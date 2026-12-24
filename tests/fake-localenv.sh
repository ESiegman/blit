#!/bin/sh
# Stands in for distrobox, limactl, orbctl and nix in the tests, called with
# which it is first (tests/drive/localenv.py gives $BLIT_DISTROBOX and the
# others a program each that does). Each call is written to $BLIT_FAKE_ENV_LOG.
# The environments are files in $BLIT_FAKE_ENV_STATE, WHICH.NAME, saying
# whether each runs. A command is run in one here, with $IN saying which, and
# a program (whereami) on its PATH that is nowhere else.
which=$1
shift
printf '%s' "$which" >>"${BLIT_FAKE_ENV_LOG:-/dev/null}"
for a in "$@"; do case "$a" in *BLIT-START*) a="<bootstrap>" ;; *BLIT-AT*) a="<place>" ;; esac; printf ' %s' "$a" >>"${BLIT_FAKE_ENV_LOG:-/dev/null}"; done
echo >>"${BLIT_FAKE_ENV_LOG:-/dev/null}"
state=${BLIT_FAKE_ENV_STATE:?}

runs() { [ "$(cat "$state/$which.$1" 2>/dev/null)" = "$2" ]; }
there() { [ -f "$state/$which.$1" ] || { echo "$which: no such one: $1" >&2; exit 1; }; }
names() { for f in "$state/$which".*; do [ -f "$f" ] && echo "${f##*/$which.}"; done; }
inside() {  # NAME COMMAND...
    IN="$which:$1" PATH="$state/bin:$PATH"
    export IN PATH
    shift
    [ $# -gt 0 ] || set -- /bin/sh
    # ($BLIT_FAKE_ENV_LACKS: a folder that is not in it.)
    [ "${5:-}" != "${BLIT_FAKE_ENV_LACKS:-/}" ] || set -- "$1" "$2" "$3" "$4" /not/there
    exec "$@"
}
# (A home of its own, as a virtual machine has: distrobox and nix have this one's.)
own_home() { [ -z "${BLIT_FAKE_HOME:-}" ] || { HOME=$BLIT_FAKE_HOME; export HOME; }; }

case "$which $1" in
    "distrobox list")
        printf '%-12s | %-20s | %-18s | %-30s\n' ID NAME STATUS IMAGE
        for n in $(names); do
            if runs "$n" running; then s="Up 2 hours"; else s="Exited (0) 3 days ago"; fi
            printf '%-12s | %-20s | %-18s | %-30s\n' 0123456789ab "$n" "$s" registry.fedoraproject.org/fedora-toolbox:41
        done ;;
    "distrobox enter")
        shift
        n=
        while [ $# -gt 0 ]; do
            case "$1" in
                --name) n=$2; shift 2 ;;
                --) shift; break ;;
                *) shift ;;
            esac
        done
        there "$n"
        runs "$n" running || { echo "Starting container..." >&2; echo running >"$state/distrobox.$n"; }
        inside "$n" "$@" ;;
    "lima list")
        for n in ${3:-$(names)}; do
            if runs "$n" running; then s=Running; else s=Stopped; fi
            printf '{"name":"%s","hostname":"lima-%s","status":"%s","dir":"/home/me/.lima/%s","vmType":"vz","arch":"aarch64","cpus":4,"memory":4294967296,"disk":107374182400}\n' "$n" "$n" "$s" "$n"
        done ;;
    "lima shell")
        shift
        [ "$1" = --workdir ] && { cd "$2" || exit 1; shift 2; }
        there "$1"
        runs "$1" running || { echo "time=\"2026-12-01\" level=fatal msg=\"instance \`$1\` is stopped, run \`limactl start $1\` to start the instance\"" >&2; exit 1; }
        own_home
        inside "$@" ;;
    "orbstack list")
        sep=
        printf '[{"id":"01DOCKER","name":"docker","image":{"distro":"docker","version":"latest","arch":"arm64"},"builtin":true,"state":"running"}'
        for n in $(names); do printf ',{"id":"01H","name":"%s","image":{"distro":"ubuntu","version":"noble","arch":"arm64"},"builtin":false,"state":"%s"}' "$n" "$(cat "$state/orbstack.$n")"; done
        echo ']' ;;
    "orbstack run")
        shift
        n=
        while [ $# -gt 0 ]; do
            case "$1" in
                -m) n=$2; shift 2 ;;
                -w) cd "$2" || exit 1; shift 2 ;;
                -u) shift 2 ;;
                --) shift; break ;;
                *) break ;;
            esac
        done
        there "$n"
        runs "$n" running || { echo "machine is not running: $n" >&2; exit 1; }
        own_home
        inside "$n" "$@" ;;
    *" start") shift; [ "$1" = --tty=false ] && shift; there "$1"; echo running >"$state/$which.$1" ;;
    *" stop") shift; [ "$1" = --yes ] && shift; there "$1"; echo stopped >"$state/$which.$1" ;;
    *" rm" | *" delete") while [ $# -gt 1 ]; do shift; done; there "$1"; rm -f "$state/$which.$1" ;;
    "nix eval")
        [ -z "${BLIT_FAKE_NIX_FAIL:-}" ] || { printf 'warning: a thing\nerror: %s\n' "$BLIT_FAKE_NIX_FAIL" >&2; exit 1; }
        echo '["ci","default"]' ;;
    "nix develop")
        shift
        at=
        while [ $# -gt 0 ]; do
            case "$1" in
                --extra-experimental-features) shift 2 ;;
                --command) shift; break ;;
                --file) shift ;;
                *) at=$1; shift ;;
            esac
        done
        # (What the shell's own hook prints; and nix's bash in place of the account's.)
        echo "welcome to the shell"
        SHELL=/bin/sh TMPDIR=$(mktemp -d "${TMPDIR:-/tmp}/nix-shell.XXXXXX")
        export SHELL TMPDIR
        inside "$at" "$@" ;;
    *) echo "fake $which: $1?" >&2; exit 1 ;;
esac
