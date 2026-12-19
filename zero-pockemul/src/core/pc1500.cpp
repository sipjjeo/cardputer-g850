// pockemul-zero core: SHARP PC-1500 (and PC-1500A style ROMs) machine.
//
// Qt-free re-implementation of PockEmul's SHARP PC-1500:
//   src/machine/sharp/pc1500.cpp   (Cpc15XX: memory map, LH5810 hookup, key matrix)
//   src/cpu/lh5810.cpp             (LH5810 I/O + interrupt controller, serial part omitted)
//   src/lcd/Lcdc_pc1500.cpp        (156x7 LCD dot mapping from VRAM at 0x7600)
// CPU: lh5801.cpp (LH5801) — ported from PockEmul src/cpu/lh5801.cpp.
#include "vm.h"
#include "lh5801.h"
#include "g850.h"

#include <cstring>
#include <vector>

namespace {

struct Lh5810 {
    enum Reg { RESET = 0, U, L, G, MSK, IF, DDA, DDB, OPA, OPB, OPC, F };
    uint8_t r_reset = 0, r_g = 0, r_u = 0, r_l = 0, r_msk = 0, r_if = 0;
    uint8_t r_dda = 0, r_ddb = 0, r_opa = 0, r_opb = 0, r_opc = 0, r_f = 0;
    bool IRQ = false, INT = false, SDO = false, SDI = false, CLI = false, CLO = false;
    bool New_L = false, New_G = false, New_F = false, New_OPC = false;
    int FX = 0, FY = 0;

    void Reset() {
        r_g = r_msk = r_if = r_opa = r_opb = r_opc = 0;
        r_f = 0;
        r_dda = r_ddb = 0;
        SDO = SDI = CLI = CLO = false;
        New_L = false;
        New_G = New_F = true;
        INT = false;
    }
    uint8_t GetReg(int reg) const {
        switch (reg) {
        case U: return r_u;
        case L: return r_l;
        case G: return r_g;
        case MSK: {
            uint8_t t = r_msk;
            if (IRQ) t |= 0x10;
            if (r_opb & 0x80) t |= 0x20;
            if (SDI) t |= 0x40;
            if (CLI) t |= 0x80;
            return t;
        }
        case IF: return r_if;
        case DDA: return r_dda;
        case DDB: return r_ddb;
        case OPA: return r_opa & ~r_dda;
        case OPB: return r_opb & ~r_ddb;
        case OPC: return r_opc;
        case F: return r_f;
        default: return 0;
        }
    }
    void SetReg(int reg, uint8_t data) {
        switch (reg) {
        case RESET: r_reset = data; break;
        case U: r_u = data; break;
        case L: New_L = true; r_l = data; break;
        case G: New_G = true; r_g = data; break;
        case MSK: r_msk = data & 0x0F; break;
        case IF: r_if = (r_if & 0xFC) | (data & 0x03); break;
        case DDA: r_dda = data; break;
        case DDB: r_ddb = data; break;
        case OPA: r_opa = (r_opa & ~r_dda) | (data & r_dda); break;
        case OPB: r_opb = (r_opb & ~r_ddb) | (data & r_ddb); break;
        case OPC: New_OPC = true; r_opc = data; break;
        case F: New_F = true; r_f = data; break;
        default: break;
        }
    }
    void setBit(int reg, int bitMask, bool value) {
        uint8_t *r = nullptr;
        switch (reg) {
        case IF: r = &r_if; break;
        default: return;
        }
        if (value) *r |= bitMask; else *r &= ~bitMask;
    }
    void step() {
        INT = false;
        if (New_F) {
            FX = r_f & 0x07;
            FY = (r_f >> 3) & 0x07;
            New_F = false;
        }
        if (New_G) New_G = false;
        if (New_L) {
            setBit(IF, 0x08, false); // writing L clears the TD bit
            New_L = false;
        }
        if (IRQ) r_if |= 0x01;
        if (r_opb & 0x80) r_if |= 0x02;
        if (((r_msk & 0x01) && IRQ) || ((r_msk & 0x02) && (r_opb & 0x80))) INT = true;
    }
};

class Pc1500 : public pz::Vm, public LH5801Host {
public:
    Pc1500() : cpu(this) { mem.assign(0x20000, 0xFF); }

