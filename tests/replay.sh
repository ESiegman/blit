#!/bin/sh
# Stands in for a flashing tool in the tests (tests/drive/progress.py), as
# tests/fake_dap.cpp stands in for a debug adapter: it writes a tool's
# output (a sample in tests/progress/) as the tool did, a piece at a time,
# its bars redrawn with \r, at a chosen pace, and waits where told to.
#
# A sample is lines, each written with a newline after it, unless it ends
# "\c"; in them \r \n \e \b \t \\ and \xHH are those bytes, and \z is
# spaces to the end of the terminal's row, as wide as the terminal is when
# it is written (a program that pads what it draws to the width, as
# probe-rs's bars do: replayed on a terminal of another width, as the
# program would have drawn on it). And:
#   # a comment          (not written)
#   @pace MS             each piece from here on is followed by a wait of MS
#   @hold NAME           wait until $REPLAY_HOLD/NAME is there (12 s at most)
#   @exit N              end with N (else 0)
#
#   sh tests/replay.sh SAMPLE
exec perl -e '
    $| = 1;
    binmode STDOUT;
    my ($pace, $code, $hold) = ($ENV{REPLAY_PACE} // 0, 0, $ENV{REPLAY_HOLD} // ".");
    # The column written to on the row (escape sequences and UTF-8 continuation
    # bytes take none), and the terminal width now: TIOCGWINSZ, else 80.
    my ($col, $esc) = (0, 0);
    sub width {
        my $req = $^O eq "darwin" ? 0x40087468 : 0x5413;
        my $ws = "\0" x 8;
        return 80 unless ioctl(STDOUT, $req, $ws);
        my (undef, $cols) = unpack("S2", $ws);
        return $cols || 80;
    }
    sub put {
        my ($text) = @_;
        my $out = "";
        for my $ch (split //, $text) {
            if ($ch eq "\0") {  # (\z: to the end of the row)
                my $w = width();
                my $n = $col % $w ? $w - $col % $w : 0;
                $out .= " " x $n;
                $col += $n;
                next;
            }
            $out .= $ch;
            my $o = ord $ch;
            if ($esc == 1) { $esc = $ch eq "[" ? 2 : 0; next }
            if ($esc == 2) { $esc = 0 if $o >= 0x40 && $o <= 0x7e; next }
            if ($o == 0x1b) { $esc = 1 }
            elsif ($ch eq "\r" || $ch eq "\n") { $col = 0 }
            elsif ($ch eq "\b") { $col-- if $col > 0 }
            elsif ($o < 0x20 || ($o >= 0x80 && $o < 0xc0)) {}
            else { $col++ }
        }
        print $out;
    }
    open(my $f, "<", $ARGV[0]) or die "replay: $ARGV[0]: $!\n";
    while (my $l = <$f>) {
        chomp $l;
        next if $l =~ /^#/;
        if ($l =~ /^\@pace (\d+)$/) { $pace = $1; next }
        if ($l =~ /^\@exit (\d+)$/) { $code = $1; next }
        if ($l =~ /^\@hold (\S+)$/) {
            my $until = time() + 12;  # (12 s by the clock: on a loaded machine 600 waits of 20 ms took minutes)
            while (!-e "$hold/$1" && time() < $until) { select(undef, undef, undef, 0.02) }
            next;
        }
        my $end = ($l =~ s/\\c$//) ? "" : "\n";
        $l =~ s/\\(x([0-9a-fA-F]{2})|.)/defined $2 ? chr(hex $2) : $1 eq "r" ? "\r" : $1 eq "n" ? "\n" : $1 eq "e" ? "\e" : $1 eq "b" ? "\b" : $1 eq "t" ? "\t" : $1 eq "z" ? "\0" : $1/ge;
        put($l . $end);
        select(undef, undef, undef, $pace / 1000) if $pace;
    }
    exit $code;
' "$1"
