# SPDX-License-Identifier: BSD-2-Clause
# Read the Pi's serial console from Windows and save it under tests\hw\logs\.
#   powershell -File tests\hw\serial-read.ps1 -Port COM3 [-Seconds 10] [-Send ENTER,"uname -a"] [-AfterSend 6]
# Listens for -Seconds, then types each -Send line (with Enter) and listens -AfterSend
# seconds after each. 115200 8N1, no flow control (docs/hw/serial-console.md).
param(
	[Parameter(Mandatory)] [string] $Port,
	[int] $Seconds = 10,
	[string[]] $Send = @(),
	[int] $AfterSend = 6
)
$ErrorActionPreference = 'Stop'
$logDir = Join-Path $PSScriptRoot 'logs'
New-Item -ItemType Directory -Force $logDir | Out-Null
$log = Join-Path $logDir ("serial-{0:yyyyMMddTHHmmss}.log" -f (Get-Date).ToUniversalTime())

$sp = New-Object System.IO.Ports.SerialPort $Port, 115200, ([System.IO.Ports.Parity]::None), 8, ([System.IO.Ports.StopBits]::One)
$sp.Handshake = [System.IO.Ports.Handshake]::None
$sp.Encoding = [System.Text.Encoding]::GetEncoding(28591)   # bytes 1:1, so garbage stays visible
$sp.ReadTimeout = 200
$sp.Open()
$buf = New-Object System.Text.StringBuilder
function Drain([int] $secs) {
	$end = (Get-Date).AddSeconds($secs)
	while ((Get-Date) -lt $end) {
		$chunk = $sp.ReadExisting()
		if ($chunk) { [void]$buf.Append($chunk) } else { Start-Sleep -Milliseconds 100 }
	}
}
try {
	Drain $Seconds
	foreach ($line in $Send) {
		if ($line -eq 'ENTER') { $line = '' }          # -Send ENTER: just press Enter
		[void]$buf.Append("`n<<< sent: '$line' >>>`n")
		$sp.Write($line + "`r")
		Drain $AfterSend
	}
} finally {
	$sp.Close()
}
$text = $buf.ToString()
Set-Content -Path $log -Value $text -Encoding UTF8
"---- $($text.Length) characters, saved to tests\hw\logs\$(Split-Path $log -Leaf)"
$text
