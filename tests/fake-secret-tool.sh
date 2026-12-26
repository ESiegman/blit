#!/bin/sh
# A stand-in for secret-tool, which blit speaks to through $BLIT_SECRET_TOOL
# (src/editor/secret.cpp) so that no test reads or writes the person's own
# keychain: each secret a file in $BLIT_SECRET_STORE, named by its account.
# Each call's words written to $BLIT_SECRET_LOG (the secret never is: it
# comes on the standard input). $BLIT_SECRET_STORE.locked there: a locked
# keyring whose question was closed (nothing given, and nothing said);
# $BLIT_SECRET_STORE.broken: no keyring to ask; $BLIT_SECRET_STORE.slow: it
# waits (for the person) as long as that is there.
store=${BLIT_SECRET_STORE:?BLIT_SECRET_STORE is not set}
printf '%s\n' "$*" >>"${BLIT_SECRET_LOG:-/dev/null}"
mkdir -p "$store"
cmd=$1
shift
account=
while [ $# -gt 0 ]; do
    if [ "$1" = account ] && [ $# -gt 1 ]; then
        account=$2
        shift
    fi
    shift
done
waits() { while [ -e "$store.slow" ]; do sleep 0.05; done; }
f=$store/$(printf %s "$account" | tr -c 'A-Za-z0-9._-' '_')
case $cmd in
    lookup)
        waits
        [ -e "$store.broken" ] && { echo "secret-tool: Cannot autolaunch D-Bus without X11 \$DISPLAY" >&2; exit 1; }
        [ -e "$store.locked" ] && exit 1
        [ -f "$f" ] || exit 1; cat "$f" ;;
    search) [ ! -f "$f" ] || printf '[/org/freedesktop/secrets/collection/login/1]\nlabel = blit: %s\n' "$account" ;;
    store) waits; cat >"$f" ;;
    clear) waits; rm -f "$f" ;;
    *) exit 2 ;;
esac
