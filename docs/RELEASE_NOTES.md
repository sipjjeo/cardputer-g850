# 🕹️ Cardputer ADV × SHARP PC-G850 Firmware v0.18

> **This release ships ONLY the Cardputer ADV firmware `cardputer-adv-g850-v0.18.bin` — no ROM files included.** 🚫📼
> SHARP PC-G850 series ROMs are copyrighted. Dump your own ROM from a device you legally own and put it in the microSD root as `G850.ROM`.

## ✨ What's new in fw0.18 — LCD scaling + anti-aliased dot rendering

- 🔍 **Three real LCD scale modes** on the 240×135 panel (144×48 dot matrix): `FIT 5:3` = 240×80 full width @ (0,26) · `FIT 3:2` = 216×72 with complete bevel @ (12,30) · `1X PIXEL` = 144×48 true 1:1 @ (48,42). In fw0.17 both modes collapsed to 1×; now `Fn+Space`, `DISPLAY → LCD SCALE`, and serial `v` really change the viewport, and the DISPLAY page prints the live `VIEWPORT: 144X48 @ 1.7X (0,26)` line.
- 🪄 **Area-coverage anti-aliasing** for the fractional modes: every destination pixel is the area-weighted coverage of the source dots it spans (≤ 2×2 source dots, 1/256 fixed-point weights), blended between `lcdBg` and `lcdFg` through a 256-level LUT. Glyph strokes stay even and diagonals turn smooth instead of the 2-2-1 nearest-neighbour staircase; `1X PIXEL` stays exact point-to-point.
- 🧱 **Bevel & stripes follow the viewport**: the plastic light/dark bevel and dark inner frame are drawn around the scaled rect (side bevels clipped automatically in full-width mode); scanline stripes map per source column so they stay uniform at any scale.
- 💾 **NVS `cfgver=3`**: migration from v0.17 (`cfgver 2`): `scale=1` (1:1 PX) → `2` (1X PIXEL), everything else → `0` (FIT 5:3); fw ≤ 0.16 `view` still maps to FIT 5:3.
- ✅ Verified on real hardware (COM8, ST7789V2): all three modes captured pixel-exact from the live framebuffer, `q` self-check reports the expected viewport geometry, `z` buffer-order self-test still passes.
- 🩹 Includes fw0.17.1 fixes from the previous build tag: `fbStore/fbLoad` byte-order (green/purple noise on real panel), `txWriteAll` 64-byte chunked TX ring handling, `z` buffer self-test.
- Carry-over from fw0.17: new three-band 240×135 host UI aligned with PockEmul Zero v0.8.0, 9-item ROOT menu, 6 themes × 3 plastics, SPEED/AUDIO/DEVICES/SYSTEM/ABOUT pages, ERROR 10 rescue, SD ROM import, SIO bridge.

---
# 🕹️ Cardputer ADV × SHARP PC-G850 Firmware v0.17 (previous)

> **This release ships ONLY the Cardputer ADV firmware `cardputer-adv-g850-v0.17.bin` — no ROM files included.** 🚫📼
> SHARP PC-G850 series ROMs are copyrighted. Dump your own ROM from a device you legally own and put it in the microSD root as `G850.ROM`.

## ✨ What's new in fw0.17 — host UI re-aligned with PockEmul Zero v0.8.0

