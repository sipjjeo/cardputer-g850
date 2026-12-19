# PockEmul Zero for M5Stack Cardputer Zero (pockemul-zero)

<p align="center"><img src="assets/pockemul-zero.png" width="128" alt="PockEmul Zero app icon (PZ pixel LCD + pocket-computer keypad)"></p>

> **v0.8.0** — new **PockEmul Zero** app icon (pixel-dot **PZ** LCD + orange/teal keys),
> pixel-exact **1:1 LCD rendering** (every emulated dot is a uniform N×N block, no fractional
> stretch, no stripes by default) and a PB-1000 preview core.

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

## Multi-machine support (v0.8.0)

The app now boots any implemented machine behind one interface (`src/core/vm.h`,
`pz::Vm`). `MACHINE` is the first item of the ROOT menu (also `Ctrl+L`), following the
machine-select UI design: a list of all models with brand/CPU/status, a detail page
per model, a switch confirm dialog, and a ROM guide page when the chosen machine has
no usable ROM image.

| Machine | Status in v0.8.0 | Core | ROM to place in `~/.local/share/pockemul-zero/` |
|---|---|---|---|
| SHARP PC-G850V | **Active** — original port, unchanged behaviour | `src/core/g850.cpp` | `PC-G850V.ROM` (360448 B, 22 banks) |
| SHARP PC-1500 | **Ported** — boots to `NEW0? :CHECK`, `CL NEW0 <RET>`, `PRINT 1+2` → `3` | `src/core/lh5801.cpp` + `src/core/pc1500.cpp` | `SYS1500.ROM` (16384 B) |
| CANON X-07 | **Ported (v0.4.0)** — boots to `Copyright (c) 1983 by Microsoft & Canon / Bytes free />`, `PRINT 1+2` → `3` | `src/core/x07.cpp` + `src/core/x07char.h` + `src/core/z80.c` | `X-07.ROM` or `rom_xo7.bin` (20480 / 20481 B — the trailing byte of the PockEmul dump is ignored) |
| SHARP PC-1600 | **Ported (v0.5.0)** — boots to `CHECK A`, `CL` clears to the `>` prompt, `PRINT 1+2` → `3` | `src/core/pc1600.cpp` + `src/core/lh5801.cpp` + `src/core/z80.c` | `PC-1600.ROM` (16384 B, copy of `romI-0.bin`) **plus** `romII-0.bin`, `rom3b.bin`, `romIII-3.bin`, `romIV-6.bin`, `rom1500.bin` in the same folder |
| SHARP PC-E500 / E500S | **Ported (v0.6.0)** — boots `S2(CARD):NEW CARD` → PF2 → `S1(MAIN):NEW CARD` → PF1 → `MAIN MENU` → BASIC `>`; `PRINT 3*14` → `42`, `PRINT 3+4` → `7` | `src/core/pce500.cpp` + `sc62015.h` + `sc62015_impl.inc` | `PC-E500.ROM` (262144 B = PockEmul `s3.rom` or `s3-8.3-E500S.rom`) |
| SHARP PC-1211 | **Ported (v0.7.0)** — Tiny Basic interpreter (no CPU ROM dump required), 144×7 single-line LCD, 24 columns; boots to `>` prompt, `PRINT 1+2` → `3.`; `MODE` cycles RUN/PRO/RESERVE/DEF, `10 PRINT 5` in PRO lists as `10:PRINT 5`, `RUN` → `5.` | `src/core/pc1211.cpp` + `pc1211_tb.h/.cpp` + `pc1211_font.h` + `qtc.h` | `char-1211.rom` (15340 B, PockEmul `resources/pc1211/char-1211.rom`) |
| CASIO PB-1000 | **Preview (v0.8.0, WIP)** — HD61700 CPU (`hd61700.cpp`) + HD44352 LCD controller (`hd44352.cpp`) + `pb1000.cpp` ported; ROM set loads (`rom0.bin` 6144 B + `rom1.bin` 32768 B + `chr.bin` 2048 B), key [F] mapped; **power-on screen is still garbled — not usable yet** (tracked in `docs/ROADMAP-OTHER-MODELS.md`) | `src/core/pb1000.cpp`, `hd61700.*`, `hd44352.*` | `rom0.bin`, `rom1.bin`, `chr.bin` |

