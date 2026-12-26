# SPDX-License-Identifier: BSD-2-Clause
# M12: add partition 3 (U2) or 4 (U3), MBR type 0xAF, to the Pi's USB drive for a XNU 26.5 test root,
# WITHOUT touching the partitions before it, and write and verify the image.
#
#   powershell -ExecutionPolicy Bypass -File build\add-u2-partition.ps1 -Image <root.hfs> -Plan
#   (elevated) ... -Image <root.hfs>            create partition 3 and write it
#   (elevated) ... -Image <root.hfs> -Number 4  the same for partition 4 (needs partition 3)
#   (elevated) ... -Image <root.hfs> -Rewrite   overwrite an existing partition of the same size
#   (elevated) ... -Image <root.hfs> -Number 4 -Replace   delete partition 4 (the last one; its contents are
#                                               lost) and create it again at the same place, as large as the image
#
# -Plan only runs the checks and prints what would happen: it needs no elevation and writes nothing.
# A real run hashes partition 2 before and after (for partition 4 also the first and last 256 MiB of
# partition 3, its neighbour), and fails if anything changed.
param(
	[Parameter(Mandatory)] [string] $Image,
	[ValidateSet(3, 4)] [int] $Number = 3,
	[int] $DiskNumber = 4,
	[string] $ExpectName = 'ASM1153E',
	[double] $ExpectSizeGB = 111.8,
	[switch] $Plan,
	[switch] $Rewrite,
	[switch] $Replace,
	[string] $Log = "$env:TEMP\add-u2-partition.log"
)
$ErrorActionPreference = 'Stop'
$P1Offset = 1MB; $P1Size = 1GB                      # PIBOOT, FAT32
$P2Offset = 1025MB; $P2Size = 2GB                   # the M9 Darwin root, 0xAF
$P3Offset = $P2Offset + $P2Size                     # 3073 MiB
$P3Size = 6000MB                                    # the U2 root
$NewOffset = if ($Number -eq 3) { $P3Offset } else { $P3Offset + $P3Size }      # 3073 or 9073 MiB
$dev = "\\.\PhysicalDrive$DiskNumber"
$buf = New-Object byte[] (4MB)

function Get-RangeHash([long]$Offset, [long]$Length) {
	$sha = [System.Security.Cryptography.SHA256]::Create()
	$rd = New-Object System.IO.FileStream($dev, [System.IO.FileMode]::Open, [System.IO.FileAccess]::Read, [System.IO.FileShare]::ReadWrite)
	try {
		$rd.Position = $Offset; $left = $Length
		while ($left -gt 0) {
			$n = $rd.Read($buf, 0, [int][math]::Min([long]$buf.Length, [long]$left))
			if ($n -le 0) { throw 'short read' }
			[void]$sha.TransformBlock($buf, 0, $n, $null, 0); $left -= $n
		}
		[void]$sha.TransformFinalBlock($buf, 0, 0)
	} finally { $rd.Close() }
	-join ($sha.Hash | ForEach-Object { $_.ToString('x2') })
}

function Assert-Existing($parts) {
	$a = $parts | Where-Object PartitionNumber -eq 1; $b = $parts | Where-Object PartitionNumber -eq 2
	if (-not $a -or $a.Offset -ne $P1Offset -or $a.Size -ne $P1Size -or ($a | Get-Volume).FileSystemLabel -ne 'PIBOOT') { throw 'Refusing: partition 1 is not the expected PIBOOT' }
	if (-not $b -or $b.Offset -ne $P2Offset -or $b.Size -ne $P2Size -or $b.MbrType -ne 0xAF) { throw 'Refusing: partition 2 is not the expected 2 GiB type 0xAF root' }
	if ($Number -eq 4) {
		$c = $parts | Where-Object PartitionNumber -eq 3
		if (-not $c -or $c.Offset -ne $P3Offset -or $c.Size -ne $P3Size -or $c.MbrType -ne 0xAF) { throw 'Refusing: partition 3 is not the expected 6000 MiB type 0xAF root' }
	}
}

function Get-KeptHashes {
	Get-RangeHash $P2Offset $P2Size
	if ($Number -eq 4) { Get-RangeHash $P3Offset 256MB; Get-RangeHash ($P3Offset + $P3Size - 256MB) 256MB }
}

