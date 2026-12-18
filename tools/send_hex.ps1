param(
    [string]$Port = 'COM8',
    [string]$Hex = '6B07',
    [int]$GapMs = 120,
    [int]$EndWaitMs = 250
)
$ErrorActionPreference = 'Stop'
$sp = [System.IO.Ports.SerialPort]::new($Port, 115200, 'None', 8, 'One')
$sp.DtrEnable = $false
$sp.RtsEnable = $false
try { $sp.Open() } catch { Write-Output "OPENFAIL $($_.Exception.Message)"; exit 2 }
$sp.DtrEnable = $false
$sp.RtsEnable = $false
Start-Sleep -Milliseconds 200
while ($sp.BytesToRead) { [void]$sp.ReadExisting() }
$clean = ($Hex -replace '[^0-9A-Fa-f]', '')
if ($clean.Length % 2 -eq 1) { Write-Output 'BAD HEX'; exit 3 }
$bytes = @()
for ($i = 0; $i -lt $clean.Length; $i += 2) { $bytes += [Convert]::ToByte($clean.Substring($i, 2), 16) }
$i = 0
while ($i -lt $bytes.Count) {
    if ($bytes[$i] -eq 0x6B -and ($i + 1) -lt $bytes.Count) {
        $sp.Write([byte[]]@($bytes[$i], $bytes[$i + 1]), 0, 2)
        $i += 2
    } else {
        $sp.Write([byte[]]@($bytes[$i]), 0, 1)
        $i += 1
    }
    Start-Sleep -Milliseconds $GapMs
    while ($sp.BytesToRead) { [void]$sp.ReadExisting() }
}
Start-Sleep -Milliseconds $EndWaitMs
while ($sp.BytesToRead) { [void]$sp.ReadExisting() }
try { $sp.Close() } catch {}
Write-Output "sent $($bytes.Count) bytes"