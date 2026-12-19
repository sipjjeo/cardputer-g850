// pockemul-zero core: Qt-free port of PockEmul's SHARP PC-G850V machine.
//
// Ported from PockEmul (https://github.com/matsumo/PockEmul):
//   src/machine/sharp/g850v.cpp : Cg850v (memory banking, ports 0x10..0x6f, keyboard matrix, BRK/key IRQ)
//   src/cpu/sed1560.cpp         : CSED1560 LCD controller state machine (144x48 window of 0xA6 x 8 pages)
//   src/lcd/Lcdc_g850.cpp       : pixel mapping (display start line) + 17 status symbols
// The Z80 is superzazu/z80 (MIT) as shipped in zero/src/core/z80.c (PAGED build).
//
// PockEmul is GPL-2.0-or-later; this port keeps the repository-wide GPL-2.0-or-later license.
#include "g850.h"
#include <algorithm>
extern "C" {
#include "z80.h"
}

// z80.c is compiled as C with Z80_PAGED: it reads these page tables directly.
const uint8_t *z80_page[4] = {nullptr, nullptr, nullptr, nullptr};
uint8_t *z80_wpage[4] = {nullptr, nullptr, nullptr, nullptr};

namespace g850 {

namespace {
// PockEmul resources/G850V/base.bin: initial RAM 0x0000..0x003F ( 0000: JP 0xBFF4 ).
// It is the first 64 bytes PockEmul loads on reset, not part of the 22 ROM banks.
const uint8_t kBaseBin[64] = {
    0xC3, 0xF4, 0xBF, 0x00, 0x00, 0x00, 0x00, 0x00, 0xC9, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xC9, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xC9, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xC9, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xC3, 0x03, 0xBD, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xC3, 0x37, 0xBC, 0x00, 0x00, 0x00, 0x00, 0x00,
};

constexpr int INTERRUPT_IA = 0x01, INTERRUPT_KON = 0x02, INTERRUPT_1S = 0x04;
constexpr int LcdVramWidth = 0xA6;   // 166: 144 visible + 1 symbol column + invisible remainder
constexpr int LcdMemSize = 0x5D6;    // IMEMSIZE in PockEmul sed1560.h

// PockEmul Lcdc_g850.cpp g850_pos[]: page and bit of each status symbol in the symbol column.
struct SymbPos { int pg; uint8_t bit; };
const SymbPos kSymbPos[17] = {
    {5, 0x40}, {5, 0x80}, {0, 0x02}, {0, 0x08}, {0, 0x40}, {1, 0x08}, {2, 0x01}, {2, 0x20}, {2, 0x80},
    {3, 0x04}, {3, 0x80}, {4, 0x02}, {4, 0x10}, {4, 0x40}, {5, 0x01}, {5, 0x04}, {5, 0x10},
};
} // namespace

// ------------------------------------------------------------------ LCD ----
// Port of PockEmul CSED1560 (sed1560.cpp).
void Machine::lcd_reset_state() {
    lcd_ = Lcd();
    lcd_.elect_ctrl = 0x03;
}

uint8_t Machine::lcd_get8(int adr) const {
    if (adr < 0 || adr >= LcdMemSize) return lcd_.reverse ? 0xFF : 0x00;
    return lcd_.reverse ? uint8_t(~lcd_.imem[adr]) : lcd_.imem[adr];
}

void Machine::lcd_set8(int adr, uint8_t val) {
    if (adr >= 0 && adr < LcdMemSize) lcd_.imem[adr] = val;
}

// command encoding (PockEmul sed1560.cpp): bits 8-10 select the bus operation;
// IN -> 0x100 (status) / 0x500 (data read); OUT 0x40 -> 0x200|v; OUT 0x41 -> 0x600|v.
uint8_t Machine::lcd_instruction(int cmd) {
    // MASK_write 0x600
    if ((cmd & 0x600) == 0x600) {
        lcd_set8(lcd_.col + lcd_.page * LcdVramWidth, uint8_t(cmd & 0xff));
        lcd_.col++;
        if (lcd_.col > LcdVramWidth) lcd_.col = LcdVramWidth;
        return 0;
    }
    // MASK_read 0x500
    if ((cmd & 0x500) == 0x500) {
        uint8_t value = 0xff;
        if (lcd_.col == 0) {
            value = 0x10;
            if (!lcd_.read_modify_write) lcd_.col++;
        } else if (lcd_.page >= 8) {
            value = 0xff;
        } else if (lcd_.col < 165) {
            value = lcd_get8(lcd_.col + lcd_.page * LcdVramWidth - 1);
            if (!lcd_.read_modify_write) lcd_.col++;
        }
        if (lcd_.col > LcdVramWidth) lcd_.col = LcdVramWidth;
        return value;
    }
    // MASK_End 0x2ee
    if ((cmd & 0x2ee) == 0x2ee) {
        lcd_.col = lcd_.saved_col;
        lcd_.read_modify_write = false;
        return 0;
    }
    // MASK_Reset 0x2e2
    if ((cmd & 0x2e2) == 0x2e2) {
        lcd_.display_sl = 0;
        lcd_.col = 0;
        lcd_.page = 0;
        return 0;
    }
    // MASK_ReadModWrt 0x2e0
    if ((cmd & 0x2e0) == 0x2e0) {
        lcd_.saved_col = lcd_.col;
        lcd_.read_modify_write = true;
        return 0;
    }
    // MASK_OutStatusRegSet 0x2c0
    if ((cmd & 0x2c0) == 0x2c0) return 0;
    // MASK_setPgAdr 0x2b0  (clamped to 0x08 as in PockEmul)
    if ((cmd & 0x2b0) == 0x2b0) {
        uint8_t p = uint8_t(cmd & 0x0f);
        if (p > 0x08) p = 0x08;
        lcd_.page = p;
        return 0;
    }
    // MASK_on_off 0x2ae
    if ((cmd & 0x2ae) == 0x2ae) {
        lcd_.on_off = (cmd & 0x01) != 0;
        return 0;
    }
    // MASK_DutyPlus 0x2aa / MASK_DutySel 0x2a8: accepted, no state kept
    if ((cmd & 0x2aa) == 0x2aa) return 0;
    if ((cmd & 0x2a8) == 0x2a8) return 0;
    // MASK_NormRevDsp 0x2a6
    if ((cmd & 0x2a6) == 0x2a6) {
        lcd_.reverse = (cmd & 0x01) != 0;
        return 0;
    }
    // MASK_AllIndic 0x2a4
    if ((cmd & 0x2a4) == 0x2a4) {
        if (lcd_.on_off) lcd_.all_pts_on = (cmd & 0x01) ? false : true;
        return 0;
    }
    // MASK_ADCSel 0x2a0: accepted, no state kept
    if ((cmd & 0x2a0) == 0x2a0) return 0;
    // MASK_ElecCtrlReg 0x280 (contrast / frame inversion)
    if ((cmd & 0x280) == 0x280) {
        lcd_.elect_ctrl = uint8_t(cmd & 0x1f);
        return 0;
    }
    // MASK_displaySL 0x240
    if ((cmd & 0x240) == 0x240) {
        lcd_.display_sl = uint8_t(cmd & 0x3f);
        return 0;
    }
    // MASK_RevLineSet 0x230 / MASK_BuildInPow 0x224 / MASK_RevLineRst 0x220: accepted
    if ((cmd & 0x230) == 0x230) return 0;
    if ((cmd & 0x224) == 0x224) return 0;
    if ((cmd & 0x220) == 0x220) return 0;
    // MASK_ColAdrHi 0x210  (ignored while ReadModifyWrite)
    if ((cmd & 0x210) == 0x210) {
        if (!lcd_.read_modify_write) lcd_.col = uint8_t(((cmd & 0x0f) << 4) | (lcd_.col & 0x0f));
        return 0;
    }
    // MASK_ColAdrLo 0x200
    if ((cmd & 0x200) == 0x200) {
        if (!lcd_.read_modify_write) lcd_.col = uint8_t((lcd_.col & 0xf0) | (cmd & 0x0f));
        return 0;
    }
    // MASK_status 0x100
    if ((cmd & 0x100) == 0x100) {
        return uint8_t((lcd_.busy ? 0x80 : 0) | (lcd_.adc ? 0x40 : 0) |
                       (!lcd_.on_off ? 0x20 : 0) | (lcd_.reset ? 0x10 : 0));
    }
    return 0;
}

// ------------------------------------------------------------------ LCD pixels ----
// Port of PockEmul Clcdc_g850::disp() + computeSL(): 144 x 48.
void Machine::pixels(uint8_t *out) const {
    std::memset(out, 0, size_t(Width * MaxHeight));
    if (!lcd_.on_off) return;
    if (lcd_.all_pts_on) {
        std::memset(out, 1, size_t(Width * MaxHeight));
        return;
    }
    for (int x = 0; x < 0x90; x++) {
        for (int j = 0; j < 8; j++) {
            uint8_t data = lcd_get8(j * LcdVramWidth + x);
            for (int b = 0; b < 8; b++) {
                int y = j * 8 + b - int(lcd_.display_sl);
                if (y < 0) y += 64;
                if (y >= 0 && y < MaxHeight) out[y * Width + x] = uint8_t((data >> b) & 1);
            }
        }
    }
}

// Port of Clcdc_g850::disp_symb() / symbSL(): 17 status symbols live in the extra column 0x90.
uint32_t Machine::symbols() const {
    uint32_t bits = 0;
    if (!lcd_.on_off) return 0;
    int l = lcd_.display_sl / 8;
    if (l >= 8) l -= 8;
    uint8_t colData = lcd_get8(l * LcdVramWidth + 0x90);
    for (int i = 0; i < 17; i++) {
        if (colData & kSymbPos[i].bit) bits |= 1u << i;
    }
    return bits;
}

const char *Machine::symbol_name(int i) {
    static const char *kNames[18] = {"BUSY", "BATT", "RUN", "PRO", "TEXT", "CASL", "STAT", "2ndF", "M",
                                     "CAPS", "JAP", "JAP2", "DE", "G", "RAD", "CONST", "PRINT", nullptr};
    return (i >= 0 && i < 18) ? kNames[i] : nullptr;
}

// ------------------------------------------------------------------ init/boot ----
bool Machine::init(Kind kind, const uint8_t *rom, size_t size) {
    if (!rom || size == 0) return false;
    size_t off = 0;
    if (size % 0x4000 == 64) off = 64;
    else if (size % 0x4000 != 0) return false;
    const int banks = int((size - off) / 0x4000);
    if (banks < 1 || banks > 22) return false;
    kind_ = kind;
    ff_page_.assign(0x4000, 0xFF);
    std::memset(mem_, 0xFF, sizeof mem_);
    if (off) std::memcpy(base_, rom, 64);
    else std::memcpy(base_, kBaseBin, 64);
    std::memcpy(mem_ + 0x8000, rom + off, size_t(banks) * 0x4000);
    rom_banks_ = banks;
    uint32_t h = 2166136261u;
    auto mixin = [&h](const uint8_t *p, size_t n) { for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u; };
    mixin(base_, 64);
    mixin(rom + off, size_t(banks) * 0x4000);
    rom_hash_ = h;
    clock_ = 8000000;
    rom_bank_ = ex_bank_ = ram_bank_ = 0;
    xin_enabled_ = interrupt_type_ = interrupt_mask_ = 0;
    io3_out_ = pin11_if_ = pio8_io_ = pio8_out_ = 0;
    ks1_ = ks2_ = key_break_ = 0;
    timer_ = 0; timer_acc_ = 0;
    if (bus_) { bus_->pocketPins(false, false, false, false); bus_->tick(0); }
    lcd_reset_state();
    memset(down_, 0, sizeof down_);
    sync_pages();
    attach();
    return true;
}

void Machine::boot() {
    // PockEmul Cg850v::Reset(): RAM keeps battery contents; the initial 64-byte stub is restored
    // when the ROM finds RAM corrupted (InitMemValue 0xff); here we start from PockEmul's reset state.
    std::memset(mem_, 0xFF, RamSize);
    std::memcpy(mem_, base_, 64);
    ks1_ = ks2_ = 0;
    xin_enabled_ = interrupt_type_ = interrupt_mask_ = 0;
    io3_out_ = pin11_if_ = pio8_io_ = pio8_out_ = 0;
    key_break_ = 0;
    rom_bank_ = ex_bank_ = ram_bank_ = 0;
    timer_ = 0; timer_acc_ = 0;
    timer_interval_cyc_ = uint64_t(388643) * clock_ / 1000000;
    z80_init(&z_);
    attach();
    zcyc_ = z_.cyc;
    cyc_ = zcyc_;
    z_.interrupt_mode = 1;
    outport(0x11, 0);
    outport(0x12, 0);
    outport(0x14, 0);
    outport(0x15, 1);
    outport(0x16, 0xff);
    outport(0x17, 0x0f);
    outport(0x18, 0);
    outport(0x19, 0);
    outport(0x1b, 3);
    outport(0x1c, 1);
    mem_[0x790d] = 0;
    // SED1560 power-on command sequence that PockEmul Cg850v::Reset() sends before the CPU runs.
    outport(0x40, 0x24);
    outport(0x40, mem_[0x790d] + 0x40);
    outport(0x40, mem_[0x779c] + 0x80);
    outport(0x40, 0xa0);
    outport(0x40, 0xa4);
    outport(0x40, 0xa6);
    outport(0x40, 0xa9);
    outport(0x40, 0xaf);
    outport(0x40, 0xc0);
    outport(0x40, 0x25);
    outport(0x60, 0);
    outport(0x61, 0xff);
    outport(0x62, 0);
    outport(0x64, 0);
    outport(0x65, 1);
    outport(0x66, 1);
    outport(0x67, 0);
    outport(0x6b, 4);
    outport(0x6c, 0);
    outport(0x6d, 0);
    outport(0x6e, 4);
    // CPU: PC = 0x0000 -> JP 0xBFF4 (base stub) -> ROM bank 00 offset 0x3FF4: JP 0x93BF.
    sync_pages();
}

// ------------------------------------------------------------------ Z80 glue ----
void Machine::attach() {
    z_.read_byte = nullptr;
    z_.write_byte = nullptr;
    z_.port_in = &Machine::pin;
    z_.port_out = &Machine::pout;
    z_.userdata = this;
}

uint8_t Machine::pin(z80 *z, uint8_t port) {
    Machine *g = static_cast<Machine *>(z->userdata);
    return uint8_t(g->inport(port));
}

void Machine::pout(z80 *z, uint8_t port, uint8_t v) {
    Machine *g = static_cast<Machine *>(z->userdata);
    g->outport(port, v);
}

// PockEmul Cg850v::Mem_Mirror():
//   0x8000..0xBFFF: exBank != 0 returns a fixed byte of ROM bank 00 (0x8000 + 0x1840).
//   0xC000..0xFFFF: romBank selects bank (romBank 0 -> ROM bank 00).
void Machine::sync_pages() {
    page_[0] = mem_;
    page_[1] = mem_ + 0x4000;
    page_[2] = mem_ + (ex_bank_ != 0 ? 0x8000 + 0x1840 : 0x8000);
    page_[3] = (rom_bank_ >= 0 && rom_bank_ < rom_banks_ && rom_bank_ < 23)
                   ? mem_ + 0x8000 + uint32_t(rom_bank_) * 0x4000
                   : ff_page_.data();
    z80_page[0] = page_[0];
    z80_page[1] = page_[1];
    z80_page[2] = page_[2];
    z80_page[3] = page_[3];
    z80_wpage[0] = mem_;
    z80_wpage[1] = mem_ + 0x4000;
    z80_wpage[2] = nullptr;
    z80_wpage[3] = nullptr;
}

// PockEmul Cg850v::getKey(): 10 strobe rows (ks1 bits 0..7, ks2 bits 0..1), 8 keys per row.
// Our GK numbering is the same row-major layout: key = 1 + row*8 + bit.
uint8_t Machine::get_key() const {
    const uint16_t ks = uint16_t(ks1_ | (ks2_ << 8));
    uint8_t data = 0;
    for (int row = 0; row < 10; row++) {
        if (!(ks & (1u << row))) continue;
        for (int b = 0; b < 8; b++) {
            const int gk = 1 + row * 8 + b;
            if (gk < GK_BREAK && down_[gk]) data |= uint8_t(1u << b);
        }
    }
    return data;
}

bool Machine::pinval(int n) const { return bus_ && ((pin11vals() >> (n - 1)) & 1); }
int Machine::pin11vals() const { return bus_ ? bus_->pinValues() : 0; }
void Machine::pushPins() {
    if (!bus_) return;
    const bool io3 = (pin11_if_ == 0);   // PIN11IF_3IO
    bus_->pocketPins(io3 && (io3_out_ & 0x80), io3 && (io3_out_ & 0x02), io3 && (io3_out_ & 0x01), false);
}

// PockEmul Cg850v::in() (8-bit port decode).
int Machine::inport(int a) {
    switch (a) {
    case 0x10: return get_key();
    case 0x11: return 0;
    case 0x12: return 0;
    case 0x13: return (ks1_ & 0x08) ? (down_[GK_SHIFT] ? 1 : 0) : 0;
    case 0x14: return timer_;
    case 0x15: return xin_enabled_;
    case 0x16: return interrupt_type_;
    case 0x17: return interrupt_mask_;
    case 0x18: return io3_out_;
    case 0x19: return ((ex_bank_ & 0x07) << 4) | (rom_bank_ & 0x0f);
    case 0x1a: return 0;
    case 0x1b: return ram_bank_;
    case 0x1c: return 0;
    case 0x1d: return 0x08;
    case 0x1e: return 0;
    case 0x1f: return key_break_ | (xin_enabled_ ? ((pinval(6) ? 0x04 : 0)) : 0) | (pinval(9) ? 0x02 : 0) |
                      (pinval(8) ? 0x01 : 0);   // PIN_MT_IN=6, PIN_ACK=9, PIN_D_IN=8
    case 0x60: return pin11_if_;
    case 0x62: return (pin11vals() >> 3) & ~pio8_io_ & 0xff;
    case 0x69: return rom_bank_;   // ROM reads the bank register back (needed by its bank-switch helper at 0xBAB2)
    case 0x6d: return 0x00;
    case 0x6f: return 0xff;
    default: break;
    }
    if (a >= 0x40 && a <= 0x5e && (a & 1) == 0) return lcd_instruction(0x100);
    if (a >= 0x41 && a <= 0x5f && (a & 1) == 1) return lcd_instruction(0x500);
    return 0;
}

// PockEmul Cg850v::out() (8-bit port decode).
void Machine::outport(int a, int v) {
    switch (a) {
    case 0x11:
        ks1_ = v;
        if (v & 0x10) interrupt_type_ |= INTERRUPT_IA;
        break;
    case 0x12:
        ks2_ = v & 0x03;
        break;
    case 0x14:
        timer_ = 0;   // ROM writes 0x14 to clear the 1s timer flag between printer ACK retries (zero core did the same)
        break;
    case 0x15:
        xin_enabled_ = v & 0x80;
        break;
    case 0x16:
        interrupt_type_ &= ~v & 0x0f;
        break;
    case 0x17:
        interrupt_mask_ = v;
        break;
    case 0x18:
        io3_out_ = v & 0xc3;
        pushPins();
        { uint64_t ns = cyc_ * 125ULL; if (bus_) bus_->tick(ns); }
        break;
    case 0x19:
        rom_bank_ = v & 0x0f;
        ex_bank_ = (v & 0x70) >> 4;
        sync_pages();
        break;
    case 0x1b:
        ram_bank_ = v & 0x04;
        break;
    case 0x40:
        lcd_instruction(0x200 | (v & 0xff));
        break;
    case 0x41:
        lcd_instruction(0x600 | (v & 0xff));
        break;
    case 0x60:
        pin11_if_ = v & 0x03;
        pushPins();
        { uint64_t ns = cyc_ * 125ULL; if (bus_) bus_->tick(ns); }
        break;
    case 0x61:
        pio8_io_ = v;
        break;
    case 0x62:
        pio8_out_ = v;
        break;
    case 0x69:
        rom_bank_ = v;
        sync_pages();
        break;
    default:
        break;
    }
}

// ------------------------------------------------------------------ interrupts ----
void Machine::int1() {
    if (z_.interrupt_mode == 1 && z_.iff1 && z_.iff_delay == 0) z80_gen_int(&z_, 0xff);
}

void Machine::slice_tail(uint32_t cycles) {
    // PockEmul Cg850v::run(): LastKey == 0 clears keyBreak bit 7; BRK with mask bit 1 set raises
    // interrupt 0x02; any other held key with mask bit 0 set raises interrupt 0x01.
    bool any = false;
    for (int k = 1; k < GK_BREAK; k++) {
        if (down_[k]) { any = true; break; }
    }
    if (!any) {
        key_break_ &= ~0x80;
    } else if (down_[GK_BREAK] && (interrupt_mask_ & INTERRUPT_KON)) {
        key_break_ |= 0x80;
        interrupt_type_ |= INTERRUPT_KON;
        int1();
    } else if (interrupt_mask_ & INTERRUPT_IA) {
        interrupt_type_ |= INTERRUPT_IA;
        int1();
    }
    // 1-second timer (zero core extension; not present in PockEmul's G850V).
    timer_acc_ += cycles;
    if (timer_interval_cyc_ && timer_acc_ >= timer_interval_cyc_) {
        timer_acc_ %= timer_interval_cyc_;
        if (interrupt_mask_ & INTERRUPT_1S) {
            timer_ ^= 0x01;
            interrupt_type_ |= INTERRUPT_1S;
            int1();
        }
    }
    if (z_.int_pending && z_.iff1 && z_.halted) {
        z80_take_interrupts(&z_);
        if (z_.cyc > cyc_) cyc_ = z_.cyc;
    }
}

// ------------------------------------------------------------------ run ----
void Machine::run(uint32_t cycles) {
    const uint32_t step = clock_ / 1000;   // 1 ms slices (8 MHz -> 8000 T-states)
    while (cycles > 0) {
        const uint32_t n = std::min(cycles, step);
        const uint64_t target = cyc_ + n;
        while (cyc_ < target) {
            if (z_.halted) { cyc_ = target; break; }
            const uint64_t next = std::min<uint64_t>(target, cyc_ + 64);   // fine slices keep external devices in step
            z80_run(&z_, z_.cyc + uint32_t(next - cyc_));
            cyc_ = z_.cyc;
            if (bus_) bus_->tick(cyc_ * 125ULL);
        }
        slice_tail(n);
        cycles -= n;
    }
}

// ------------------------------------------------------------------ keys ----
void Machine::key(int code, bool down) {
    if (code < 1 || code >= GK_COUNT) return;
    const bool was = down_[code];
    down_[code] = down;
    if (down && !was && code == GK_BREAK && off()) boot();   // ON while powered off
}

void Machine::release_keys() {
    for (int k = 1; k < GK_COUNT; k++) down_[k] = false;
}

} // namespace g850