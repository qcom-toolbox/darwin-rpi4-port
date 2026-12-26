# SPDX-License-Identifier: BSD-2-Clause
# Live serial terminal for the Pi's console, in its own window.
#   powershell -NoExit -ExecutionPolicy Bypass -File tests\hw\serial-live.ps1 -Port COM3
# Shows everything the Pi sends as it arrives, sends what you type (Enter = CR), and appends
# it all to tests\hw\logs\live-<UTC time>.log so it can be read while the window holds the port.
# 115200 8N1, no flow control. Ctrl+C is sent to the Pi (interrupts the running command);
# Ctrl+] closes the console and releases the port.
param([string] $Port = 'COM3', [int] $Baud = 115200)
$ErrorActionPreference = 'Stop'
$logDir = Join-Path $PSScriptRoot 'logs'
New-Item -ItemType Directory -Force $logDir | Out-Null
$log = Join-Path $logDir ("live-{0:yyyyMMddTHHmmss}.log" -f (Get-Date).ToUniversalTime())
$Host.UI.RawUI.WindowTitle = "Pi 4 serial console - $Port $Baud 8N1 (log: $(Split-Path $log -Leaf))"

$sp = New-Object System.IO.Ports.SerialPort $Port, $Baud, ([System.IO.Ports.Parity]::None), 8, ([System.IO.Ports.StopBits]::One)
$sp.Handshake = [System.IO.Ports.Handshake]::None
$sp.Encoding = [System.Text.Encoding]::GetEncoding(28591)
# The window may be opened before the adapter is plugged in.
if ([System.IO.Ports.SerialPort]::GetPortNames() -notcontains $Port) {
	Write-Host "Waiting for the serial adapter ($Port). Plug it in; this window connects by itself." -ForegroundColor Yellow
	while ([System.IO.Ports.SerialPort]::GetPortNames() -notcontains $Port) { Start-Sleep -Milliseconds 500 }
	Start-Sleep -Seconds 1
}
$sp.Open()
$w = New-Object System.IO.StreamWriter($log, $true, [System.Text.Encoding]::UTF8)
$w.AutoFlush = $true
Write-Host "Connected to $Port at $Baud 8N1. Logging to $log" -ForegroundColor Green
Write-Host "Type to send to the Pi (Ctrl+C goes to the Pi); Ctrl+] closes this console." -ForegroundColor Green
# Without this, Ctrl+C stops this script instead of reaching the Pi's shell.
[Console]::TreatControlCAsInput = $true
$w.WriteLine("=== opened $Port $(Get-Date -Format o)")
try {
	while ($true) {
		$data = $sp.ReadExisting()
		if ($data) {
			# Bell characters go to the log only: Windows Terminal plays a sound for each, and the Pi sends
			# one for every key while its input queue is full.
			Write-Host -NoNewline $data.Replace([string][char]7, '')
			$w.Write($data)
		}
		while ([Console]::KeyAvailable) {
			$k = [Console]::ReadKey($true)
			if ($k.KeyChar -eq [char]0x1d) { return }            # Ctrl+]: close the console
			if ($k.Key -eq 'Enter') { $sp.Write("`r") }
			elseif ($k.KeyChar -ne [char]0) { $sp.Write([string]$k.KeyChar) }
			# Pace pasted text: xnu's built-in console polls the PL011, whose RX FIFO is small;
			# a pasted burst lost its tail on the real Pi 4 (DEVLOG 2026-12-17). ~10 ms per
			# character is like fast typing.
			Start-Sleep -Milliseconds 10
		}
		if (-not $data) { Start-Sleep -Milliseconds 20 }
	}
} finally {
	$w.WriteLine("`n=== closed $(Get-Date -Format o)")
	$w.Close()
	$sp.Close()
}
