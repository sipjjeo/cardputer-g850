# Other PockEmul machines — porting roadmap

Status of this document: **planning note** (v0.8.0 ships PC-G850V + PC-1500 + CANON X-07 +
SHARP PC-1600 + SHARP PC-E500 + SHARP PC-1211 + a **PB-1000 preview**; PB-1000 is listed in
the MACHINE menu as `7 PORTED` but its power-on LCD is still garbled, i.e. not usable yet).
It lists what "other models" means inside PockEmul, what each family needs, and the
order this project intends to port them onto Cardputer Zero.

## What PockEmul covers

PockEmul's model table (`src/core/mainwindowpockemul.cpp`, `objtable[...]`) registers
about 90 calculators and pocket computers plus a few dozen peripherals. They fall into
a handful of CPU families; every family needs its own CPU core, LCD controller and
keyboard matrix re-implemented Qt-free (the way `src/core/g850.cpp` and
`src/core/periph.cpp` do for the G850V).

| Family (PockEmul machines) | CPU (PockEmul) | Core size in PockEmul | Reuses `z80.c`? | ROM needed to run |
|---|---|---|---|---|
| **SHARP PC-G850V** (done, ACTIVE) | Z80 | `sharp/g850v.cpp` 620 lines, `sed1560.cpp` | yes | PC-G850V 360448 B |
| SHARP PC-1600 — **ported in v0.5.0**, `src/core/pc1600.cpp` + `lh5801.cpp` + `z80.c` (LH5803 + Z80 switchable, LH5810 I/O, dual HD61102 LCD 156×32, 6-chip ROM) | LH5803 + Z80 (switchable) + LH5810 I/O, HD61102 LCD x2 | `sharp/pc1600.cpp` 1486 lines + `cpu/lh5803`, `lh5810`, `hd61102`, `lu57813p`, `tc8576p` | partly | `PC-1600.ROM` (romI-0) + `romII-0`, `rom3b`, `romIII-3`, `romIV-6`, `rom1500` (6 × 16384 B) |
| Canon X-07 (CX-07) — **ported in v0.4.0**, `src/core/x07.cpp` + `x07char.h` + `z80.c` (CT6834 command channel, 120×32 LCD, keyboard; serial/K7 stubbed) | Z80 (NSC800) | `cx07.cpp` 930 lines, `ct6834`, `ct6834` LCD | **yes** | X-07 ROM (`X-07.ROM` / `rom_xo7.bin`, 20480/20481 B) |
| SHARP PC-12xx / 13xx / 14xx / 2500 | SC61860 (4-bit) | `cpu/sc61860.cpp` + ~10 machine files | no | each model ROM |
| SHARP PC-1211 — **ported in v0.7.0**, `src/core/pc1211.cpp` + `pc1211_tb.cpp` + `pc1211_font.h` + `qtc.h` (Tiny Basic host interpreter, not an SC61860 CPU emulation; 144×7 dot LCD, 24 columns, sticky 2NDF shift, PRO/RUN/RESERVE/DEF modes) | none (Tiny Basic interpreter) | `sharp/pc1211.cpp` 410 + `tinybasic/tinybasic.cpp` 3110 + `Lcdc_pc1211.cpp` 270 | no | `char-1211.rom` (15340 B character ROM; no CPU ROM in PockEmul) |
| SHARP PC-1245 / PC-1280 | SC61860 | own machine files | no | each model ROM |
| **SHARP PC-1500 / PC-1500A (Tandy PC-2)** (ported in v0.3.0, `src/core/pc1500.cpp` + `lh5801.cpp`) | LH5801 | `cpu/lh5801.cpp` + `sharp/pc1500.cpp` 857 lines | no | PC-1500 ROM |
| SHARP PC-E500 / E500S — **ported in v0.6.0**, `src/core/pce500.cpp` + `sc62015.h` + `sc62015_impl.inc` (SC62015 1.024 MHz, dual HD61102 LCD 240×32, 240×32 DOT LCD) | SC62015 | `cpu/sc62015.cpp` + `sharp/e500.cpp` | no | PC-E500 ROM (262144 B, PockEmul `s3.rom`) |
| Casio PB-1000 — **preview in v0.8.0** (`src/core/pb1000.cpp` + `hd61700.*` + `hd44352.*`; boot screen still garbled) / PB-2000C / FX-890P / FX-8000G / Z-1 | HD61700 / 80C188 | `cpu/hd61700.cpp`, `i80L188EB.cpp` | no | each model ROM |
| HP-41 / HP-15C / 11C / 12C / 16C | HP Nut | `cpu/hpnut.cpp` | no | ROM |
| TI-57/58C/59/74/95 | TMC0501 etc. | `cpu/tmc0501.cpp`, `ti57cpu.cpp` | no | ROM |
| Epson HX-20, NEC PC-2001/2021, Panasonic RL-H1000, Tandy/TI/others | 6800 / 6502 / 8085 / x86 | `cpu/mc6800`, `m6502`, `i8085`, `i80x86` | no | ROM |

