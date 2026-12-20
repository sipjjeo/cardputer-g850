# 🕹️ Cardputer ADV × SHARP PC-G850 Firmware v0.18

> **This release ships ONLY the Cardputer ADV firmware `cardputer-adv-g850-v0.18.bin` — no ROM files included.** 🚫📼
> SHARP PC-G850 series ROMs are copyrighted. Dump your own ROM from a device you legally own and put it in the microSD root as `G850.ROM`.

## ✨ What's new in fw0.18 — LCD scaling + anti-aliased dot rendering

- 🔍 **Three real LCD scale modes** on the 240×135 panel (144×48 dot matrix): `FIT 5:3` = 240×80 full width @ (0,26) · `FIT 3:2` = 216×72 with complete bevel @ (12,30) · `1X PIXEL` = 144×48 true 1:1 @ (48,42). In fw0.17 both modes collapsed to 1×; now `Fn+Space`, `DISPLAY → LCD SCALE`, and serial `v` really change the viewport, and the DISPLAY page prints the live `VIEWPORT: 144X48 @ 1.7X (0,26)` line.
- 🪄 **Area-coverage anti-aliasing** for the fractional modes: every destination pixel is the area-weighted coverage of the source dots it spans (≤ 2×2 source dots, 1/256 fixed-point weights), blended between `lcdBg` and `lcdFg` through a 256-level LUT. Glyph strokes stay even and diagonals turn smooth instead of the 2-2-1 nearest-neighbour staircase; `1X PIXEL` stays exact point-to-point.
- 🧱 **Bevel & stripes follow the viewport**: the plastic light/dark bevel and dark inner frame are drawn around the scaled rect (side bevels clipped automatically in full-width mode); scanline stripes map per source column so they stay uniform at any scale.
- 💾 **NVS `cfgver=3`**: migration from v0.17 (`cfgver 2`): `scale=1` (1:1 PX) → `2` (1X PIXEL), everything else → `0` (FIT 5:3); fw ≤ 0.16 `view` still maps to FIT 5:3.
- ✅ Verified on real hardware (COM8, ST7789V2): all three modes captured pixel-exact from the live framebuffer, `q` self-check reports the expected viewport geometry, `z` buffer-order self-test still passes.
- 🩹 Includes the fw0.17.1 fixes that were not in the v0.17 release asset: `fbStore/fbLoad` byte-order (green/purple noise on the real panel), `txWriteAll` 64-byte chunked TX ring handling, `z` buffer self-test.
- Carry-over from fw0.17: three-band 240×135 host UI aligned with PockEmul Zero v0.8.0, 9-item ROOT menu, 6 themes × 3 plastics, SPEED/AUDIO/DEVICES/SYSTEM/ABOUT pages, ERROR 10 rescue, SD ROM import, SIO bridge.

## 📦 Flashing

- **Cardputer ADV already flashed with this project (bootloader + partition table present)**:
  ```bash
  esptool --chip esp32s3 write_flash 0x10000 cardputer-adv-g850-v0.18.bin
  ```
- **Brand-new device / full flash from scratch**: clone the repo and run `pio run -t upload` with PlatformIO (writes bootloader, partition table and firmware together).
- Partition table for 8 MB flash: `nvs 0x9000/0x5000`, `otadata 0xe000/0x2000`, `app0 0x10000/0x400000`, `g850rom 0x410000/0x60000`, `storage 0x470000/0x390000`.

## 🔑 Quick start

- First boot shows `MEMORY CLEAR O.K.? (Y/N)`: press `Y`, then SPACE to enter RUN mode.
- Load a ROM: copy `G850.ROM` to the microSD root → hold `ESC` 700 ms → `MACHINE` → Enter → `PC-G850V` → Enter → `R` rescan on the ROM guide page.
- Theme: `Fn + Aa` cycles, or ROOT → THEME. LCD scale: `Fn + Space` cycles `FIT 5:3` → `FIT 3:2` → `1X PIXEL`.
- On real ROMs, `BEEP` without arguments always triggers `ERROR 10` in RUN mode (the real machine ignores keys until CLS too). After the error, just press ENTER to clear and recover.

## ⚖️ License & Credits

- Released under **GPL-2.0-or-later**; see `LICENSE` and `THIRD_PARTY_NOTICES.md` in the repository.
- Emulator core: [litchi-gh/pc-g850_emulator_pockecom](https://github.com/litchi-gh/pc-g850_emulator_pockecom); Z80: [superzazu/z80](https://github.com/superzazu/z80) (MIT).
- **ROMs are NOT included in this release or repository**; SHARP retains all ROM copyrights 📼
- Design reference: PockEmul Zero v0.8.0 (`pockemul-zero-v0.8.0`).