- 🖼️ **New 240×135 three-band host UI**: 14px top bar (signal dot / `G850V` tag / BASIC-RUN-PRO-TEXT-CASL chip / centered `MENU` badge / real-speed readout / battery %) · 102px LCD viewport · 16px legend bar. Same 5×7 pixel font, same LCG plastic-grain backdrop, same layout grid as the Zero v0.8.0 app.
- 🗂️ **9-item ROOT menu** with live description pane: `MACHINE` `THEME` `DISPLAY` `KEYMAP` `SPEED` `AUDIO` `DEVICES` `SYSTEM` `ABOUT` — including MACHINE list (1 PORTED, 6 × `- SOON`) → MACHINE DETAIL → SWITCH/REBOOT confirm dialog → ROM NOT FOUND guide page (`R` = rescan SD card).
- 🎨 **6 screen themes × 3 plastic finishes** (same values as Zero): `PHOSPHOR / AMBER / ICE / VIOLET / CRIMSON / MONO` × `GRAPHITE / BEIGE / SMOKE`, live preview while moving focus in THEME.
- ⚙️ **DISPLAY page**: integer `LCD SCALE` (`FIT INT` ↔ `1:1 PX`, both 1× on ADV — the old ×1.667 fractional FIT mode is removed), `LCD STRIPES` scanlines, `GRID 8PX` debug overlay.
- ⏱️ **SPEED page**: `1.00X / 1.50X / 2.00X / 3.00X / 5.00X` pacing targets + `PAUSE`; top bar always shows the measured speed. Note: ADV has no PSRAM and the emulator tops out around ~0.8× real time, so 2.00X–5.00X are all hardware-limited; only 1.00X and PAUSE throttle.
- 🔊 **AUDIO page** (MUTE / VOLUME 0–10 / BEEP SOUND) and 🔌 **DEVICES page** (SIO LINK, SIO BAUD 1200/2400/4800/9600; CE-126P printer & CE-152 tape show `SOON`).
- 🛠️ **SYSTEM page** (SOFT RESET hot, KEY LOCKS RELEASED, CONFIG SAVED, REBOOT DEVICE? with default `NO`) and **ABOUT page** (FW/CFGVER, machine, ROM size/banks/hash, speed/FPS/BAT/HEAP).
- 📋 **Dialogs & toasts**: `SWITCH MACHINE` confirm (default `CANCEL`), reboot confirm (default `NO`), toast messages for every action.
- ⌨️ **New host shortcuts**: hold `ESC` **700 ms** (any page, progress bar in legend bar) = open/close menu; `Fn+Enter` = toggle menu; `Fn+Space` = cycle LCD scale; `Fn+Shift` = next theme; in menu `Fn+; , . /` = arrows, `Enter` = OK, tap `ESC` = back. G850 key mapping (82 keys, base + Fn layer) unchanged.
- 💾 **Settings in NVS `g850` `cfgver=2`**: `theme plastic scale speed volume stripes grid paused muted beep baud`; automatic migration from fw0.16 (`view` → `FIT INT`).
- 🧪 **Host-side pixel verification**: firmware rendering code compiled with stub HAL and pixel-compared against the design prototype (same font/state) across 15 pages + 6×3 theme/plastic + stripes/grid — identical apart from RGB565 quantization (≤7/255).
- 🛠️ **Serial debug** (115200): `m` menu, `d` cycle menu pages, `c` true-color grab (`SHOTC2 240 135 RGB565LE` + 64800 raw bytes), `s` 1-bit grab, `k`+byte key inject, `t/v/p/x/g` theme/scale/plastic/stripes/grid, `b` benchmark, `W` ROM upload.
- Preserved: ERROR 10 rescue (Enter → auto CLS, legend `ERROR  PRESS ENTER TO CLEAR`), SD ROM import (`/G850.ROM`, `/PC-G850V.ROM`, `/G850/`), SIO bridge (EXT 14P: TX G13 / RX G15), buzzer.

## 📦 Flashing

- **Cardputer ADV already flashed with this project (bootloader + partition table present)**:
  ```bash
  esptool --chip esp32s3 write_flash 0x10000 cardputer-adv-g850-v0.17.bin
  ```
- **Brand-new device / full flash from scratch**: clone the repo and run `pio run -t upload` with PlatformIO (writes bootloader, partition table and firmware together).
- Partition table for 8 MB flash: `nvs 0x9000/0x5000`, `otadata 0xe000/0x2000`, `app0 0x10000/0x400000`, `g850rom 0x410000/0x60000`, `storage 0x470000/0x390000`.

## 🔑 Quick start

- First boot shows `MEMORY CLEAR O.K.? (Y/N)`: press `Y`, then SPACE to enter RUN mode.
- Load a ROM: copy `G850.ROM` to the microSD root → hold `ESC` 700 ms → `MACHINE` → Enter → `PC-G850V` → Enter → `R` rescan on the ROM guide page.
- Theme: `Fn + Aa` cycles, or ROOT → THEME. LCD scale: `Fn + Space`.
- On real ROMs, `BEEP` without arguments always triggers `ERROR 10` in RUN mode (the real machine ignores keys until CLS too). After the error, just press ENTER to clear and recover.

## ⚖️ License & Credits

- Released under **GPL-2.0-or-later**; see `LICENSE` and `THIRD_PARTY_NOTICES.md` in the repository.
- Emulator core: [litchi-gh/pc-g850_emulator_pockecom](https://github.com/litchi-gh/pc-g850_emulator_pockecom); Z80: [superzazu/z80](https://github.com/superzazu/z80) (MIT).
- **ROMs are NOT included in this release or repository**; SHARP retains all ROM copyrights 📼
- Design reference: PockEmul Zero v0.8.0 (`pockemul-zero-v0.8.0`).