    const char *id() const override { return "pc1500"; }

    bool load(const uint8_t *rom, size_t size) override {
        // System ROM: 16 KB mapped at 0xC000..0xFFFF (SYS1500.ROM / SYS1500A.ROM).
        if (size != 0x4000) return false;
        romHash_ = 2166136261u;
        for (size_t i = 0; i < size; i++) romHash_ = (romHash_ ^ rom[i]) * 16777619u;
        mem.assign(0x20000, 0xFF);
        memcpy(&mem[0xC000], rom, 0x4000);
        reset();
        return true;
    }

    void reset() override {
        // 2 KB internal RAM, VRAM (0x7600-0x77FF) and work RAM (0x7800-0x7BFF)
        memset(&mem[0x4000], 0xFF, 0x800);
        memset(&mem[0x7600], 0x00, 0x400);
        memset(&mem[0x7800], 0x00, 0x400);
        memset(matrix, 0, sizeof matrix);
        lh = Lh5810();
        lh.Reset();
        state = 0;
        cpu.Reset();
    }

    void run(uint32_t cycles) override {
        uint32_t budget = cycles;
        while (budget > 0) {
            uint64_t before = state;
            cpu.step();
            lh.step();
            if (lh.INT) cpu.lh5801.IR2 = true;
            uint64_t used = state - before;
            if (used == 0) used = 4;
            budget = (used >= budget) ? 0 : budget - (uint32_t)used;
        }
    }

    void key(int gk, bool down) override {
        for (const KeyPos &k : kKeys) {
            if (k.gk == gk) {
                if (down) matrix[k.row] |= (uint8_t)(1u << k.bit);
                else matrix[k.row] &= (uint8_t)~(1u << k.bit);
            }
        }
    }

    void releaseKeys() override { memset(matrix, 0, sizeof matrix); }

    void pixels(uint8_t *out) const override {
        memset(out, 0, 156 * 7);
        for (int half = 0; half < 2; half++) {
            uint32_t base = half == 0 ? 0x7600 : 0x7700;
            for (int ind = 0; ind < 0x4D; ind += 2) {
                uint32_t adr = base + ind;
                uint8_t a = mem[adr], b = mem[adr + 1];
                uint8_t lo = (uint8_t)((a & 0x0F) | ((b & 0x0F) << 4));
                uint8_t hi = (uint8_t)((a >> 4) | ((b & 0xF0)));
                int x0 = (ind >> 1) + (half ? 39 : 0);
                int x1 = x0 + 78;
                for (int bit = 0; bit < 7; bit++) {
                    out[bit * 156 + x0] = (lo >> bit) & 1;
                    out[bit * 156 + x1] = (hi >> bit) & 1;
                }
            }
        }
    }

    int width() const override { return 156; }
    int height() const override { return 7; }
    int clockHz() const override { return 1300000; }
    int romBanks() const override { return 1; }
    uint32_t romHash() const override { return romHash_; }

    // ---- LH5801Host ----
    uint8_t rd(uint32_t adr) override {
        adr = mirror(adr);
        if (adr >= 0x4000 && adr <= 0x47FF) return mem[adr];
        if (adr <= 0x5FFF) return 0xFF; // expansion memory not present
        if (adr >= 0x7600 && adr <= 0x77FF) return mem[adr];
        if (adr >= 0x7800 && adr <= 0x7BFF) return mem[adr];
        if (adr >= 0xC000 && adr <= 0xFFFF) return mem[adr];
        if (adr >= 0x1F000 && adr <= 0x1F00F) return lhRead(adr);
        if (adr >= 0x8000 && adr <= 0xBFFF) return 0xFF;
        if (adr >= 0x10000 && adr <= 0x1FFFF) return 0xFF;
        if (adr < 0x20000) return mem[adr];
        return 0xFF;
    }

