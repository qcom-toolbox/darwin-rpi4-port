# SPDX-License-Identifier: BSD-2-Clause
# M9: add the HFS+ root partition to the Pi's USB drive WITHOUT touching its boot partition.
# Creates MBR partition 2 (type 0xAF, which the kernel maps to Content "Apple_HFS") in the
# drive's free space, the size of the image, writes the image into it raw, and verifies the
# written bytes by SHA-256. Needs an elevated PowerShell (raw disk access).
#
#   powershell -ExecutionPolicy Bypass -File build\prepare-m9-partition.ps1 -DiskNumber 4 `
#       -ExpectName ASM1153E -ExpectSizeGB 111.8 -Image out\m9-hw-root.hfs
#
# Refuses unless: the disk is the expected USB disk (name, size, not boot/system), it is MBR,
# it has exactly one partition (FAT32, label PIBOOT, 1 GiB), and the free space fits the image.
param(
	[Parameter(Mandatory)] [int] $DiskNumber,
	[Parameter(Mandatory)] [string] $ExpectName,
	[Parameter(Mandatory)] [double] $ExpectSizeGB,
	[Parameter(Mandatory)] [string] $Image,
	[string] $Log = "$env:TEMP\prepare-m9-partition.log",
	# Only re-check an existing partition 2 against the image (no partitioning, no writes).
	[switch] $VerifyOnly,
	# Overwrite the existing type 0xAF partition 2 with a new image of the same size
	# (replaces the root file system on it; partition 1 is not touched).
	[switch] $Rewrite
)
$ErrorActionPreference = 'Stop'
Start-Transcript -Path $Log -Force | Out-Null
try {
	$img = Get-Item $Image
	if ($img.Length % 1MB -ne 0) { throw "image size $($img.Length) is not a whole number of MiB" }
	$sizeMB = [int]($img.Length / 1MB)

	$d = Get-Disk -Number $DiskNumber
	$size = [math]::Round($d.Size / 1GB, 1)
	if ($d.FriendlyName -notmatch [regex]::Escape($ExpectName) -or $d.BusType -ne 'USB' -or $d.IsBoot -or $d.IsSystem -or $size -ne $ExpectSizeGB) {
		throw "Refusing: disk $DiskNumber is '$($d.FriendlyName)' bus=$($d.BusType) boot=$($d.IsBoot) system=$($d.IsSystem) $size GB"
	}
	if ($d.PartitionStyle -ne 'MBR') { throw "Refusing: disk is $($d.PartitionStyle), not MBR" }
	$dev = "\\.\PhysicalDrive$DiskNumber"
	$buf = New-Object byte[] (4MB)
	if ($VerifyOnly) {
		$p2 = Get-Partition -DiskNumber $DiskNumber | Where-Object PartitionNumber -eq 2
		if (-not $p2 -or $p2.MbrType -ne 0xAF -or $p2.Size -lt $img.Length) { throw "no type 0xAF partition 2 large enough to verify" }
		"Verify only: partition 2 at offset $($p2.Offset), $($p2.Size) bytes"
	} elseif ($Rewrite) {
		$parts = @(Get-Partition -DiskNumber $DiskNumber)
		$p1 = $parts | Where-Object PartitionNumber -eq 1; $v1 = $p1 | Get-Volume
		$p2 = $parts | Where-Object PartitionNumber -eq 2
		if ($parts.Count -ne 2 -or $v1.FileSystemLabel -ne 'PIBOOT' -or -not $p2 -or $p2.MbrType -ne 0xAF -or $p2.Size -ne $img.Length) {
			throw "Refusing rewrite: expected PIBOOT + a type 0xAF partition 2 of exactly $($img.Length) bytes"
		}
		"Rewrite: partition 2 at offset $($p2.Offset), $($p2.Size) bytes"
		$src = [System.IO.File]::OpenRead($img.FullName)
		$dst = New-Object System.IO.FileStream($dev, [System.IO.FileMode]::Open, [System.IO.FileAccess]::ReadWrite, [System.IO.FileShare]::ReadWrite)
		try {
			$dst.Position = $p2.Offset
			while (($n = $src.Read($buf, 0, $buf.Length)) -gt 0) { $dst.Write($buf, 0, $n) }
			$dst.Flush()
		} finally { $src.Close(); $dst.Close() }
		"Wrote $($img.Length) bytes at offset $($p2.Offset)"
	} else {
	$parts = @(Get-Partition -DiskNumber $DiskNumber)
	if ($parts.Count -ne 1) { throw "Refusing: expected exactly 1 partition, found $($parts.Count)" }
	$p1 = $parts[0]; $v1 = $p1 | Get-Volume
	if ($v1.FileSystemLabel -ne 'PIBOOT' -or $v1.FileSystem -ne 'FAT32' -or $p1.Size -ne 1GB) {
		throw "Refusing: partition 1 is not the 1 GiB FAT32 PIBOOT partition"
	}
	if ($d.LargestFreeExtent -lt $img.Length) { throw "Refusing: largest free extent $($d.LargestFreeExtent) < image $($img.Length)" }
	"Disk $DiskNumber ($($d.FriendlyName), $size GB): adding a $sizeMB MiB type 0xAF partition after PIBOOT"

	# diskpart can set an arbitrary MBR type (id=af); New-Partition cannot.
	$dp = "$env:TEMP\m9-diskpart.txt"
	"select disk $DiskNumber`ncreate partition primary size=$sizeMB id=af`nexit" | Set-Content -Encoding ascii $dp
	diskpart /s $dp | Out-String | Write-Output
	$p2 = Get-Partition -DiskNumber $DiskNumber | Where-Object PartitionNumber -eq 2
	if (-not $p2) { throw "partition 2 was not created" }
	if ($p2.Size -lt $img.Length) { throw "partition 2 is smaller than the image" }
	"Partition 2: offset $($p2.Offset) size $($p2.Size) MbrType $($p2.MbrType)"
	if ($p2.MbrType -ne 0xAF) { throw "partition 2 type is $($p2.MbrType), not 0xAF (175)" }

	# Raw write of the image into partition 2 through the physical drive.
	$src = [System.IO.File]::OpenRead($img.FullName)
	$dst = New-Object System.IO.FileStream($dev, [System.IO.FileMode]::Open, [System.IO.FileAccess]::ReadWrite, [System.IO.FileShare]::ReadWrite)
	try {
		$dst.Position = $p2.Offset
		while (($n = $src.Read($buf, 0, $buf.Length)) -gt 0) { $dst.Write($buf, 0, $n) }
		$dst.Flush()
	} finally { $src.Close(); $dst.Close() }
	"Wrote $($img.Length) bytes at offset $($p2.Offset)"
	}

	# Verify: SHA-256 of the image vs. the same number of bytes read back from the partition.
	$sha = [System.Security.Cryptography.SHA256]::Create()
	$rd = New-Object System.IO.FileStream($dev, [System.IO.FileMode]::Open, [System.IO.FileAccess]::Read, [System.IO.FileShare]::ReadWrite)
	try {
		$rd.Position = $p2.Offset
		$left = $img.Length
		while ($left -gt 0) {
			# [long] on both sides: Min(int, long) picks the Int32 overload and overflows at 2 GiB.
			$n = $rd.Read($buf, 0, [int][math]::Min([long]$buf.Length, [long]$left))
			if ($n -le 0) { throw "short read" }
			[void]$sha.TransformBlock($buf, 0, $n, $null, 0); $left -= $n
		}
		[void]$sha.TransformFinalBlock($buf, 0, 0)
	} finally { $rd.Close() }
	$got = -join ($sha.Hash | ForEach-Object { $_.ToString('x2') })
	$want = (Get-FileHash -Algorithm SHA256 $img.FullName).Hash.ToLower()
	if ($got -ne $want) { throw "verify FAILED: image $want, disk $got" }
	"OK: verified SHA-256 $got"
} catch {
	"FAILED: $_"
	exit 1
} finally {
	Stop-Transcript | Out-Null
}
