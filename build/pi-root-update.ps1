# SPDX-License-Identifier: BSD-2-Clause
# M15: change files on the Pi's XNU partition (4, MBR type 0xAF) without writing it anew: everything the owner
# has done there stays. Elevated, in two steps, with tests/qemu/pi-root-update.sh in between:
#
#   pi-root-update.ps1 -Read COPY.img             copies the partition to a file (after 1 MiB of nothing, where
#                                                 QEMU's partition table goes). Reads the drive only.
#   pi-root-update.ps1 -Write CHANGES             CHANGES.idx (lines: byte offset in the partition, length,
#                                                 SHA-256 now, SHA-256 new) and CHANGES.dat (the new data).
#                                                 Writes only if ALL these places still hold what the copy had.
#   ... -Plan                                     checks only, writes nothing
#   ... -Image COPY.img                           rehearsal: a file made by -Read stands in for the drive (not elevated)
param(
	[string] $Read, [string] $Write, [switch] $Plan, [string] $Image,
	[string] $Serial = '2109876543210',
	[string] $Log = "$env:TEMP\pi-root-update.log"
)
$ErrorActionPreference = 'Stop'
$P4 = 9073MB; $P4Size = 28000MB
$buf = New-Object byte[] (4MB)
function Open-Disk([System.IO.FileAccess] $Access) {
	$name = if ($Image) { $Image } else { "\\.\PhysicalDrive$($d.Number)" }
	New-Object System.IO.FileStream($name, [System.IO.FileMode]::Open, $Access, [System.IO.FileShare]::ReadWrite, 4096)
}
function Read-Full($Stream, [byte[]] $Into, [int] $Count) {
	$at = 0
	while ($at -lt $Count) { $n = $Stream.Read($Into, $at, $Count - $at); if ($n -le 0) { throw 'short read' }; $at += $n }
}
function Get-Hash([byte[]] $Data, [int] $Count) {
	$sha = [System.Security.Cryptography.SHA256]::Create()
	-join ($sha.ComputeHash($Data, 0, $Count) | ForEach-Object { $_.ToString('x2') })
}
Start-Transcript -Path $Log -Force | Out-Null
try {
	if ($Image) {
		$P4 = 1MB; "Rehearsal on $Image"
	} else {
		$d = @(Get-Disk | Where-Object { $_.BusType -eq 'USB' -and "$($_.SerialNumber)".Trim() -eq $Serial })
		if ($d.Count -ne 1 -or $d[0].IsBoot -or $d[0].IsSystem) { throw 'the Pi''s drive is not there' }
		$d = $d[0]
		$p = Get-Partition -DiskNumber $d.Number | Where-Object PartitionNumber -eq 4
		if (-not $p -or $p.Offset -ne $P4 -or $p.Size -ne $P4Size -or $p.MbrType -ne 0xAF) { throw 'partition 4 is not the expected 28000 MiB type 0xAF root' }
		"Disk $($d.Number), $($d.FriendlyName), partition 4 at $P4, $P4Size bytes"
	}
	if ($Read) {
		if (Test-Path $Read) { throw "$Read is there already" }
		$t = [Diagnostics.Stopwatch]::StartNew()
		$src = Open-Disk Read; $dst = [System.IO.File]::Create($Read)
		try {
			$src.Position = $P4; $dst.Position = 1MB; $left = [long]$P4Size
			while ($left -gt 0) {
				$n = [int][math]::Min([long]$buf.Length, $left); Read-Full $src $buf $n
				$dst.Write($buf, 0, $n); $left -= $n
			}
			$dst.Flush($true)
		} finally { $src.Close(); $dst.Close() }
		"OK: copied in $([int]$t.Elapsed.TotalSeconds) s to $Read"
	}
	if ($Write) {
		$list = @(Get-Content "$Write.idx" | ForEach-Object { $f = $_ -split ' '; [pscustomobject]@{ At = [long]$f[0]; Len = [int]$f[1]; Old = $f[2]; New = $f[3] } })
		$total = ($list | Measure-Object Len -Sum).Sum
		if (-not $list -or $total -ne (Get-Item "$Write.dat").Length) { throw 'the list and the data do not fit together' }
		foreach ($c in $list) {
			if ($c.At -lt 0 -or $c.Len -le 0 -or $c.Len -gt $buf.Length -or $c.At % 4096 -or $c.Len % 4096 -or $c.At + $c.Len -gt $P4Size) { throw "bad place $($c.At) $($c.Len)" }
		}
		"$($list.Count) places, $total bytes"
		$dat = [System.IO.File]::OpenRead("$Write.dat"); $disk = Open-Disk Read
		try {
			foreach ($c in $list) {
				Read-Full $dat $buf $c.Len; if ((Get-Hash $buf $c.Len) -ne $c.New) { throw "the data for $($c.At) is damaged" }
				$disk.Position = $P4 + $c.At; Read-Full $disk $buf $c.Len
				if ((Get-Hash $buf $c.Len) -ne $c.Old) { throw "the drive holds something else at $($c.At): it was used since the copy was made. Nothing was written." }
			}
		} finally { $dat.Close(); $disk.Close() }
		'OK: the drive is as it was when the copy was made'
		if ($Plan) { 'Plan only: nothing was written.'; exit 0 }
		$dat = [System.IO.File]::OpenRead("$Write.dat"); $disk = Open-Disk ReadWrite
		try {
			foreach ($c in $list) { Read-Full $dat $buf $c.Len; $disk.Position = $P4 + $c.At; $disk.Write($buf, 0, $c.Len) }
			$disk.Flush($true)
		} finally { $dat.Close(); $disk.Close() }
		$disk = Open-Disk Read; $bad = 0
		try {
			foreach ($c in $list) {
				$disk.Position = $P4 + $c.At; Read-Full $disk $buf $c.Len
				if ((Get-Hash $buf $c.Len) -ne $c.New) { $bad++; "WRONG at $($c.At)" }
			}
		} finally { $disk.Close() }
		if ($bad) { throw "$bad places are wrong after writing" }
		"OK: all $($list.Count) places written and read back"
	}
} catch {
	"FAILED: $_"
	exit 1
} finally { Stop-Transcript | Out-Null }
