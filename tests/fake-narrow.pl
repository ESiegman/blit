# A narrow line, for the tests: what comes in goes on at $BLIT_NARROW bytes a
# second (a connection to or from tests/fake-ssh.sh). By the clock, not by
# the naps asked for: a nap of 2 ms can take 30 (a Mac lets a daemon's
# programs, as its CI's are, sleep on), and the line would be as many times
# narrower. So what a nap took too long is made up for by the next ones, up to
# half a second of it; time in which nothing came (0.2 s and more: what feeds
# the line has to get its turn too) is not.
use strict;
use Time::HiRes qw(time sleep);
$| = 1;
my ($rate, $free) = ($ENV{BLIT_NARROW}, time);    # (when the line is free again)
while (1) {
    my $asked = time;
    my $n = sysread(STDIN, my $b, 16384) or last;
    my $now = time;
    $free = $now if $free < $now && $now - $asked > 0.2;
    $free = $now - 0.5 if $free < $now - 0.5;
    syswrite(STDOUT, $b) or exit 0;
    $free += $n / $rate;
    sleep($free - $now) if $free > $now;
}