## Pixel-exact LCD rendering (v0.8.0)

The emulated LCD is a 1-bit dot matrix (e.g. PC-G850V 144×48, PC-1600 156×32, PC-E500 240×32,
PC-1211 144×7). v0.8.0 makes every viewport mode **1:1 pixel-exact**:

| Mode (MENU → DISPLAY → LCD SCALE) | Rule | Examples |
|---|---|---|
| `FIT INT` (default) | largest integer scale that fits the 288×96 bezel viewport, centred | G850V 144×48 → 2× (288×96); PC-1600 156×32 → 1×; PC-E500 240×32 → 1×; PC-1211 144×7 → 2× |
| `WIDE INT` | largest integer scale across the full 320 px width (320×107 viewport) | PC-1600 156×32 → 2× (312×64); G850V → 2×; PC-E500 240×32 → 1× |
| `1:1 PX` | native dot-for-dot (scale 1) in a panel sized to the active LCD and centred | G850V 144×48, PC-E500 240×32, PB-1000 192×32 … |

- Every emulated dot becomes a uniform `sc × sc` block of physical pixels (nearest-neighbour
  integer replication only: no fractional stretch, no filtering, no rounding jitter), so glyph
  strokes keep an even thickness instead of alternating 1 px / 2 px jagged edges.
- `LCD STRIPES` (scanline overlay) now defaults to **OFF**; `GRID 10PX` stays OFF.
- Existing configs from older versions are migrated once (`cfgver=2` in
  `pockemul-zero.conf`): a saved fractional `scale=1` and `stripes=1` are reset to the
  pixel-exact defaults, and the bezel background is rebuilt whenever the scale mode or active
  LCD size changes.
- Verified on device v0.8.0: the 320×170 framebuffer has 0 non-uniform LCD dot cells for
  PC-1600 (WIDE INT 2×), G850V (FIT INT 2×), PC-1211 (FIT INT 2×), PC-1600 (FIT INT 1×) and
  PC-E500 (FIT INT 1×); `--selftest` adds 10 PXSCALE checks.

PC-1500 port details (Qt-free from PockEmul):

- `src/core/lh5801.cpp/.h` — LH5801 CPU core (`src/cpu/lh5801.cpp`).
- `src/core/pc1500.cpp` — memory map (2 KB internal RAM at 0x4000, VRAM 0x7600–0x77FF,
  work RAM 0x7800–0x7BFF, ROM 0xC000–0xFFFF), a simplified LH5810 (registers + INT flag,
  ITA keyboard matrix read through DDA), and the 156×7 LCD mapping from
  `Lcdc_pc1500.cpp`.
- Keys reuse the G850V key codes; PC-1500 function keys F1–F6 are temporarily mapped
  to the G850V Fn-layer codes (`SIN/COS/TAN/LN/LOG/SQR`).
- Config: `machine=<id>` and `rom_<id>=<path>` per machine (the old `rom_path=` key is
  still accepted and treated as the G850V slot). `--machine <id>` selects a machine at
  start-up; `--menu machine|mdetail|mconfirm|mromhelp` renders the UI pages headlessly.
- The LCD view maps any machine's dot matrix into the viewport with pixel-exact integer
  scaling only (see "Pixel-exact LCD rendering" above): `FIT INT`, `WIDE INT`, `1:1 PX`.
