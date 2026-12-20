#!/bin/sh
# A stand-in for secret-tool, which blit speaks to through $BLIT_SECRET_TOOL
# (src/editor/secret.cpp) so that no test reads or writes the person's own
# keychain: each secret a file in $BLIT_SECRET_STORE, named by its account.
# Each call's words written to $BLIT_SECRET_LOG (the secret never is: it
# comes on the standard input).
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
f=$store/$(printf %s "$account" | tr -c 'A-Za-z0-9._-' '_')
case $cmd in
    lookup) [ -f "$f" ] || exit 1; cat "$f" ;;
    store) cat >"$f" ;;
    clear) rm -f "$f" ;;
    *) exit 2 ;;
esac
