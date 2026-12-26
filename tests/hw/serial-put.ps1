# SPDX-License-Identifier: BSD-2-Clause
# Send a small file to the Pi through its serial console, without moving the drive: gzip + base64, typed into "cat".
#   powershell -ExecutionPolicy Bypass -File tests\hw\serial-put.ps1 -File userland\gpurun\gpurun -To /tmp/gpurun
# Close serial-live.ps1 first. About 100 characters a second: 6 KB of gzip take a minute and a half. A root shell must
# be waiting at the prompt. The checksum is compared at the end.
param([Parameter(Mandatory)] [string] $File, [Parameter(Mandatory)] [string] $To, [string] $Prompt = 'root# ', [string] $Port = 'COM3')
$ErrorActionPreference = 'Stop'
$bytes = [IO.File]::ReadAllBytes((Resolve-Path $File))
$sum = ([BitConverter]::ToString([Security.Cryptography.SHA256]::Create().ComputeHash($bytes)) -replace '-', '').ToLower()
$packed = New-Object IO.MemoryStream
$zip = New-Object IO.Compression.GZipStream $packed, ([IO.Compression.CompressionLevel]::Optimal)
$zip.Write($bytes, 0, $bytes.Length); $zip.Close()
$text = [Convert]::ToBase64String($packed.ToArray())
$log = Join-Path $PSScriptRoot ("logs\put-{0:yyyyMMddTHHmmss}.log" -f (Get-Date).ToUniversalTime())
$sp = New-Object System.IO.Ports.SerialPort $Port, 115200
$sp.Encoding = [System.Text.Encoding]::GetEncoding(28591)
$sp.Open()
$script:all = ''
function Read-Port { $d = $sp.ReadExisting(); if ($d) { $script:all += $d; [IO.File]::AppendAllText($log, $d) } }
function Send-Text([string] $s) { foreach ($c in $s.ToCharArray()) { $sp.Write([string]$c); Start-Sleep -Milliseconds 10; Read-Port } }
function Wait-For([string] $what, [int] $from, [int] $seconds) {
	$end = (Get-Date).AddSeconds($seconds)
	do { Start-Sleep -Milliseconds 100; Read-Port } while ($script:all.IndexOf($what, $from) -lt 0 -and (Get-Date) -lt $end)
	$script:all.IndexOf($what, $from) -ge 0
}
try {
	Send-Text ([string][char]3 + [char]21 + "`r")
	if (-not (Wait-For $Prompt 0 30)) { throw "no prompt: is a root shell waiting on $Port ?" }
	"{0}: {1} bytes, {2} characters to type, about {3} s" -f $File, $bytes.Length, $text.Length, [int]($text.Length / 90)
	$from = $script:all.Length
	Send-Text "stty -echo; cat > /tmp/put.b64`r"
	Start-Sleep 1
	for ($i = 0; $i -lt $text.Length; $i += 76) { Send-Text ($text.Substring($i, [Math]::Min(76, $text.Length - $i)) + "`r") }
	Send-Text ([string][char]4)
	[void](Wait-For $Prompt $from 30)
	$from = $script:all.Length
	Send-Text "stty echo; base64 -D < /tmp/put.b64 | gunzip > '$To'; chmod 755 '$To'; shasum -a 256 '$To'`r"
	if (Wait-For $sum $from 60) { "arrived whole: $To" } else { "ARRIVED DAMAGED, see the log" }
	[void](Wait-For $Prompt $from 10)
} finally { $sp.Close() }
"log: $log"