- X-07 port (Qt-free from PockEmul `machine/cx07.cpp` + `cpu/ct6834.cpp`): Z80 at
  1.44 MHz (reuses the `z80.c` PAGED core, 64 KB flat map: RAM 0000–9FFF, BASIC ROM
  B000–FFFF), CT6834 LCD/keyboard CCU (command table, 120×32 VRAM, 6×8 glyph RAM,
  time/status replies, interrupt-driven response handshake with NSC800-style
  `CALL 0x3C` vectors), 6×8 character generator table from `machine/cx07char.h`.
  Keyboard: letters/digits/punctuation → ASCII key codes, F1–F6 (`SIN..SQR`) →
  UDK macros (Shift+Fn = shifted UDK), arrows → stick + cursor keys, SHIFT/Ctrl-Break
  flags, Space STRIG. Serial/K7 tape/buzzer ports are stubbed (like PockEmul's
  unconnected peripherals). ROM scan now accepts `.bin` and any ported machine's fit.
- PC-1600 port (Qt-free from PockEmul `machine/sharp/pc1600.cpp` + `cpu/lh5803.cpp` /
  `cpu/lh5810.cpp` + `lcd/Lcdc_pc1600.cpp` + `lcd/hd61102.cpp`): LH5803 main CPU plus the
  Z80 option CPU (same Z80 core as G850V), LH5810 I/O, dual HD61102 LCD controllers
  (64+64+28 column split, 156×32 visible), 6-chip ROM image laid out at 0x00000 / 0x04000
  / 0x30000 / 0x34000 / 0x68000 / 0x7C000, banked RAM/ROM page switching
  (`out 0x31` bank1–4, `in 0x28` rambank), and the keyboard matrix from PockEmul `getKey`.
  Interrupt delivery: `z80_gen_int(io_[0x39] & 0x7f)` before `z80_take_interrupts` when
  `iff1 && iff2 && (io_[0x32] & io_[0x35])`. Fix that made it boot/run: the page-2
  (0x8000–0xBFFF) mapping with bank3=2/3 and rambank=0 must read `base = 0x8000 +
  bank3*0x10000` (0x28000 / 0x38000 RAM slots), not `bank3*0x10000` — the wrong base
  made the ROM's own startup writes overwrite ROM chip 3 (0x30000) with 0xFF.
- PC-E500 port (Qt-free from PockEmul `machine/sharp/e500.cpp` + `cpu/sc62015.cpp` +
  `lcd/Lcdc_e500.cpp` + `lcd/hd61102.cpp`): SC62015 CPU (1.024 MHz) in `src/core/sc62015.h`
  + `sc62015_impl.inc`, 1 MB flat memory (256 KB ROM at 0xC0000, 32 KB internal RAM
  mirrored across 0x80000–0xBFFFF), dual HD61102 LCD controllers (240×32 dots: lcd2 drives
  columns 0–63 and 239–i, lcd1 drives 64–119 and 175–i), peripheral register mirror at
  0x2000–0x3FFF, the `KOH/KOL` key-matrix scan from `Ce500::getKey`, and an ON-key power
  gate (BREAK powers the CPU on). Keys: Alt+Q BASIC, Alt+W PF1 (INITIALIZE), Alt+U PF2
  (DO NOT INITIALIZE), Alt+I PF3, Alt+P PF4, Alt+N PF5, Alt+E CLS / Fn+HOME CLS, Esc BREAK;
  letters/digits/scientific keys follow the G850V mapping. Cold boot with the real ROM:
  Esc (BREAK) → `S2(CARD):NEW CARD` → Alt+U → `S1(MAIN):NEW CARD` → Alt+W → `MAIN MENU`
  → Alt+Q → `>`; `PRINT 3*14` → `42`.
