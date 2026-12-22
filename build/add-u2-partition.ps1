# M12 U2: add partition 3 (MBR type 0xAF) to the Pi's USB drive for the XNU 26.5 test root, WITHOUT
# touching partition 1 (PIBOOT) or 2 (the Darwin root), and write and verify the image.
#
#   powershell -ExecutionPolicy Bypass -File build\add-u2-partition.ps1 -Image <root.hfs> -Plan
#   (elevated) ... -Image <root.hfs>            create partition 3 and write it
#   (elevated) ... -Image <root.hfs> -Rewrite   overwrite an existing partition 3 of the same size
#
# -Plan only runs the checks and prints what would happen: it needs no elevation and writes nothing.
# A real run hashes partition 2 before and after, and fails if it changed.
param(
	[Parameter(Mandatory)] [string] $Image,
	[int] $DiskNumber = 4,
	[string] $ExpectName = 'ASM1153E',
	[double] $ExpectSizeGB = 111.8,
	[switch] $Plan,
	[switch] $Rewrite,
	[string] $Log = "$env:TEMP\add-u2-partition.log"
)
$ErrorActionPreference = 'Stop'
$P1Offset = 1MB; $P1Size = 1GB                      # PIBOOT, FAT32
$P2Offset = 1025MB; $P2Size = 2GB                   # the M9 Darwin root, 0xAF
$P3Offset = $P2Offset + $P2Size                     # 3073 MiB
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
	$p3 = $parts | Where-Object PartitionNumber -eq 3
	if ($Rewrite) {
		if ($parts.Count -ne 3 -or $p3.Offset -ne $P3Offset -or $p3.Size -ne $img.Length -or $p3.MbrType -ne 0xAF) { throw 'Refusing rewrite: no partition 3 of exactly the image size' }
	} else {
		if ($parts.Count -ne 2) { throw "Refusing: expected exactly 2 partitions, found $($parts.Count)" }
		if ($d.Size - $P3Offset - 1MB -lt $img.Length) { throw 'Refusing: not enough space after partition 2' }
	}
	"Disk $DiskNumber ($($d.FriendlyName), $size GB)"
	"  partition 1  PIBOOT        1 GiB   kept"
	"  partition 2  Darwin root   2 GiB   kept (hashed before and after)"
	"  partition 3  XNU 26.5 test root, type 0xAF, offset $P3Offset, $sizeMB MiB   $(if ($Rewrite) { 'OVERWRITTEN' } else { 'NEW, in unused space' })"
	if ($Plan) { 'Plan only: nothing was written.'; exit 0 }

	$before = Get-RangeHash $P2Offset $P2Size
	if (-not $Rewrite) {
		$dp = "$env:TEMP\u2-diskpart.txt"
		"select disk $DiskNumber`ncreate partition primary size=$sizeMB offset=$($P3Offset / 1KB) id=af`nexit" | Set-Content -Encoding ascii $dp
		diskpart /s $dp | Out-String | Write-Output
		$parts = @(Get-Partition -DiskNumber $DiskNumber)
		Assert-Existing $parts
		$p3 = $parts | Where-Object PartitionNumber -eq 3
		if ($parts.Count -ne 3 -or -not $p3 -or $p3.Offset -ne $P3Offset -or $p3.Size -ne $img.Length -or $p3.MbrType -ne 0xAF) { throw "partition 3 is not as planned (offset $($p3.Offset), size $($p3.Size), type $($p3.MbrType)); no image written" }
		"Partition 3 created: offset $($p3.Offset), $($p3.Size) bytes"
	}
	# Write, hashing what is read from the image; then compare with what the disk holds.
	$sha = [System.Security.Cryptography.SHA256]::Create()
	$src = [System.IO.File]::OpenRead($img.FullName)
	$dst = New-Object System.IO.FileStream($dev, [System.IO.FileMode]::Open, [System.IO.FileAccess]::ReadWrite, [System.IO.FileShare]::ReadWrite)
	try {
		$dst.Position = $P3Offset
		while (($n = $src.Read($buf, 0, $buf.Length)) -gt 0) { $dst.Write($buf, 0, $n); [void]$sha.TransformBlock($buf, 0, $n, $null, 0) }
		$dst.Flush($true)
		[void]$sha.TransformFinalBlock($buf, 0, 0)
	} finally { $src.Close(); $dst.Close() }
	$want = -join ($sha.Hash | ForEach-Object { $_.ToString('x2') })
	"Wrote $($img.Length) bytes at offset $P3Offset"
	$got = Get-RangeHash $P3Offset $img.Length
	if ($got -ne $want) { throw "verify FAILED: image $want, disk $got" }
	"OK: partition 3 verified, SHA-256 $got"
	if ((Get-RangeHash $P2Offset $P2Size) -ne $before) { throw 'partition 2 CHANGED' }
	"OK: partition 2 unchanged, SHA-256 $before"
} catch {
	"FAILED: $_"
	exit 1
} finally {
	Stop-Transcript | Out-Null
}
