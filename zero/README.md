# PC-G850 for M5Stack Cardputer Zero (g850zero)

Native Linux aarch64 port of the SHARP PC-G850(V) emulator for **M5Stack Cardputer Zero**
(CM0 / RP3A0, 320×170 ST7789V LCD, TCA8418 keyboard), launched from **APPLaunch**.
The UI is a 1:1 implementation of the v0.4 HTML design
(`../docs/cardputer-zero/g850-zero-port-plan.html`): 320×170 RGB565 framebuffer,
plastic panel grain/bevel/shadows, LCD scanline stripes, 6 screen themes + 3 plastic
finishes, and the full 8-page menu system.

No LVGL/SDL — direct `/dev/fbN` (auto-detected, prefers st7789/mipi/panel/dbid, verified
320×170) and raw evdev keyboard input.

> 📖 机型背景与移植原因（PC-G850V 规格、年代谱系、为什么选 Cardputer Zero）：
> [../docs/PC-G850V.md](../docs/PC-G850V.md)

## Layout

```
zero/
  src/main.cpp         UI, menus, input mapping, framebuffer, PNG screenshot, selftest
  src/font5x7.h        5×7 pixel font (from the v0.4 HTML prototype)
  src/core/            PC-G850 machine core (g850.cpp/h, z80.c/h, sio.h) — ESP-free C/C++
  tools/make_icon.py   256×256 icon composer (AI base art + dot-matrix LCD text, Pillow)
  tools/devssh.py      SSH/SFTP helper used during bring-up
  packaging/           .desktop, wrapper, deb builder
  assets/g850zero.png  256×256 APPLaunch icon
  Makefile
```

## Build

Cross (x86_64 Debian/Ubuntu with `g++-aarch64-linux-gnu` + `dpkg-deb`):

```sh
make BUILD=build/arm64 OUT=build/arm64/g850zero
sh packaging/build_deb.sh build/arm64/g850zero
# -> build/g850zero_0.1.0+m5stack7_arm64.deb
```

Native (for headless verification on any Linux):

```sh
make CROSS= BUILD=build/native OUT=build/native/g850zero
./build/native/g850zero --selftest --rom ../PC-G850V.ROM
./build/native/g850zero --fb none --rom ../PC-G850V.ROM --run-ms 600 --out frame.png
./build/native/g850zero --fb none --rom ../PC-G850V.ROM --menu theme --out theme.png
```

CLI flags (useful for verification): `--fb auto|none|<dev>`, `--out file.png|.ppm`,
`--rom PATH`, `--data-dir DIR`, `--conf PATH`, `--evdev PATH`, `--run-ms N`, `--selftest`,
`--no-rom`, `--theme N --plastic N --scale N --stripes 0|1 --grid 0|1 --speed N`,
`--menu root|rom|theme|display|keymap|speed|audio|system|about|quit [--sel N] [--tab N] [--quit-sel N]`.

## Package layout (arm64 .deb)

```
/usr/share/APPLaunch/applications/g850zero.desktop   Name=PC-G850, Exec=bin/run-g850zero
/usr/share/APPLaunch/bin/g850zero                    aarch64 ELF
/usr/share/APPLaunch/bin/run-g850zero                wrapper (LF, 755)
/usr/share/APPLaunch/share/images/g850zero.png       256×256 icon
/usr/share/APPLaunch/share/g850zero/ROM/             ROM drop-in folder (ROM not shipped)
```
`postinst` restarts `APPLaunch.service` for the session user (via `runuser`).

## Install on the device

```sh
scp g850zero_0.1.0+m5stack7_arm64.deb <user>@<device>:/tmp/
ssh <user>@<device>
sudo mkdir -p ~/.local/share/g850zero
# copy a PC-G850 ROM (16 KB aligned, 0x4000..0x60000, e.g. PC-G850V.ROM 360448 bytes)
cp /path/PC-G850V.ROM ~/.local/share/g850zero/
sudo dpkg -i /tmp/g850zero_0.1.0+m5stack7_arm64.deb
# APPLaunch restarts; pick "PC-G850" in the launcher
```
ROM search order: `~/.local/share/g850zero/` → `/media/*/` (SD) → `share/g850zero/ROM/`.
Config is saved to `~/.config/g850zero/g850zero.conf`.

## Controls (Cardputer Zero TCA8418 kernel keymaps)

The Cardputer Zero kernel driver (`m5stack,tca8418c`) already resolves the three
device-tree layers (`linux,keymap` base, `linux,keymap1` Sym, `linux,keymap2` Fn) and
emits final Linux keycodes. The app therefore only needs the base table, plus a
symbol-placeholder table for the Sym layer (detected via `KEY_CD` down/up).