- PC-1211 port (Qt-free from PockEmul `machine/sharp/pc1211.cpp` + `lcd/Lcdc_pc1211.cpp`
  + `tinybasic/tinybasic.cpp`): the PC-1211 in PockEmul is **not** a cycle-accurate
  SC61860 CPU — its BASIC runs on a host-side Tiny Basic interpreter, so no CPU ROM is
  needed, only the 15340-byte character ROM `char-1211.rom`. `pc1211_tb.cpp` is the
  interpreter (`CTinyBasic::loop()` with `state += 100` per step, timer frequency
  192000 Hz = 576000/3 as in `Cpc1211`), `pc1211.cpp` re-implements `Cpc1211::run()`
  and `Editor()` (sticky 2NDF/shift layer, DEF-mode `RUN"x"` shortcuts, WAIT/RTN
  continuation for `+ - * / ^`, LIST `inLIST` editor) and `Clcdc_pc1211::disp()`
  (144×7 dot matrix, 5×7 glyphs from `pc1211_font.h`, 24×6-column cells, cursor
  blink 0xFF/0xFE, keyword expansion `keywordsMap[c]+" "`, `>`/`?` prompt on empty
  input). Keys: letters/digits/punctuation follow the G850V mapping, Alt+R 2NDF
  (sticky shift: Q..P → `! " # $ % \ ? : , ;`, arrows → DEL/INS/π, `(` → `<`),
  Alt+Q MODE (RUN→PRO→RESERVE→DEF), Alt+E/Fn+HOME CLS, Alt+S INSERT, Alt+A `*`,
  Alt+P π, Alt+T ANS, arrows = cursor, Backspace = DEL, Esc = BREAK, Enter = RET.
- PB-1000 (CASIO HD61700 family) is a v0.8.0 **preview**: `hd61700.cpp`, `hd44352.cpp` and
  `pb1000.cpp` are ported into this Qt-free build and it is listed in `MACHINE`, but its
  power-on LCD is still garbled (same on the PockEmul Pascal reference), so it is not usable
  yet. Details in `docs/ROADMAP-OTHER-MODELS.md`.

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

- PB-1000 boot fix: the CPU/LCD/VM skeleton is ported (preview), but the power-on screen
  is still garbled (see `docs/ROADMAP-OTHER-MODELS.md`).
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
  assets/pockemul-zero.png         256×256 APPLaunch icon (PockEmul Zero "PZ" logo)
  assets/pockemul-zero-master.png  1024×1024 master artwork for tools/make_icon.py
  tools/make_icon.py     regenerates the 256×256 icon from the master artwork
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
# -> build/pockemul-zero_0.8.0_arm64.deb
```

Headless checks (real ROM is required, not shipped):

```sh
./build/native/pockemul-zero --selftest --rom /path/PC-G850V.ROM
./build/native/pockemul-zero --fb none --rom /path/PC-G850V.ROM --run-ms 600 --out frame.png
```

## Package layout (arm64 .deb)

```
/usr/share/APPLaunch/applications/pockemul-zero.desktop   Name=PockEmul Zero, Exec=bin/run-pockemul-zero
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
- v0.8.0: `--selftest` ALL PASSED (0 failures) — 10 new PXSCALE checks (integer FIT/WIDE for
  G850V, X-07, PC-1600, PC-1500, PC-E500, PC-1211, PB-1000); headless pixel-exact check:
  PC-1600 WIDE 2× (312×64) and PC-E500 FIT 1× renders have 0 non-uniform LCD dot cells.
- v0.7.0: PC-1211 headless (native, `char-1211.rom` 15340 B): boots to `>` on the
  144×7 LCD; `PRINT 1+2` → `3.`, `PRINT 3*14` → `42.`; MODE → PRO, `10 PRINT 5` lists
  `10:PRINT 5`, MODE×3 → RUN, `RUN` → `5.`; added to `--selftest` (char ROM load,
  boot prompt, `PRINT 1+2` LCD update) — ALL PASSED (0 failures).