    void wr(uint32_t adr, uint8_t data) override {
        adr = mirror(adr);
        if (adr >= 0x4000 && adr <= 0x47FF) { mem[adr] = data; return; }
        if (adr <= 0x5FFF) return; // expansion RAM absent
        if (adr >= 0x7600 && adr <= 0x7BFF) { mem[adr] = data; return; }
        if (adr >= 0x1F000 && adr <= 0x1F00F) { lhWrite(adr, data); return; }
        // 0x6000-0x75FF, 0x7C00-0xFFFF, 0x8000+ writes: ignored (or no module attached)
    }

    uint8_t in8(uint32_t port) override {
        // ITA: keyboard matrix, selected by the DDA strobe register (active low)
        (void)port;
        uint8_t dda = lh.r_dda;
        uint8_t data = 0;
        for (int row = 0; row < 8; row++)
            if (dda & (1u << row)) data |= matrix[row];
        return (uint8_t)(data ^ 0xFF);
    }

private:
    struct KeyPos { int gk; uint8_t row, bit; };
    static constexpr KeyPos kKeys[] = {
        // row 0 (DDA bit0)
        {g850::Machine::GK_2, 0, 0}, {g850::Machine::GK_5, 0, 1}, {g850::Machine::GK_8, 0, 2},
        {g850::Machine::GK_H, 0, 3}, {g850::Machine::GK_SHIFT, 0, 4}, {g850::Machine::GK_Y, 0, 5},
        {g850::Machine::GK_N, 0, 6}, {g850::Machine::GK_UP, 0, 7},
        // row 1
        {g850::Machine::GK_PERIOD, 1, 0}, {g850::Machine::GK_MINUS, 1, 1}, {g850::Machine::GK_OFF, 1, 2},
        {g850::Machine::GK_S, 1, 3}, {g850::Machine::GK_SIN, 1, 4}, {g850::Machine::GK_W, 1, 5},
        {g850::Machine::GK_X, 1, 6},
        // row 2
        {g850::Machine::GK_1, 2, 0}, {g850::Machine::GK_4, 2, 1}, {g850::Machine::GK_7, 2, 2},
        {g850::Machine::GK_J, 2, 3}, {g850::Machine::GK_LOG, 2, 4}, {g850::Machine::GK_U, 2, 5},
        {g850::Machine::GK_M, 2, 6}, {g850::Machine::GK_0, 2, 7},
        // row 3
        {g850::Machine::GK_RKAKKO, 3, 0}, {g850::Machine::GK_L, 3, 1}, {g850::Machine::GK_O, 3, 2},
        {g850::Machine::GK_K, 3, 3}, {g850::Machine::GK_SQR, 3, 4}, {g850::Machine::GK_I, 3, 5},
        {g850::Machine::GK_LKAKKO, 3, 6}, {g850::Machine::GK_RETURN, 3, 7},
        // row 4
        {g850::Machine::GK_PLUS, 4, 0}, {g850::Machine::GK_ASTER, 4, 1}, {g850::Machine::GK_SLASH, 4, 2},
        {g850::Machine::GK_D, 4, 3}, {g850::Machine::GK_COS, 4, 4}, {g850::Machine::GK_E, 4, 5},
        {g850::Machine::GK_C, 4, 6}, {g850::Machine::GK_RCM, 4, 7},
        // row 5
        {g850::Machine::GK_EQUAL, 5, 0}, {g850::Machine::GK_LEFT, 5, 1}, {g850::Machine::GK_P, 5, 2},
        {g850::Machine::GK_F, 5, 3}, {g850::Machine::GK_TAN, 5, 4}, {g850::Machine::GK_R, 5, 5},
        {g850::Machine::GK_V, 5, 6}, {g850::Machine::GK_SPACE, 5, 7},
        // row 6
        {g850::Machine::GK_RIGHT, 6, 0}, {g850::Machine::GK_MDF, 6, 1}, {g850::Machine::GK_CLS, 6, 2},
        {g850::Machine::GK_A, 6, 3}, {g850::Machine::GK_2NDF, 6, 4}, {g850::Machine::GK_Q, 6, 5},
        {g850::Machine::GK_Z, 6, 6}, {g850::Machine::GK_CAPS, 6, 7},
        // row 7
        {g850::Machine::GK_3, 7, 0}, {g850::Machine::GK_6, 7, 1}, {g850::Machine::GK_9, 7, 2},
        {g850::Machine::GK_G, 7, 3}, {g850::Machine::GK_LN, 7, 4}, {g850::Machine::GK_T, 7, 5},
        {g850::Machine::GK_B, 7, 6}, {g850::Machine::GK_DOWN, 7, 7},
        // extras: backspace -> CLS/MODE side, ESC tap (BREAK) -> MODE
        {g850::Machine::GK_BASIC, 6, 1}, {g850::Machine::GK_BREAK, 6, 2}, {g850::Machine::GK_FE, 6, 4},
    };

