# 🕹️ Cardputer ADV × SHARP PC-G850 Firmware v0.16

> **This release ships ONLY the Cardputer ADV firmware `cardputer-adv-g850-v0.16.bin` — no ROM files included.** 🚫📼
> SHARP PC-G850 series ROMs are copyrighted. Dump your own ROM from a device you legally own and put it in the microSD root as `G850.ROM`.

## ✨ What's new in fw0.16

- 🎨 **6 switchable themes**: `PHOSPHOR` (default) / `AMBER` / `ICE` / `VIOLET` / `CRIMSON` / `MONO`. Cycle with `Fn + Aa` on the main screen or press `T` in the host menu; saved to NVS automatically.
- 📟 **Top & bottom HUD dashboard**: big mode badge (RUN/PRO/TEXT/CASL), live speed `x.xxX`, battery voltage + 5-bar gauge, 17 G850 status indicators.
- 🚨 **ERROR rescue**: on the ROM's error screen, press ENTER once more to auto-CLS and recover; the bottom bar blinks `ERROR > PRESS ENTER TO CLEAR` (fixes the classic `BEEP` → `ERROR 10` lock-up in RUN mode).
- ⌨️ **Complete 82-key mapping**: Cardputer ADV 56-key TCA8418 keyboard, base layer + `Fn` layer; arrow keys, CLS, OFF and scientific keys all covered.
- 🛠️ **Host menu**: long-press `ESC` for 900 ms (FILES / ROM / SIO / MON / AUDIO / SYS); `Fn + Space` cycles view (FULL 1:1 / HOST UI / FIT).
- 🔊 **Buzzer**: G850 BEEP pin → M5.Speaker; `BEEP 3` really beeps.
- 💾 **ROM import from SD**: put `G850.ROM` in the microSD root and flash it into the `g850rom` partition from menu `1 FILES` (XIP mapping, no PSRAM needed).
- 📡 **SIO bridge**: EXT 14P (G13 TX / G15 RX, 1200 8N1) plus serial debug commands (`m` menu, `c` true-color screenshot, `k` key injection, `t` theme, `v` view, `W` upload ROM).

## 📦 Flashing

- **Cardputer ADV already flashed with this project (bootloader + partition table present)**:
  ```bash
  esptool --chip esp32s3 write_flash 0x10000 cardputer-adv-g850-v0.16.bin
  ```
- **Brand-new device / full flash from scratch**: clone the repo and run `pio run -t upload` with PlatformIO (writes bootloader, partition table and firmware together).
- Partition table for 8 MB flash: `nvs 0x9000/0x5000`, `otadata 0xe000/0x2000`, `app0 0x10000/0x400000`, `g850rom 0x410000/0x60000`, `storage 0x470000/0x390000`.

## 🔑 Quick start

- First boot shows `MEMORY CLEAR O.K.? (Y/N)`: press `Y`, then SPACE to enter RUN mode.
- Load a ROM: copy `G850.ROM` to the microSD root → long-press `ESC` for the menu → `1 FILES` → `Enter`.
- Themes: `Fn + Aa` cycles; view: `Fn + Space` cycles.
- On real ROMs, `BEEP` without arguments always triggers `ERROR 10` in RUN mode (the real machine ignores keys until CLS too). After the error, just press ENTER to clear and recover.

## ⚖️ License & Credits

- Released under **GPL-2.0-or-later**; see `LICENSE` and `THIRD_PARTY_NOTICES.md` in the repository.
- Emulator core: [litchi-gh/pc-g850_emulator_pockecom](https://github.com/litchi-gh/pc-g850_emulator_pockecom); Z80: [superzazu/z80](https://github.com/superzazu/z80) (MIT).
- **ROMs are NOT included in this release or repository**; SHARP retains all ROM copyrights 📼
- M5Burner upload package (cover art, merged bin, description): see [`docs/m5burner/UPLOAD_KIT.md`](https://github.com/sipjjeo/cardputer-adv-g850/blob/main/docs/m5burner/UPLOAD_KIT.md).