- v0.6.0: PC-E500 headless (native, `PC-E500.ROM` = `s3.rom` 262144 B): BREAK → `S2(CARD):NEW CARD` → PF2 → `S1(MAIN):NEW CARD` → PF1 → `MAIN MENU` → BASIC `>`; key injection `PRINT 3*14<RET>` shows `42`; G850V `--selftest` still ALL PASSED (0 failures).
- v0.5.0: PC-1600 headless boot (native, `PC-1600.ROM` + 5 companion chips): shows
  `CHECK A`, `CL` clears to the `>` prompt, key injection `PRINT 1+2<RET>` shows `3`
  (PC-1600 BASIC right-aligns numeric results at the screen edge); G850V `--selftest` still ALL PASSED.
- v0.4.0: X-07 headless boot (native, `rom_xo7.bin` 20481 B): `Copyright (c) 1983 by Microsoft & Canon / 47708 Bytes free />`; key injection `PRINT 1+2<RET>` prints `3`; G850V `--selftest` still ALL PASSED.
- v0.3.0: G850V `--selftest` still ALL PASSED; PC-1500 headless boot from `SYS1500.ROM`
  shows `NEW0? :CHECK`; the MACHINE list / detail / confirm / ROM-help pages render as
  designed (`--menu machine|mdetail|mconfirm|mromhelp`).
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
- v0.3.0 live run (installed `pockemul-zero_0.3.0_arm64.deb`, the saved `machine=`
  config migrates from the legacy `rom_path=` key to `rom_g850v=`): `Ctrl+L` opens the
  MACHINE list (PC-G850V ACTIVE, PC-1500 READY, others SOON), DOWN×3 + Enter opens the
  PC-1500 detail page, Enter opens the SWITCH MACHINE dialog (default focus CANCEL),
  LEFT + Enter switches to PC-1500 (config now `machine=pc1500`), the LCD shows
  `NEW0? :CHECK`; `Fn+HOME` (CL) then `NEW0` + Enter enters BASIC and `PRINT 1+2` +
  Enter prints `3`. APPLaunch service is restored active after the run.
- v0.5.0 live run (installed `pockemul-zero_0.5.0_arm64.deb`, 6 PC-1600 ROM chips in
  `~/.local/share/pockemul-zero/` + `PC-1600.ROM`): `Ctrl+L` MACHINE list shows
  `PC-1600  LH5803+Z80  READY`, DOWN×2 + Enter opens the detail page, Enter → SWITCH
  MACHINE dialog, LEFT + Enter switches to PC-1600 (config now `machine=pc1600`),
  the LCD shows `CHECK A`; `Fn+HOME` (CL) clears to the `>` prompt; `PRINT 1+2` +
  Enter shows `3` right-aligned. APPLaunch service restored active after the run.
- v0.6.0 live run (installed `pockemul-zero_0.6.0_arm64.deb`, `PC-E500.ROM` 262144 B in
  `~/.local/share/pockemul-zero/`): `Ctrl+L` MACHINE list shows `5 PORTED` and
  `PC-E500  SC62015  READY`, DOWN×4 + Enter opens the detail page, Enter → SWITCH
  MACHINE dialog, LEFT + Enter switches to PC-E500 (config now `machine=pce500`); Esc
  (BREAK) powers on to `S2(CARD):NEW CARD / PF1 — INITIALIZE / PF2 — DO NOT INITIALIZE`;
  Alt+U (PF2) → `S1(MAIN):NEW CARD / PF1 — INITIALIZE`; Alt+W (PF1) → `MAIN MENU`
  ([BASIC][CAL][MATRIX][STAT][ENG]); Alt+Q (BASIC) → `>` prompt; `PRINT 3+4` + Enter
  shows `7` right-aligned. APPLaunch service restored active after the run.
