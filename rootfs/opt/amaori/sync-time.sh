#!/bin/sh
epoch="$(/usr/bin/perl -MIO::Socket::INET -e '
for my $host ("a.st1.ntp.br", "pool.ntp.org", "time.google.com") {
    my $s = IO::Socket::INET->new(PeerAddr => $host, PeerPort => 123, Proto => "udp", Timeout => 3) or next;
    print $s pack("C", 0x1B) . ("\0" x 47);
    my $rin = ""; vec($rin, fileno($s), 1) = 1;
    next unless select($rin, undef, undef, 3) > 0;
    my $buf; $s->recv($buf, 48) or next;
    next unless length($buf) >= 44;
    my ($sec) = unpack("N", substr($buf, 40, 4));
    if ($sec > 3900000000) {
        print $sec - 2208988800;
        exit 0;
    }
}
exit 1;
' 2>/dev/null)" || exit 1
[ -n "$epoch" ] || exit 1
date -u -s "@$epoch" >/dev/null 2>&1 || exit 1
/sbin/hwclock -w >/dev/null 2>&1 || true