    static uint32_t mirror(uint32_t d) {
        if (d >= 0x7000 && d <= 0x75FF) d = 0x7600 | (d & 0x1FF);
        else if (d >= 0x7C00 && d <= 0x7FFF) d -= 0x400;
        return d;
    }

    uint8_t lhRead(uint32_t adr) {
        switch (adr) {
        case 0x1F005: return lh.GetReg(Lh5810::U);
        case 0x1F006: return lh.GetReg(Lh5810::L);
        case 0x1F007: return lh.GetReg(Lh5810::F);
        case 0x1F008: return lh.GetReg(Lh5810::OPC);
        case 0x1F009: return lh.GetReg(Lh5810::G);
        case 0x1F00A: return lh.GetReg(Lh5810::MSK);
        case 0x1F00B: return lh.GetReg(Lh5810::IF);
        case 0x1F00C: return lh.GetReg(Lh5810::DDA);
        case 0x1F00D: return lh.GetReg(Lh5810::DDB);
        case 0x1F00E: return lh.GetReg(Lh5810::OPA);
        case 0x1F00F: return lh.GetReg(Lh5810::OPB);
        default: return 0;
        }
    }
    void lhWrite(uint32_t adr, uint8_t data) {
        switch (adr) {
        case 0x1F004: lh.SetReg(Lh5810::RESET, data); break;
        case 0x1F005: lh.SetReg(Lh5810::U, data); break;
        case 0x1F006: lh.SetReg(Lh5810::L, data); break;
        case 0x1F007: lh.SetReg(Lh5810::F, data); break;
        case 0x1F008: lh.SetReg(Lh5810::OPC, data); break;
        case 0x1F009: lh.SetReg(Lh5810::G, data); break;
        case 0x1F00A: lh.SetReg(Lh5810::MSK, data); break;
        case 0x1F00B: lh.SetReg(Lh5810::IF, data); break;
        case 0x1F00C: lh.SetReg(Lh5810::DDA, data); break;
        case 0x1F00D: lh.SetReg(Lh5810::DDB, data); break;
        case 0x1F00E: lh.SetReg(Lh5810::OPA, data); break;
        case 0x1F00F: lh.SetReg(Lh5810::OPB, data); break;
        default: break;
        }
    }

    std::vector<uint8_t> mem;
    CLH5801 cpu;
    Lh5810 lh;
    uint8_t matrix[8] = {};
    uint32_t romHash_ = 0;
};

} // namespace

pz::Vm *pz::createPc1500Vm() { return new Pc1500(); }