Start-Transcript -Path $Log -Force | Out-Null
try {
	$img = Get-Item $Image
	if ($img.Length % 1MB -ne 0) { throw "image size $($img.Length) is not a whole number of MiB" }
	$sizeMB = [int]($img.Length / 1MB)
	$d = Get-Disk -Number $DiskNumber
	$size = [math]::Round($d.Size / 1GB, 1)
	if ($d.FriendlyName -notmatch [regex]::Escape($ExpectName) -or $d.BusType -ne 'USB' -or $d.IsBoot -or $d.IsSystem -or $size -ne $ExpectSizeGB -or $d.PartitionStyle -ne 'MBR') {
		throw "Refusing: disk $DiskNumber is '$($d.FriendlyName)' bus=$($d.BusType) boot=$($d.IsBoot) system=$($d.IsSystem) $size GB $($d.PartitionStyle)"
	}
	$parts = @(Get-Partition -DiskNumber $DiskNumber | Sort-Object Offset)
	Assert-Existing $parts
	$new = $parts | Where-Object PartitionNumber -eq $Number
	if ($Replace) {
		if ($Rewrite -or $Number -ne 4 -or $parts.Count -ne 4 -or $new.Offset -ne $NewOffset -or $new.MbrType -ne 0xAF) { throw 'Refusing replace: only for partition 4 of four, at the expected place, type 0xAF' }
		if ($d.Size - $NewOffset - 1MB -lt $img.Length) { throw 'Refusing: not enough space' }
	} elseif ($Rewrite) {
		if ($parts.Count -ne $Number -or $new.Offset -ne $NewOffset -or $new.Size -ne $img.Length -or $new.MbrType -ne 0xAF) { throw "Refusing rewrite: no partition $Number of exactly the image size" }
	} else {
		if ($parts.Count -ne $Number - 1) { throw "Refusing: expected exactly $($Number - 1) partitions, found $($parts.Count)" }
		if ($d.Size - $NewOffset - 1MB -lt $img.Length) { throw 'Refusing: not enough space' }
	}
	"Disk $DiskNumber ($($d.FriendlyName), $size GB)"
	"  partition 1  PIBOOT        1 GiB   kept"
	"  partition 2  Darwin root   2 GiB   kept (hashed before and after)"
	if ($Number -eq 4) { '  partition 3  U2 root       6000 MiB kept (first and last 256 MiB hashed before and after)' }
	"  partition $Number  XNU 26.5 test root, type 0xAF, offset $NewOffset, $sizeMB MiB   $(if ($Replace) { "DELETED ($([int]($new.Size / 1MB)) MiB now) and made again" } elseif ($Rewrite) { 'OVERWRITTEN' } else { 'NEW, in unused space' })"
	if ($Plan) { 'Plan only: nothing was written.'; exit 0 }

	$before = @(Get-KeptHashes)
	if (-not $Rewrite) {
		$dp = "$env:TEMP\u2-diskpart.txt"
		$del = if ($Replace) { "select partition 4`ndelete partition override`n" } else { '' }
		"select disk $DiskNumber`n${del}create partition primary size=$sizeMB offset=$($NewOffset / 1KB) id=af`nexit" | Set-Content -Encoding ascii $dp
		diskpart /s $dp | Out-String | Write-Output
		$parts = @(Get-Partition -DiskNumber $DiskNumber)
		Assert-Existing $parts
		$new = $parts | Where-Object PartitionNumber -eq $Number
		if ($parts.Count -ne $Number -or -not $new -or $new.Offset -ne $NewOffset -or $new.Size -ne $img.Length -or $new.MbrType -ne 0xAF) { throw "partition $Number is not as planned (offset $($new.Offset), size $($new.Size), type $($new.MbrType)); no image written" }
		"Partition $Number created: offset $($new.Offset), $($new.Size) bytes"
	}
	# Write, hashing what is read from the image; then compare with what the disk holds.
	$sha = [System.Security.Cryptography.SHA256]::Create()
	$src = [System.IO.File]::OpenRead($img.FullName)
	$dst = New-Object System.IO.FileStream($dev, [System.IO.FileMode]::Open, [System.IO.FileAccess]::ReadWrite, [System.IO.FileShare]::ReadWrite)
	try {
		$dst.Position = $NewOffset
		while (($n = $src.Read($buf, 0, $buf.Length)) -gt 0) { $dst.Write($buf, 0, $n); [void]$sha.TransformBlock($buf, 0, $n, $null, 0) }
		$dst.Flush($true)
		[void]$sha.TransformFinalBlock($buf, 0, 0)
	} finally { $src.Close(); $dst.Close() }
	$want = -join ($sha.Hash | ForEach-Object { $_.ToString('x2') })
	"Wrote $($img.Length) bytes at offset $NewOffset"
	$got = Get-RangeHash $NewOffset $img.Length
	if ($got -ne $want) { throw "verify FAILED: image $want, disk $got" }
	"OK: partition $Number verified, SHA-256 $got"
	$after = @(Get-KeptHashes)
	if ("$after" -ne "$before") { throw "a kept partition CHANGED: before $before, after $after" }
	"OK: kept partitions unchanged, SHA-256 $before"
} catch {
	"FAILED: $_"
	exit 1
} finally {
	Stop-Transcript | Out-Null
}
