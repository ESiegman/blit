#!/bin/sh
# Stands in for ssh in the tests (BLIT_SSH names it): the options and the
# host are passed over, and the command is run here, in a home of its own
# ($BLIT_FAKE_HOME), so that blit's agent is copied there and run as it
# would be on another machine.
# BLIT_FAKE_ARGS=FILE: what it was given, a line a connection.
[ -n "${BLIT_FAKE_ARGS:-}" ] && printf '%s\n' "$*" | sed 's/ :;exec .*//' >>"$BLIT_FAKE_ARGS"
while [ $# -gt 1 ]; do
    case "$1" in
        -o|-p) shift 2 ;;
        -*) shift ;;
        *) host=$1; shift; break ;;
    esac
done
[ -n "${BLIT_FAKE_HOME:-}" ] && HOME=$BLIT_FAKE_HOME && export HOME
# (Its own state too: what is kept running there is not on this machine.)
[ -n "${BLIT_FAKE_HOME:-}" ] && BLIT_STATE_DIR=$BLIT_FAKE_HOME/.blit-state && export BLIT_STATE_DIR
# The host's login shell is a real one, which reads the home's .profile:
# the drive tests' own SHELL here keeps the PATH it is given (drive.py).
case "${SHELL:-}" in */login-sh) SHELL=/bin/sh && export SHELL ;; esac
# Where package managers put programs there: its home's folders, not this
# machine's (whose git would be the one a host without git has).
[ -n "${BLIT_PROGRAM_DIRS+x}" ] || { BLIT_PROGRAM_DIRS="$HOME/.local/bin:$HOME/.cargo/bin:$HOME/go/bin"; export BLIT_PROGRAM_DIRS; }
# Nothing listens on the host: its ss and lsof find no port (the real ones
# would list this machine's, other suites' servers among them, which blit
# would offer as ports new on the host). BLIT_FAKE_PORTS=1: the real ones.
[ -n "${BLIT_FAKE_PORTS:-}" ] || { PATH="$(dirname "$0")/fake-host-bin:$PATH"; export PATH; }
# BLIT_FAKE_DEAF=1: an ssh past hearing SIGTERM (ignored), as one stuck
# where it cannot take it.
[ -n "${BLIT_FAKE_DEAF:-}" ] && trap '' TERM
# BLIT_FAKE_LOG=FILE: each connection begun is a line there (when, in
# seconds), so that a test can count them.
[ -n "${BLIT_FAKE_LOG:-}" ] && date +%s >>"$BLIT_FAKE_LOG"
# BLIT_FAKE_WINDOWS=DIR: a Windows machine, DIR its C: (fake-windows.py). Its
# shell is cmd.exe, to which what blit asks a sh first is a label: nothing.
if [ -n "${BLIT_FAKE_WINDOWS:-}" ]; then
    case "$*" in
        :\;*) exit 0 ;;
        powershell\ *) exec "${BLIT_TEST_PYTHON:-python3}" "$(dirname "$0")/fake-windows.py" "$*" ;;
    esac
fi
[ -n "${BLIT_FAKE_FAIL:-}" ] && { echo "ssh: connect to host: $BLIT_FAKE_FAIL" >&2; exit 255; }
# BLIT_FAKE_DOWN=FILE: the host cannot be reached while that file is there
# (it says why), so that a test can bring it back. One that says "hang" is a
# host that does not answer at all (as when the link is down: ssh waits)
# until the file goes; "hang HOST": that host alone.
down=$([ -z "${BLIT_FAKE_DOWN:-}" ] || cat "$BLIT_FAKE_DOWN" 2>/dev/null)
if [ "$down" = hang ] || [ "$down" = "hang ${host:-}" ]; then
    while [ -e "$BLIT_FAKE_DOWN" ]; do sleep 0.05; done
fi
case $down in "hang "*) false ;; *) [ -n "${BLIT_FAKE_DOWN:-}" ] && [ -e "$BLIT_FAKE_DOWN" ] ;; esac && { echo "ssh: connect to host: $(cat "$BLIT_FAKE_DOWN")" >&2; exit 255; }
# BLIT_FAKE_PASSWORD: the "host" has no key for us and asks for that
# password, as ssh does, through $SSH_ASKPASS (which blit sets to itself).
if [ -n "${BLIT_FAKE_PASSWORD:-}" ]; then
    [ -n "${SSH_ASKPASS:-}" ] || { echo "tester@box: Permission denied (publickey,password)." >&2; exit 255; }
    got=$("$SSH_ASKPASS" "tester@box's password: ") || { echo "tester@box: Permission denied (publickey,password)." >&2; exit 255; }
    [ "$got" = "$BLIT_FAKE_PASSWORD" ] || { echo "tester@box: Permission denied, please try again." >&2; exit 255; }
fi
# BLIT_FAKE_SLOW=SECONDS: a slow host. Once blit's agent has started, each
# piece of what it sends back comes that much later than it was sent, as over a
# long line, so that every request blit makes waits at least that long for its
# answer. (Pieces sent one after another come so too: their waits do not add up.)
if [ -n "${BLIT_FAKE_SLOW:-}" ]; then
    /bin/sh -c "$*" | exec perl -MTime::HiRes=time -e '
        $| = 1;
        my ($slow, $on, $seen, $open, @due) = ($ENV{BLIT_FAKE_SLOW}, 0, "", 1);
        while ($open || @due) {
            my $wait = @due ? $due[0][0] - time : undef;
            $wait = 0 if defined $wait && $wait < 0;
            my $in = "";
            vec($in, 0, 1) = 1 if $open;
            if (select($in, undef, undef, $wait) > 0) {
                if (!sysread(STDIN, my $b, 65536)) { $open = 0 }
                else {
                    push @due, [time + ($on ? $slow : 0), $b];
                    if (!$on) { $seen = substr($seen . $b, -64); $on = 1 if $seen =~ /BLIT-START\n/ }
                }
            }
            while (@due && $due[0][0] <= time) { syswrite(STDOUT, (shift @due)->[1]) or exit 0 }
        }'
    exit
fi
exec /bin/sh -c "$*"
