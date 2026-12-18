# Build a single merged image for M5Burner upload (bootloader@0x0 + partitions@0x8000 + app@0x10000)
# Usage: pwsh -File tools\make_m5burner_bin.ps1   (run after `pio run`)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$build = Join-Path $root '.pio\build\cardputer-adv-g850'
$out = Join-Path $root 'docs\m5burner\cardputer-adv-g850-v0.16-merged.bin'
$esptool = (Get-Command esptool -ErrorAction SilentlyContinue).Source
if (-not $esptool) { $esptool = Join-Path (Split-Path (Get-Command pio).Source) 'esptool.exe' }
New-Item -ItemType Directory -Force (Split-Path $out) | Out-Null
& $esptool --chip esp32s3 merge-bin -o $out --flash_mode qio --flash_freq 80m --flash_size 8MB `
    0x0 "$build\bootloader.bin" 0x8000 "$build\partitions.bin" 0x10000 "$build\firmware.bin"
if ($LASTEXITCODE -ne 0) { throw "esptool merge-bin failed" }
Get-Item $out | Select-Object Name, Length
(Get-FileHash $out -Algorithm SHA256).Hash