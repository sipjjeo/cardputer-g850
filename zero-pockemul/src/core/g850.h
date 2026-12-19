// pockemul-zero core: Qt-free port of PockEmul's SHARP PC-G850V machine.
//
// Derived from PockEmul (https://github.com/matsumo/PockEmul, GPL):
//   src/machine/sharp/g850v.cpp   (Cg850v: ports, memory banking, keyboard matrix, interrupts)
//   src/cpu/sed1560.cpp           (CSED1560 LCD controller state machine)
//   src/lcd/Lcdc_g850.cpp         (144x48 LCD pixel mapping and status symbols)
// The CPU is superzazu/z80 (MIT) via zero/src/core (PAGED build), unchanged.
//
// API-compatible subset of zero/src/core/g850.h so the existing zero UI shell (main.cpp)
// can drive it unchanged.
#pragma once
#include <cstdint>
#include <cstring>
#include <vector>
extern "C" {
#include "z80.h"
}

namespace g850 {

enum class Kind : int { G850 = 0 };

// External device chain on the 11-pin connector (CE-126P printer + CE-152 cassette).
struct PocketBus {
    virtual ~PocketBus() = default;
    // Pocket 3IO outputs change: MT_OUT1 (pin7), D_OUT (pin5), BUSY (pin4), SEL1 (pin11).
    virtual void pocketPins(bool mt_out1, bool d_out, bool busy, bool sel1) = 0;
    // 11-pin connector values, bit (pin-1): 3 BUSY,4 D_OUT,5 MT_IN,6 MT_OUT1,7 D_IN,8 ACK,10 SEL1.
    virtual int pinValues() const = 0;
    // Advance connected devices to time ns (nanoseconds since power-on, 125 ns per T-state).
    virtual void tick(uint64_t ns) = 0;
};

class Machine {
public:
    static constexpr int RamSize = 0x8000;
    static constexpr int Width = 144, MaxHeight = 48;
    static constexpr int SymbolCount = 18;

    // Same key codes as zero/src/core/g850.h (g800 GKEY_*).
    enum : int {
        GK_OFF = 0x01, GK_Q, GK_W, GK_E, GK_R, GK_T, GK_Y, GK_U, GK_A, GK_S, GK_D, GK_F, GK_G, GK_H, GK_J, GK_K,
        GK_Z, GK_X, GK_C, GK_V, GK_B, GK_N, GK_M, GK_COMMA, GK_BASIC, GK_TEXT, GK_CAPS, GK_KANA, GK_TAB, GK_SPACE,
        GK_DOWN, GK_UP, GK_LEFT, GK_RIGHT, GK_ANS, GK_0, GK_PERIOD, GK_EQUAL, GK_PLUS, GK_RETURN, GK_L, GK_SEMICOLON,
        GK_CONST, GK_1, GK_2, GK_3, GK_MINUS, GK_MPLUS, GK_I, GK_O, GK_INSERT, GK_4, GK_5, GK_6, GK_ASTER, GK_RCM,
        GK_P, GK_BACKSPACE, GK_PI, GK_7, GK_8, GK_9, GK_SLASH, GK_RKAKKO, GK_NPR, GK_DEG, GK_SQR, GK_SQU, GK_HAT,
        GK_LKAKKO, GK_RCP, GK_MDF, GK_2NDF, GK_SIN, GK_COS, GK_LN, GK_LOG, GK_TAN, GK_FE, GK_CLS, GK_BREAK,
        GK_SHIFT, GK_COUNT
    };

    bool init(Kind kind, const uint8_t *rom, size_t size);
    bool init_mapped(Kind kind, const uint8_t *rom, size_t size) { return init(kind, rom, size); }
    uint32_t rom_hash() const { return rom_hash_; }
    Kind kind() const { return kind_; }
    int height() const { return 48; }
    void boot();
    void run(uint32_t cycles);
    void key(int code, bool down);
    void release_keys();
    bool off() const { return z_.halted && !z_.iff1; }
    uint64_t cycles() const { return cyc_; }
    uint32_t clock_hz() const { return clock_; }
    int rom_banks() const { return rom_banks_; }
    void setBus(PocketBus *bus) { bus_ = bus; pushPins(); }
    PocketBus *bus() const { return bus_; }
    uint8_t *ram() { return mem_; }
    void pixels(uint8_t *out) const;
    uint32_t symbols() const;
    static const char *symbol_name(int i);
    int rom_bank() const { return rom_bank_; }
    // debug accessors
    uint16_t pc() const { return z_.pc; }
    uint16_t sp() const { return z_.sp; }
    bool halted() const { return z_.halted; }
    bool lcd_on() const { return lcd_.on_off; }
    uint8_t lcd_page() const { return lcd_.page; }
    uint8_t lcd_col() const { return lcd_.col; }
    uint8_t lcd_sl() const { return lcd_.display_sl; }
    const uint8_t *lcd_mem() const { return lcd_.imem; }
    uint8_t lcd_elect() const { return lcd_.elect_ctrl; }
    bool lcd_reverse() const { return lcd_.reverse; }
    bool lcd_allpts() const { return lcd_.all_pts_on; }
    uint8_t peek(uint16_t a) const { return page_[a >> 14][a & 0x3fff]; }

private:
    Kind kind_ = Kind::G850;
    z80 z_{};
    uint64_t cyc_ = 0;
    unsigned long zcyc_ = 0;
    uint32_t clock_ = 8000000;
    // Flat memory image as in PockEmul's mem[]: 0x0000..0x7FFF RAM, 0x8000 + n*0x4000 ROM bank n.
    uint8_t mem_[0x60000]{};
    uint8_t base_[64]{};
    std::vector<uint8_t> ff_page_;
    const uint8_t *page_[4] = {};
    int rom_banks_ = 0;
    uint32_t rom_hash_ = 0;

    // Ports (PockEmul Cg850v members).
    int ks1_ = 0, ks2_ = 0;
    int xin_enabled_ = 0;
    int interrupt_type_ = 0, interrupt_mask_ = 0;
    int io3_out_ = 0;
    int rom_bank_ = 0, ex_bank_ = 0, ram_bank_ = 0;
    int pin11_if_ = 0;
    int pio8_io_ = 0, pio8_out_ = 0;
    int key_break_ = 0;
    PocketBus *bus_ = nullptr;

    // 1-second timer (kept from the zero core: PockEmul's G850V has none, the ROM expects it).
    int timer_ = 0;
    uint64_t timer_interval_cyc_ = 0, timer_acc_ = 0;

    bool down_[GK_COUNT] = {};

    // LCD controller (ported CSED1560 state machine).
    struct Lcd {
        bool busy = false, adc = false, reset = false, on_off = false;
        bool read_modify_write = false;
        uint8_t col = 0, page = 0, display_sl = 0, elect_ctrl = 0x03;
        bool all_pts_on = false, reverse = false;
        uint8_t saved_col = 0;
        uint8_t imem[0x5D6]{};
    } lcd_;
    void lcd_reset_state();
    uint8_t lcd_get8(int adr) const;
    void lcd_set8(int adr, uint8_t val);
    uint8_t lcd_instruction(int cmd);

    void attach();
    void sync_pages();
    void pushPins();
    bool pinval(int pin) const;
    int pin11vals() const;
    static uint8_t pin(z80 *z, uint8_t port);
    static void pout(z80 *z, uint8_t port, uint8_t v);
    int inport(int a);
    void outport(int a, int v);
    uint8_t get_key() const;
    void int1();
    void slice_tail(uint32_t cycles);
};

} // namespace g850