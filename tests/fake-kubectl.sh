#!/bin/sh
# Stands in for kubectl in the tests (BLIT_KUBECTL names it). Each call is
# written to $BLIT_FAKE_DOCKER_LOG; pods are files in $BLIT_FAKE_DOCKER_STATE
# (NAMESPACE.POD, "true" when it runs); "exec -i [-n NS] POD [-c C] -- ..."
# runs the command here, in a home of its own ($BLIT_FAKE_HOME), so that
# blit's agent is copied there and run as it would be in the pod; "get pods"
# lists those that run in the columns blit asks for (--all-namespaces
# refused where $BLIT_FAKE_KUBE_ONE is set, as a cluster may).
echo "kubectl $*" >>"${BLIT_FAKE_DOCKER_LOG:-/dev/null}"
state=${BLIT_FAKE_DOCKER_STATE:?}
mkdir -p "$state"
what=$1
shift
case "$what" in
    exec)
        ns=default pod=
        while [ $# -gt 0 ]; do
            case "$1" in
                -i) shift ;;
                -n) ns=$2; shift 2 ;;
                -c) shift 2 ;;
                --) shift; break ;;
                *) pod=$1; shift ;;
            esac
        done
        [ "$(cat "$state/$ns.$pod" 2>/dev/null)" = true ] || { echo "Error from server (NotFound): pods \"$pod\" not found" >&2; exit 1; }
        [ -n "${BLIT_FAKE_HOME:-}" ] && HOME=$BLIT_FAKE_HOME && export HOME
        exec "$@" ;;
    get)
        case "$*" in *custom-columns=NS:*) ;; *) echo "fake kubectl: get $*?" >&2; exit 1 ;; esac
        ns='*'
        case "$*" in
            *--all-namespaces*) [ -z "${BLIT_FAKE_KUBE_ONE:-}" ] || { echo "Error from server (Forbidden): pods is forbidden" >&2; exit 1; } ;;
            *) ns=default ;;
        esac
        for f in "$state"/$ns.*; do
            [ "$(cat "$f" 2>/dev/null)" = true ] || continue
            n=${f##*/}
            printf '%-10s   %-20s   n3   app\n' "${n%%.*}" "${n#*.}"
        done ;;
    *) echo "fake kubectl: $what?" >&2; exit 1 ;;
esac
