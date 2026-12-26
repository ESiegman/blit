#!/bin/sh
# A stand-in for `git send-email`, for tests/drive/git.py, which puts it in
# git's own place for it (GIT_EXEC_PATH), so that no test sends a mail: it
# says what git 2.55's says of each patch, sending nothing. Each call's
# words are written to $MAIL_LOG. $MAIL_LOG.half there: the server hangs up
# after the first mail.
log=${MAIL_LOG:?MAIL_LOG is not set}
printf '%s\n' "$*" >>"$log"
dry= to= cc=
for a in "$@"; do
    case $a in
        --dry-run) dry=Dry- ;;
        --to=*) to=${a#--to=} ;;
        --cc=*) cc=${a#--cc=} ;;
    esac
done
n=0
for a in "$@"; do
    case $a in
        --*) continue ;;
    esac
    n=$((n + 1))
    if [ -z "$dry" ] && [ $n = 2 ] && [ -e "$log.half" ]; then
        echo "The server hung up at /usr/lib/git-core/git-send-email line 1823." >&2
        exit 255
    fi
    printf "(body) Adding cc: Rev One <rev@example.invalid> from line 'Cc: Rev One <rev@example.invalid>'\n"
    printf '%sOK. Log says:\nServer: smtp.example.invalid\nMAIL FROM:<ada@example.invalid>\n' "$dry"
    printf 'RCPT TO:<%s>\n' "$to" rev@example.invalid hid@example.invalid
    printf 'From: ada <ada@example.invalid>\nTo: %s\nCc: %sRev One <rev@example.invalid>\nSubject: [PATCH] %s\n\nResult: 250\n' "$to" "${cc:+$cc,
	}" "$(basename "$a")"
done
