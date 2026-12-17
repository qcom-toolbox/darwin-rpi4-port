# Live serial terminal for the Pi's console, in its own window.
#   powershell -NoExit -ExecutionPolicy Bypass -File tests\hw\serial-live.ps1 -Port COM3
# Shows everything the Pi sends as it arrives, sends what you type (Enter = CR), and appends
# it all to tests\hw\logs\live-<UTC time>.log so it can be read while the window holds the port.
# 115200 8N1, no flow control. Close the window (or Ctrl+C) to release the port.
param([string] $Port = 'COM3', [int] $Baud = 115200)
$ErrorActionPreference = 'Stop'
$logDir = Join-Path $PSScriptRoot 'logs'
New-Item -ItemType Directory -Force $logDir | Out-Null
$log = Join-Path $logDir ("live-{0:yyyyMMddTHHmmss}.log" -f (Get-Date).ToUniversalTime())
$Host.UI.RawUI.WindowTitle = "Pi 4 serial console - $Port $Baud 8N1 (log: $(Split-Path $log -Leaf))"

$sp = New-Object System.IO.Ports.SerialPort $Port, $Baud, ([System.IO.Ports.Parity]::None), 8, ([System.IO.Ports.StopBits]::One)
$sp.Handshake = [System.IO.Ports.Handshake]::None
$sp.Encoding = [System.Text.Encoding]::GetEncoding(28591)
$sp.Open()
$w = New-Object System.IO.StreamWriter($log, $true, [System.Text.Encoding]::UTF8)
$w.AutoFlush = $true
Write-Host "Connected to $Port at $Baud 8N1. Logging to $log" -ForegroundColor Green
Write-Host "Type to send to the Pi; close this window to stop." -ForegroundColor Green
$w.WriteLine("=== opened $Port $(Get-Date -Format o)")
try {
	while ($true) {
		$data = $sp.ReadExisting()
		if ($data) {
			Write-Host -NoNewline $data
			$w.Write($data)
		}
		while ([Console]::KeyAvailable) {
			$k = [Console]::ReadKey($true)
			if ($k.Key -eq 'Enter') { $sp.Write("`r") }
			elseif ($k.KeyChar -ne [char]0) { $sp.Write([string]$k.KeyChar) }
		}
		if (-not $data) { Start-Sleep -Milliseconds 20 }
	}
} finally {
	$w.WriteLine("`n=== closed $(Get-Date -Format o)")
	$w.Close()
	$sp.Close()
}
