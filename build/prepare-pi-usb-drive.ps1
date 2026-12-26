# SPDX-License-Identifier: BSD-2-Clause
# Erase one USB drive and give it a single FAT32 boot partition for the Raspberry Pi 4
# (MBR, 1 GiB, active, label PIBOOT). The rest of the drive stays unallocated.
# DESTROYS EVERYTHING ON THE DRIVE. Needs an elevated PowerShell.
#
#   powershell -ExecutionPolicy Bypass -File build\prepare-pi-usb-drive.ps1 -DiskNumber 4 -ExpectName ASM1153E -ExpectSizeGB 111.8
#
# Refuses any disk that is not on the USB bus, is a boot/system disk, or whose name/size do
# not match what the caller expects. Then copy out\pi-boot\* onto the new volume.
param(
	[Parameter(Mandatory)] [int] $DiskNumber,
	[Parameter(Mandatory)] [string] $ExpectName,
	[Parameter(Mandatory)] [double] $ExpectSizeGB,
	[string] $Log = "$env:TEMP\prepare-pi-usb-drive.log"
)
$ErrorActionPreference = 'Stop'
Start-Transcript -Path $Log -Force | Out-Null
try {
	$d = Get-Disk -Number $DiskNumber
	$size = [math]::Round($d.Size / 1GB, 1)
	if ($d.FriendlyName -notmatch [regex]::Escape($ExpectName) -or $d.BusType -ne 'USB' -or $d.IsBoot -or $d.IsSystem -or $size -ne $ExpectSizeGB) {
		throw "Refusing: disk $DiskNumber is '$($d.FriendlyName)' bus=$($d.BusType) boot=$($d.IsBoot) system=$($d.IsSystem) $size GB"
	}
	"Erasing disk $DiskNumber ($($d.FriendlyName), $size GB, serial $($d.SerialNumber))"
	Clear-Disk -Number $DiskNumber -RemoveData -RemoveOEM -Confirm:$false
	Initialize-Disk -Number $DiskNumber -PartitionStyle MBR
	$p = New-Partition -DiskNumber $DiskNumber -Size 1GB -MbrType FAT32 -IsActive -AssignDriveLetter
	Format-Volume -Partition $p -FileSystem FAT32 -NewFileSystemLabel PIBOOT -Confirm:$false -Force | Out-Null
	$p = Get-Partition -DiskNumber $DiskNumber -PartitionNumber $p.PartitionNumber
	"OK: partition $($p.PartitionNumber) letter $($p.DriveLetter) $([math]::Round($p.Size/1MB)) MB MbrType $($p.MbrType) active $($p.IsActive)"
} catch {
	"FAILED: $_"
	exit 1
} finally {
	Stop-Transcript | Out-Null
}
