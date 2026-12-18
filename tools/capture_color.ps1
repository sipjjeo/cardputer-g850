param(
    [string]$Port = 'COM8',
    [string]$Cmd = 'c',
    [string]$Out = '',
    [int]$WaitMs = 12000,
    [int]$Baud = 115200
)
$ErrorActionPreference = 'Stop'
$sp = [System.IO.Ports.SerialPort]::new($Port, $Baud, 'None', 8, 'One')
$sp.DtrEnable = $false
$sp.RtsEnable = $false
try { $sp.Open() } catch { Write-Output "OPENFAIL $($_.Exception.Message)"; exit 2 }
$sp.DtrEnable = $false
$sp.RtsEnable = $false
Start-Sleep -Milliseconds 250
$pre = ''
while ($sp.BytesToRead) { $pre += $sp.ReadExisting() }
if ($Cmd) { $sp.Write([byte[]]([int][char]$Cmd), 0, 1) }
$sb = [System.Text.StringBuilder]::new()
$sw = [System.Diagnostics.Stopwatch]::StartNew()
while ($sw.ElapsedMilliseconds -lt $WaitMs) {
    if ($sp.BytesToRead -gt 0) { [void]$sb.Append($sp.ReadExisting()) }
    if ($sb.ToString().Contains('ENDC')) { break }
    Start-Sleep -Milliseconds 5
}
$txt = $sb.ToString()
if ($Out) { Set-Content -LiteralPath $Out -Value $txt -NoNewline }
try { $sp.Close() } catch {}
Write-Output "captured=$($txt.Length) hasSHOTC=$($txt.Contains('SHOTC ')) hasENDC=$($txt.Contains('ENDC')) ms=$($sw.ElapsedMilliseconds)"