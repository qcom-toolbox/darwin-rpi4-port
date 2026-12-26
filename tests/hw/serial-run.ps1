# SPDX-License-Identifier: BSD-2-Clause
# Type the lines of a file into the Pi's console, each when the prompt has come back, and log it all.
#   powershell -ExecutionPolicy Bypass -File tests\hw\serial-run.ps1 -InputFile tests\qemu\U3-login-input.txt
# Close serial-live.ps1 first: only one program can hold the port. Lines starting with # are skipped.
param([Parameter(Mandatory)] [string] $InputFile, [string] $Prompt = 'root# ', [int] $LineSeconds = 150, [string] $Port = 'COM3')
$ErrorActionPreference = 'Stop'
$log = Join-Path $PSScriptRoot ("logs\run-{0:yyyyMMddTHHmmss}.log" -f (Get-Date).ToUniversalTime())
$sp = New-Object System.IO.Ports.SerialPort $Port, 115200
$sp.Encoding = [System.Text.Encoding]::GetEncoding(28591)
$sp.Open()
$script:all = ''
function Read-Port { $d = $sp.ReadExisting(); if ($d) { $script:all += $d; [IO.File]::AppendAllText($log, $d) } }
function Send-Line([string] $s) {
	# ~10 ms per character: the console polls a small FIFO (see serial-live.ps1)
	foreach ($c in $s.ToCharArray()) { $sp.Write([string]$c); Start-Sleep -Milliseconds 10; Read-Port }
	$from = $script:all.Length
	$sp.Write("`r")
	$end = (Get-Date).AddSeconds($LineSeconds)
	do { Start-Sleep -Milliseconds 200; Read-Port } while ($script:all.IndexOf($Prompt, $from) -lt 0 -and (Get-Date) -lt $end)
	if ($script:all.IndexOf($Prompt, $from) -lt 0) { "no prompt within $LineSeconds s after: $s" }
}
try {
	Send-Line ([string][char]3 + [char]21)       # Ctrl+C, Ctrl+U: whatever was half typed
	$t0 = Get-Date
	foreach ($l in Get-Content $InputFile) {
		if (-not $l -or $l.StartsWith("#")) { continue }
		Send-Line $l
		"{0,7:n1} s  {1}" -f ((Get-Date) - $t0).TotalSeconds, $l       # PC time at which the prompt was back
	}
	Start-Sleep 1; Read-Port
} finally { $sp.Close() }
"log: $log"