- v0.7.0 live run (installed `pockemul-zero_0.7.0_arm64.deb`, `char-1211.rom` 15340 B in
  `~/.local/share/pockemul-zero/`): `Ctrl+L` MACHINE list shows `6 PORTED` and
  `PC-1211  TINY BASIC  READY`; DOWN×5 + Enter opens the detail page (ROM CHAR-1211.ROM,
  15340 B — 5x7 char font, no CPU ROM), Enter → SWITCH MACHINE dialog, LEFT + Enter
  switches to PC-1211 (config now `machine=pc1211`, `rom_pc1211=.../char-1211.rom`);
  the 144×7 LCD shows the `>` prompt; typed `PRINT 1+2` echoes with block cursor,
  Enter → `3.` right-aligned; Alt+Q (MODE) → PRO, `10 PRINT 5` + Enter lists
  `10:PRINT 5`, Alt+Q ×3 → RUN, `RUN` + Enter → `5.`. APPLaunch service restored active
  after the run.
- v0.8.0 live run (installed `pockemul-zero_0.8.0_arm64.deb`; installed binary sha256
  `9e0e494f…d114c9`, icon sha256 `70fbbfc6…db837f`, desktop entry `Name=PockEmul Zero`):
  an old-style config (`scale=1`, `stripes=1`, no `cfgver`) migrated on first launch to
  `cfgver=2 / scale=0 (FIT INT) / stripes=0`. `Ctrl+L` MACHINE list shows `7 PORTED`;
  switched to PC-E500 (blank POWER OFF) → Esc (BREAK) → `S2(CARD):NEW CARD / PF1 — INITIALIZE /
  PF2 — DO NOT INITIALIZE` rendered 1× pixel-exact (240×32, was fractional 1.2× before);
  DISPLAY page shows `LCD SCALE FIT INT` → `WIDE INT` → `1:1 PX` with viewport lines
  `INTEGER FIT (16,37) 288X96` / `INTEGER WIDE (0,31) 320X107` / `1:1 NATIVE PIXELS (CENTERED)`;
  switched to PC-1600 at FIT INT 1× (`CHECK A`) and WIDE INT 2× (312×64, crisp 2× blocks);
  G850V boot `MEMORY CLEAR O.K.? (Y/N)` at FIT INT 2× (288×96); PC-1211 `>` at FIT INT 2×.
  APPLaunch service restored active after the run.
- Captured live frames (320x170): `docs/screenshots/device/v8_0_machine_list_7ported.png`,
  `v8_1_pce500_boot_fit_int_1x.png`, `v8_2_display_page_fit_int.png`,
  `v8_3_display_page_wide_int.png`, `v8_4_pc1600_wide_int_2x.png`,
  `v8_5_pc1600_fit_int_1x.png`, `v8_6_g850v_fit_int_2x.png`,
  `v8_7_pc1211_fit_int_2x.png` (v0.8.0);
  `docs/screenshots/device/v7_0_pc1211_machine_list.png`,
  `v7_1_pc1211_boot.png`, `v7_2_pc1211_print3.png`, `v7_3_pc1211_pro_list.png`,
  `v7_4_pc1211_run5.png` (v0.7.0);
  `docs/screenshots/device/v6_0_pce500_machine_list.png`,
  `v6_1_pce500_boot.png`, `v6_2_pce500_print7.png` (v0.6.0);
  `docs/screenshots/device/v5_0_pc1600_machine_list.png`,
  `v5_1_pc1600_boot.png`, `v5_2_pc1600_print3.png` (v0.5.0);
  `docs/screenshots/device/v3_0_machine_list.png`,
  `v3_1_machine_detail_pc1500.png`, `v3_2_switch_confirm.png`, `v3_3_pc1500_boot.png`,
  `v3_4_pc1500_print3.png` (v0.3.0); `dev_1_boot.png` ...
  `dev_6_exit_progress.png` (v0.1.0), and `v2_0_keyboard_LP.png`,
  `v2_1_basic_lprint.png`, `v2_2_devices_menu.png`, `v2_3_paper_print3.png`,
  `v2_4_tape_recording.png`, `v2_5_tape_files.png`, `v2_6_tape_playing.png`,
  `v2_7_exit_bar.png` (v0.2.0).

## License

GPL-2.0-or-later (repository license). PockEmul attribution in `../THIRD_PARTY_NOTICES.md`.