| Layer | Keys |
|---|---|
| Base | A–Z, 1–0, Space, Enter, Backspace, Tab, Shift; Esc tap = G850 BREAK; Esc hold 700 ms = exit to APPLaunch |
| Sym (kernel symbol placeholder code → G850 key) | `!@#$%^&*()` → Shift+Q/P/E/R/T, ^, Shift+Y, keypad \*, keypad `(`, keypad `)`; `~`→Shift+J, `` ` `` unavailable on G850V (toast), `_`→Shift+K, `-`/`+`/`=` native, `[`/`]`/`{`/`}`→Shift+A/S/D/F, `;`→;, `:`→Shift+;, `'`→Shift+U, `"`→Shift+W, `<`→Shift+I, `>`→Shift+O, `\`→Shift+G (ROM shows ¥), `|`→Shift+H, `,`/`.`/`/` native, `?`→Shift+, |
| Fn (kernel final keycode) | Fn+1..0 = F1..F10 (SIN COS TAN LN LOG SQR SQU HAT FE RCP), Fn+O F11 KANA, Fn+P F12 PI, Fn+F/X/Z/C arrows, Fn+Bksp DEL→INSERT, Fn+K HOME→CLS, Fn+N END→BREAK, Fn+W/E theme −/+, Fn+Q pause, Fn+A/S/D mute/vol−/vol+, Fn+U/I bright−/+ (=vol), Fn+H KEYMAP, Fn+J SYSRQ→screenshot, Fn+L/M PAGEUP/PAGEDOWN → speed −/+ |
| Alt | Q BASIC W TEXT E CLS R 2NDF T ANS Y CONST U MDF I CAPS O KANA P PI M MPLUS C RCM D DEG N NPR S INSERT A ASTER Z OFF (double tap) |
| Ctrl | Enter menu · Space scale · T next theme · H help · P pause · S screenshot to `~/Pictures/g850/` · R soft reset · L ROM page · D speed + · O mute · Z release keys · X exit |

Menu: `Ctrl+Enter` opens the ROOT page (ROM FILE / THEME / DISPLAY / KEYMAP / SPEED / AUDIO / SYSTEM / ABOUT).
Up/Down move, Left/Right change, Enter select, Esc back.

Menu note: with the menu open every key is routed to the menu, so the Fn speed/volume
shortcuts apply only on the emulator screen.

## Verification performed (headless, x86_64 native build)

- Real ROM `PC-G850V.ROM` (360448 B, 22 banks) loads and boots: LCD shows `MEMORY CLEAR O.K.? (Y/N)`.
- `--selftest` passes all checks (48 PASS, 0 failures): boot, Y+Enter → BASIC, full menu navigation & live theme/plastic/scale/stripes/speed/volume changes, quit dialog, Esc tap = BREAK, Esc hold 700 ms exit progress, all 36 letter/digit keycodes map to themselves, real Sym placeholder codes, Alt/Fn/Ctrl shortcuts.
- Visual frames checked for boot, ROOT, ROM list, THEME, DISPLAY, KEYMAP, ABOUT, QUIT, SPEED, AUDIO, SYSTEM, amber+beige theme, WIDE scale.
## Device verification (Cardputer Zero, on the local LAN)

- Package `g850zero_0.1.0+m5stack7_arm64.deb` installed via `dpkg -i`; APPLaunch entry `PC-G850` registered with icon.
- `g850zero --selftest` on device: 48 PASS / 0 failures (with an isolated config; the device's own config has non-default theme/scale/stripes so the default-value asserts fail against it, unchanged behaviour).
- Real `/dev/fb0` (320x170 RGB565) live test with uinput keycodes matching the TCA8418 driver (tools/km_uinput.py + tools/km_live_test.py) confirmed: boot → BASIC, `PRINT "!@#$%^&*()"` and `PRINT "[]{}<>_=:,./?|~\¥'"` print correctly via the Sym layer (`KEY_CD` + symbol placeholder codes with G850 Shift wrappers), Fn+M (KEY_PAGEDOWN) speed 2.00X→3.00X, Fn+L (KEY_PAGEUP) back to 2.00X, Ctrl+Enter menu, KEYMAP BASE/SYM/FN/ALT/CTRL tabs render, two ESC taps close the menu, hold ESC 0.95 s exits cleanly, APPLaunch restored.
- Keyboard auto-detection picks `/dev/input/by-path/platform-3f804000.i2c-event` (event3); APPLaunch spawns `bin/run-g850zero` sharing that evdev.
- Not yet verified by hand: physical TCA8418 key presses (verified via its DT keymaps + emulated keycodes), audio/beeper (M4 placeholder).
- Captured real-screen frames live in `docs/screenshots/device/` (`km_*.png` for the keymap run).



