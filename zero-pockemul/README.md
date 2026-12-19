# PockEmul G850V for M5Stack Cardputer Zero (pockemul-zero)

`zero-pockemul/` is a native Linux aarch64 app for **M5Stack Cardputer Zero**
(CM0 / RP3A0, 320×170 ST7789V fbdev, TCA8418 keyboard, launched from **APPLaunch**).
It ports the **SHARP PC-G850V machine core from PockEmul** (Qt-free rewrite of the
machine/CPU-controller/LCD layers) onto the existing Cardputer Zero emulator UI shell.

This directory lives on the `pockemul-zero` branch; the ESP32 firmware and the
`zero/` Linux app stay untouched.

## What was ported from PockEmul

| PockEmul source | Ported into | Notes |
|---|---|---|
| `src/machine/sharp/g850v.cpp` — ports, memory banking (`Mem_Mirror`), keyboard strobe matrix (`getKey`), IA/KON/1 s interrupts, 11-pin connector registers | `src/core/g850.cpp` | Re-implemented without Qt; memory is a flat 0x60000 image like PockEmul `mem[]` |
| `src/cpu/sed1560.cpp/.h` — SED1560 LCD controller | `src/core/g850.cpp` | Command decode, write/read/RMW/End, status register, display start line, reverse/all-on/electrical control |
| `src/lcd/Lcdc_g850.cpp` — 144×48 pixel mapping + 17 status symbols | `src/core/g850.cpp` | `computeSL` rotation, symbols in column 0x90 |
| `resources/G850V/base.bin` layout | `src/core/g850.cpp` (`kBaseBin`) | Cold boot stub at 0x0000 → ROM bank 0 0xBFF4, same as PockEmul `Cg850v::Reset()` |

Not reused: PockEmul's Qt front-end and its `cpu/z80.cpp` (tightly coupled to Qt).
The CPU is the repository's existing `src/core/z80.c` (superzazu/z80, MIT, PAGED build).

Kept from the `zero/` shell: `main.cpp` (320×170 fbdev UI, 9-page menu, themes, key
layers, screenshots, selftest), `font5x7.h`, `assets/pockemul-zero.png`, `tools/devssh.py`.

## Peripherals on the PC-G850V 11-pin connector (v0.2.0)

Port 0x1F now carries `key_break_`, `MT_IN` (XIN), `ACK` and `D_IN`; port 0x62 returns
the pocket-pin levels (`pin11vals >> 3 & ~pio8io`). The two PockEmul peripheral devices are
ported Qt-free into `src/core/periph.cpp` and attached to the machine via `PocketBus`:

| PockEmul source | Ported into | Notes |
|---|---|---|
| `src/machine/sharp/Ce126.cpp` — CE-126P printer / plotter / RMT switch | `src/core/periph.cpp` (`Ce126`) | Device codes 0x0F/0x20/0x21/0x45/0xFF, LSB-first BUSY/ACK handshake, 24 (or 16) column ASCII text buffer, `LPRINT` works against the real ROM |
| `src/machine/sharp/ce152.cpp` — CE-152 cassette | `src/core/periph.cpp` (`Ce152`) | 16 kHz mono 8-bit WAV record/play (`recordWav`/`loadWav`/`play`/`stop`/`eject`), PWM tape pulses on XOUT, data from XIN, threshold > 0x10 |

Firmware details:

- `out 0x14` resets the 1 s timer flag, required by the ROM's ACK retry loop (fixed in `g850.cpp`).
- `DEVICES` menu page (9-item ROOT menu): `PAPER VIEW` (CE-126P 5×7 dot-matrix text page
  with scrolling), `PRINTER FEED`, `CLEAR PAPER`, `TAPE FILES` (load `*.wav` from
  `~/.local/share/pockemul-zero/tape/`), `TAPE PLAY/STOP`, `TAPE RECORD` (records to
  `rec_YYYYMMDD_HHMMSS.wav`), `TAPE EJECT`, `RMT SWITCH`.
