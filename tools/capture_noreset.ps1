param(
    [string]$Port = 'COM8',
    [string]$Cmd = 's',
    [string]$Out = '',
    [int]$WaitMs = 3000,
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
    if ($sb.Length -gt 8200 -and $sb.ToString().Contains('SHOT ')) { break }
    Start-Sleep -Milliseconds 10
}
$txt = $sb.ToString()
if ($Out) { Set-Content -LiteralPath $Out -Value $txt -NoNewline }
try { $sp.Close() } catch {}
$tail = (($pre -split "`n" | Where-Object { $_.Trim() } | Select-Object -Last 3) -join ' | ')
$boot = ($txt.Contains('BOOT') -or $txt.Contains('fw0.13') -or $txt.Contains('heap=')) -and $pre -notmatch 'STAT'
Write-Output "captured=$($txt.Length) hasSHOT=$($txt.Contains('SHOT ')) preTail=$tail"
Write-Output ("first200=" + ($txt.Substring(0, [Math]::Min(200, $txt.Length)) -replace "`r?`n", ' / '))