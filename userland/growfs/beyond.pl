# SPDX-License-Identifier: BSD-2-Clause
# beyond.pl LIMIT_BYTES < names, separated by 0: prints the files that have blocks at or behind LIMIT (F_LOG2PHYS_EXT), data and resource fork
use strict; my $lim = shift; $/ = "\0"; my ($n, $bad, $hit, $top, $maxf) = (0, 0, 0, 0, "");
while (my $f = <STDIN>) { chomp $f; $n++; my $any = 0;
	for my $p ($f, "$f/..namedfork/rsrc") {
		open(my $h, "<", $p) or do { $bad++ if $p eq $f; next }; my $len = -s $h; my $o = 0; my $k = 0;
		while ($len && $o < $len && $k++ < 20000) {
			my $b = pack("V q< q<", 0, $len - $o, $o); last unless defined fcntl($h, 65, $b);
			my (undef, $c, $d) = unpack("V q< q<", $b); last if $c <= 0;
			if ($d >= 0) { if ($d + $c > $top) { $top = $d + $c; $maxf = $p } $any = 1 if $d + $c > $lim }
			$o += $c }
		close $h }
	if ($any) { $hit++; print "$f\0" } }
printf STDERR "%d files, %d not readable, %d reach behind %.1f GB; last block in use by a file: %.2f GB (%s)\n", $n, $bad, $hit, $lim / 1e9, $top / 1e9, $maxf;