- Tape files are plain 16 kHz mono 8-bit WAV; a `BSAVE` takes ~25–30 s of emulated time
  (leader delay + PWM), the write completes back at the keyboard prompt.

## Deferred from PockEmul

- PockEmul's other calculator models (this app is PC-G850V only).
- The 1-second timer is a zero-core extension (PockEmul's G850V has no RTC timer); noted as a deviation.

## Layout

```
zero-pockemul/
  Makefile               builds build/native/pockemul-zero or build/arm64/pockemul-zero
  src/main.cpp           device UI shell (adapted from zero/)
  src/font5x7.h
  src/core/g850.h        machine API + debug accessors
  src/core/g850.cpp      PockEmul G850V core port
  src/core/periph.h/.cpp CE-126P printer + CE-152 cassette on the 11-pin bus
  src/core/ce126_font.h  CE-126P 5×7 dot-matrix font for the PAPER VIEW page
  src/core/z80.c, z80.h  superzazu/z80 (MIT)
  assets/pockemul-zero.png   256×256 APPLaunch icon
  tools/devssh.py        SSH/SFTP helper (env CZ_HOST/CZ_USER/CZ_PASS)
  packaging/             .desktop, wrapper, deb builder
```

## Build

```sh
# native x86_64 (headless verification)
make CROSS= BUILD=build/native OUT=build/native/pockemul-zero

# aarch64 cross build (e.g. with zig: pip install ziglang; ZIG=path/to/zig)
make BUILD=build/arm64 OUT=build/arm64/pockemul-zero \
     CC="$ZIG cc -target aarch64-linux-gnu -O2" \
     CXX="$ZIG c++ -target aarch64-linux-gnu -O2"
sh packaging/build_deb.sh build/arm64/pockemul-zero
# -> build/pockemul-zero_0.2.0_arm64.deb
```

Headless checks (real ROM is required, not shipped):

```sh
./build/native/pockemul-zero --selftest --rom /path/PC-G850V.ROM
./build/native/pockemul-zero --fb none --rom /path/PC-G850V.ROM --run-ms 600 --out frame.png
```

## Package layout (arm64 .deb)

```
/usr/share/APPLaunch/applications/pockemul-zero.desktop   Name=PockEmul G850V, Exec=bin/run-pockemul-zero
/usr/share/APPLaunch/bin/pockemul-zero                    aarch64 ELF
/usr/share/APPLaunch/bin/run-pockemul-zero                wrapper (LF, 755)
/usr/share/APPLaunch/share/images/pockemul-zero.png       256×256 icon
/usr/share/APPLaunch/share/pockemul-zero/ROM/             ROM drop-in folder (ROM not shipped)
```

`postinst` restarts `APPLaunch.service` for the session user (via `runuser`).

## Install on the device

```sh
scp pockemul-zero_0.2.0_arm64.deb <user>@<device>:/tmp/
ssh <user>@<device>
sudo dpkg -i /tmp/pockemul-zero_0.2.0_arm64.deb
```

ROM search order: `~/.local/share/pockemul-zero/` → `/media/*/` (SD card) →
`share/pockemul-zero/ROM/`. Config: `~/.config/pockemul-zero/pockemul-zero.conf`.
ROM images are not included (SHARP copyright).

## Controls

The UI shell's key mapping is the same as `zero/`: base letters/digits, Sym symbol layer,
Fn (F1–F12, arrows, speed/volume/theme shortcuts, KEYMAP/SYSRQ), Alt (G850 function keys
BASIC/TEXT/CLS/2NDF/ANS/CONST/MDF/CAPS/KANA/PI …), Ctrl shortcuts (Enter menu, S screenshot,
R reset, L ROM info, D speed, O mute, X exit). Esc tap = G850 BREAK, Esc hold 700 ms exits
to APPLaunch. `Ctrl+Enter` opens the 9-page menu.

## Verification performed (x86_64 native)

- `--selftest` 48 PASS / 0 failures with a real PC-G850V ROM (360448 B, 22 banks): boot
  prompt `MEMORY CLEAR O.K.? (Y/N)`, Y+Enter → BASIC (`RUN MODE`), menus, themes, key layers.
- Manual emulated-key run with the PockEmul core: `MEMORY CLEAR O.K.? (Y/N)` → Y+Enter →
  `RUN MODE`; typing `PRINT 1+2` with realistic tap timing (≈300 ms per key) echoes
  `PRINT 1+2` and prints the expected result. Very fast scripted taps (40 ms down + 90 ms
  release gap) drop keys — the ROM's own debounce, identical with the old `zero/` core.
- aarch64 ELF built with zig 0.17.1, requires GLIBC ≥ 2.17.
- v0.2.0 peripheral tests: CE-126P protocol unit test (XOUT/ACK/BUSY handshake, device
  codes 0x0F → 0x20, text output, CR/control handling, feed, clearPaper), CE-152 WAV
  record/load/play/eject unit test, and real-ROM end-to-end: `LPRINT 1+2` prints `3.` to
  the CE-126P paper buffer; in PRO mode `10 PRINT 42` / `20 PRINT 99` → `BSAVE` (PWM tape
  written) → `NEW` → tape play → `BLOAD` → `LIST` restores the lines.

## Device verification (Cardputer Zero, live)

- Installed `pockemul-zero_0.2.0_arm64.deb` via `dpkg -i` on the device (hostname
  `CardputerZero`, aarch64, resolved via `cardputerzero.local` on the LAN as 192.168.2.52;
  the old 192.168.50.51 address did not answer). APPLaunch entry `PockEmul G850V` registered
  with icon; ROM copied to `~/.local/share/pockemul-zero/PC-G850V.ROM`.
- `--selftest` on device: ALL PASSED (0 failures) with the real ROM.
- v0.1.0 live run against `/dev/fb0` (320x170 RGB565) with a uinput keyboard emitting the
  TCA8418 driver keycodes: boot shows `MEMORY CLEAR O.K.? (Y/N)` -> Y+Enter -> `RUN MODE >`
  -> `PRINT 1+2` (the `+` via SYM layer placeholder 72) prints `3.` -> `Ctrl+Enter` opens
  the ROOT menu -> Esc tap closes it -> hold Esc (~1 s) shows the exit bar and exits cleanly
  back to APPLaunch (`[pockemul-zero] exit`), APPLaunch restored active.
- v0.2.0 live run (installed 0.2.0 deb, started through the APPLaunch wrapper) with the
  same uinput path, driving the machine keys `Y`, `Enter`, `L`, `P` (keycodes 21, 28, 38,
  25): typing `LPLLP` on the G850V screen confirms the home-row key map
  (`KEY_A..KEY_L` = `A S D F G H J K L`). Then `LPRINT 1+2` + Enter -> the DEVICES page
  reports `CE-126P READY` with `PAPER VIEW 25 BYTES`, and PAPER VIEW shows the printed
  `3.`. `TAPE RECORD` creates and lists `rec_*.wav` (110 KB, 16 kHz mono 8-bit), `TAPE
  FILES` loads it, `TAPE PLAY/STOP` reports `PLAYING`, and a 1 s Esc hold exits cleanly.
  The full record -> eject -> load -> play -> BLOAD round trip is covered by `--selftest`
  on the same real ROM.
- Note for scripted key tests: the uinput device must declare every keycode it emits
  (`UI_SET_KEYBIT`), otherwise the kernel silently drops the event; and the app needs
  ~5 s after exec before it polls the keyboard, so injectors should wait for the main
  loop before tapping keys.
- Captured live frames (320x170): `docs/screenshots/device/dev_1_boot.png` ...
  `dev_6_exit_progress.png` (v0.1.0), and `v2_0_keyboard_LP.png`,
  `v2_1_basic_lprint.png`, `v2_2_devices_menu.png`, `v2_3_paper_print3.png`,
  `v2_4_tape_recording.png`, `v2_5_tape_files.png`, `v2_6_tape_playing.png`,
  `v2_7_exit_bar.png` (v0.2.0).

## License

GPL-2.0-or-later (repository license). PockEmul attribution in `../THIRD_PARTY_NOTICES.md`.