Peripherals in PockEmul on the SHARP 11-pin connector: CE-120P, CE-122, CE-123P, CE-125,
**CE-126P (ported in v0.2.0)**, CE-127R, CE-129P, CE-140P, CE-140F, **CE-152 (ported in
v0.2.0)**, CE-150, CE-153, CE-1560, CE-1600P/F, CE-2xx memory modules, CE-515P plotter,
26-3591 cassette interface, Serial Console, Potar.

## Constraints

1. **ROMs are copyrighted and are not shipped.** Every port needs the user to drop a
   ROM dump of the machine into `~/.local/share/pockemul-zero/` (the scanner accepts any
   `*.rom` whose size is a valid multiple of 16 KB). A port can only be verified against
   a real ROM, so a family should not be merged before a ROM is available for testing.
2. **No Qt.** The Cardputer Zero build is a single static-ish aarch64 ELF with no Qt; each
   PockEmul class has to be rewritten against a small C++ machine interface (`g850.h` is
   the template: `init/boot/run/in/out/key/lcd`).
3. **UI budget**: 320x170 screen and ~46 keys. Each machine needs its own key matrix
   mapping and LCD geometry fitted into the fbdev shell.
4. **One app, several machines**: the shell currently hard-codes `g850::Machine`. The
   planned refactor is a `Machine` vtable + `--machine <id>` config key so a new family
   is a new `src/core/<id>.cpp` plus a row in the machine table.

## Proposed order

1. **Canon X-07** — Z80 (reuse `z80.c`), one 930-line machine file, simple LCD; the
   cheapest real second model.
2. **SHARP PC-1600** — dual CPU (LH5803 + Z80), shares the SHARP 11-pin bus and the
   CE-152 we already have; larger (LCD x2 + LH5810 + TC8576P).
3. **SHARP PC-1500 / PC-1500A** — LH5801 core, classic 11-pin bus again.
4. **SHARP SC61860 family** (PC-1250/1350/1401/PC-2500 …) — one CPU core unlocks ~10 models.
5. **Casio HD61700 family**, **PC-E500 (SC62015)**, HP Nut, TI, 6800/6502 machines.

Peripheral devices (CE-126P / CE-152 are in 0.2.0) can be reused by any SHARP 11-pin
machine once the bus abstraction is lifted out of `g850.h`.

## What a port needs (checklist)

Done for v0.7.0 (PC-1211): ROM/character file check (`char-1211.rom` 15340 B), Qt-free
Tiny Basic interpreter (`pc1211_tb.cpp`) + machine/display (`pc1211.cpp`), 144×7 LCD
→ fbdev blit, keyboard mapping (letters/digits/punctuation, MODE, 2NDF shift, CLS,
INSERT, arrows, DEL), `--selftest` section (char ROM load, `>` boot prompt,
`PRINT 1+2` LCD update), live device run, package version bump and Release notes.

Still open for PB-1000:

- [ ] ROM dumps (`rom0.bin` 6144 B, `rom1.bin` 32768 B, optional `ram0/ram1/chr.bin`)
- [ ] Qt-free CPU core (HD61700 — PockEmul `src/cpu/hd61700.cpp` 3183 lines)
- [ ] LCD controller + geometry → fbdev blit (156×32)
- [ ] Keyboard matrix → TCA8418 keycode layer map (`resources/keymap/pb1000.map`)
- [ ] `--selftest` section: boot prompt, one typed statement
- [ ] Live device run: screenshot of the boot prompt and of a typed command
- [ ] Package version bump and Release notes
