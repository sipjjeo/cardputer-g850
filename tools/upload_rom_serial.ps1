param(
    [string]$Port = 'COM8',
    [string]$Rom = 'PC-G850V.ROM',
    [int]$Baud = 115200,
    [int]$Block = 4096
)
$ErrorActionPreference = 'Stop'
$bytes = [System.IO.File]::ReadAllBytes($Rom)
"ROM file: $Rom ($($bytes.Length) bytes)"
$sp = [System.IO.Ports.SerialPort]::new($Port, $Baud, 'None', 8, 'One')
$sp.ReadTimeout = 200
$sp.WriteTimeout = 15000
$sp.Open()
Start-Sleep -Milliseconds 200
$log = [System.Text.StringBuilder]::new()
function Drain {
    while ($sp.BytesToRead -gt 0) {
        $s = $sp.ReadExisting()
        [void]$log.Append($s)
        if ($s.IndexOf([char]6) -ge 0) { return $true }
    }
    return $false
}
[void](Drain)
$len = $bytes.Length
$hdr = [byte[]](0x57, ($len -band 0xFF), (($len -shr 8) -band 0xFF), (($len -shr 16) -band 0xFF), (($len -shr 24) -band 0xFF))
$sp.Write($hdr, 0, $hdr.Length)
# wait for the device's READY ACK (it answers with 0x06 after opening /G850.ROM on SD)
$ready = $false
$deadline = (Get-Date).AddSeconds(10)
while (-not $ready -and (Get-Date) -lt $deadline) {
    if ($sp.BytesToRead -gt 0) { $ready = Drain }
    else { Start-Sleep -Milliseconds 2 }
}
if (-not $ready) { $sp.Close(); $log.ToString(); throw 'device did not answer READY' }
$off = 0
$sw = [System.Diagnostics.Stopwatch]::StartNew()
while ($off -lt $len) {
    $n = [Math]::Min($Block, $len - $off)
    $sp.Write($bytes, $off, $n)
    $off += $n
    # wait for device ACK (0x06) for this block, with timeout
    $ack = $false
    $deadline = (Get-Date).AddSeconds(8)
    while (-not $ack -and (Get-Date) -lt $deadline) {
        if ($sp.BytesToRead -gt 0) { $ack = Drain }
        else { Start-Sleep -Milliseconds 2 }
    }
    if (-not $ack) { break }
    if (($off % 32768) -eq 0) { "sent $off / $len  ($([Math]::Round($sw.Elapsed.TotalSeconds,1))s)" }
}
"write loop done at $off / $len in $([Math]::Round($sw.Elapsed.TotalSeconds,1))s, waiting for device..."
$t = Get-Date
while (((Get-Date) - $t).TotalSeconds -lt 12) { [void](Drain); Start-Sleep -Milliseconds 50 }
$sp.Close()
$log.ToString()