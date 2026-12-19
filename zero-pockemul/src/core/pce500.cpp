// pockemul-zero core: SHARP PC-E500 (SC62015 pocket computer).
//
// Qt-free port of PockEmul:
//   src/machine/sharp/e500.cpp     (Ce500: memory map, LCDC glue, key matrix, interrupts)
//   src/cpu/sc62015.cpp            (SC62015 CPU core, see sc62015.h / sc62015_impl.inc)
//   src/cpu/hd61102.cpp            (HD61102 LCD controller, shared with the PC-1600 port)
//   src/lcd/Lcdc_e500.cpp          (240x32 dot LCD from the two HD61102 VRAMs)
//
// ROM: s3.rom (PC-E500 / E550 system ROM 7.3, 262144 B) loaded at 0xC0000.
//      s3-8.3-E500S.rom (E500S) also fits (262144 B).
#include "vm.h"
#include "sc62015.h"
#include "g850.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <vector>
#include <string>

namespace {

using namespace pz;
using g850::Machine;

static const int kClockHz = 3072000 / 3; // 1024000 Hz, as PockEmul Ce500::setfrequency(3072000/3)
static const uint32_t kMemSize = 0x100000;

// PockEmul Inter.h
enum { INT_FAST = 0x01, INT_SLOW = 0x02, INT_KEY = 0x04, INT_ONKEY = 0x08 };
// PockEmul Keyb.h key ids used by the PC-E500 key matrix
enum {
    K_BRK = 0x03, K_DA = 0x04, K_UA = 0x05, K_LA = 0x06, K_RA = 0x07, K_INS = 0x09, K_DEL = 0x0a,
    K_RET = 0x0d, K_SHT = 0x11, K_SHT2 = 0x12, K_SML = 0x14,
    K_POW_OFF = 0xc8, K_CTRL = 0xd5, K_BS = 0xd6, K_MENU = 0xda, K_EXTMENU = 0xdb, K_KANA = 0xdc,
    K_STO = 0xdd, K_RCL = 0xde, K_SIGN = 0xe0, K_BASIC = 0xe2, K_SQR = 0xe3, K_ROOT = 0xe4,
    K_POT = 0xe5, K_EXP = 0xe6, K_XM = 0xe7, K_STAT = 0xe8, K_1X = 0xe9, K_LOG = 0xea, K_LN = 0xeb,
    K_DEG = 0xec, K_HEX = 0xed, K_MPLUS = 0xee, K_CCE = 0xef, K_FSE = 0xf0, K_TAN = 0xf1,
    K_COS = 0xf2, K_SIN = 0xf3, K_HYP = 0xf4, K_RM = 0xf5, K_F1 = 0xf6, K_F2 = 0xf7,
    K_F3 = 0xf8, K_F4 = 0xf9, K_F5 = 0xfa, K_MOD = 0x08, K_BLANK = 0xae, K_0 = 0xa0
};

// ---------------------------------------------------------------- HD61102 LCD controller
struct Hd61102 {
    bool on_off = false;
    uint8_t displaySL = 0, Xadr = 0, Yadr = 0, status = 0;
    uint8_t imem[0x200] = {};
    bool hasCmd = false;
    uint64_t lastCmdState = 0;

    void init() {
        on_off = false;
        displaySL = Xadr = Yadr = status = 0;
        memset(imem, 0, sizeof imem);
        hasCmd = false;
        lastCmdState = 0;
    }
    uint8_t instruction(int cmd, uint64_t st) {
        if (hasCmd && st >= lastCmdState && (st - lastCmdState) < 7) {
            status |= 0x80;
            return 0;
        }
        status &= 0x7f;
        lastCmdState = st;
        hasCmd = true;
        if ((cmd & 0x300) == 0x300) {
            uint8_t v = imem[Xadr * 0x40 + (Yadr == 0 ? 63 : Yadr - 1)];
            Yadr = (uint8_t)((Yadr + 1) & 0x3f);
            return v;
        }
        if ((cmd & 0x300) == 0x200) return (uint8_t)(status | (on_off ? 0x00 : 0x20));
        if ((cmd & 0x100) == 0x100) {
            imem[Xadr * 0x40 + Yadr] = (uint8_t)(cmd & 0xff);
            Yadr = (uint8_t)((Yadr + 1) & 0x3f);
            return 0;
        }
        if ((cmd & 0xc0) == 0xc0) { displaySL = (uint8_t)(cmd & 0x3f); return 0; }
        if ((cmd & 0xb8) == 0xb8) { Xadr = (uint8_t)(cmd & 0x07); return 0; }
        if ((cmd & 0x40) == 0x40) { Yadr = (uint8_t)(cmd & 0x3f); return 0; }
        if ((cmd & 0x3e) == 0x3e) { on_off = (cmd & 0x01) != 0; return 0; }
        return 0;
    }
    int computeSL(int ord) const {
        int y = ord - (int)displaySL;
        if (y < 0) y += 64;
        return y;
    }
};

} // namespace

// ================================================================ machine
class Pce500 : public Vm {
public:
    Pce500() : cpu_(this) { mem_.assign(kMemSize, 0xff); reset(); }

    const char *id() const override { return "pce500"; }
    int width() const override { return 240; }
    int height() const override { return 32; }
    int clockHz() const override { return kClockHz; }
    int romBanks() const override { return 8; }
    uint32_t romHash() const override { return romHash_; }

    // ---- bus used by Sc62015 (on a copy of PockEmul CpcXXXX::Get_*/Set_*)
    uint64_t state = 0;

    uint8_t fetch(uint32_t adr) {
        uint8_t v = rd8(adr);
        return v;
    }
    uint8_t rd8(uint32_t adr) {
        adr &= 0xFFFFF;
        memMirror(&adr);
        if (adr <= 0xFFFF && (adr & 0x6000) == 0x2000) {
            return disp((int)(adr & 15), 0);
        }
        if (adr <= 0xFFFF) return 0;
        return mem_[adr];
    }
    uint16_t rd16(uint32_t adr) { return (uint16_t)(rd8(adr) | (rd8(adr + 1) << 8)); }
    uint32_t rd20(uint32_t adr) { return (uint32_t)(rd8(adr) | (rd8(adr + 1) << 8) | (rd8(adr + 2) << 16)) & MASK_20; }
    uint32_t rd24(uint32_t adr) { return (uint32_t)(rd8(adr) | (rd8(adr + 1) << 8) | (rd8(adr + 2) << 16)) & MASK_24; }

    void wr8(uint32_t adr, uint8_t d) {
        adr &= 0xFFFFF;
        memMirror(&adr);
        if (adr <= 0xFFFF) {
            if ((adr & 0x6000) == 0x2000) {
                adr &= 0x200f;
                disp((int)(adr & 15), d);
            }
            return;
        }
        if (adr >= 0x20000 && adr <= 0x3FFFF) return; // card ROM area
        if (adr >= 0x40000 && adr <= 0xBFFFF) { mem_[adr] = d; return; } // RAM S1 / internal RAM
        // 0xC0000..0xFFFFF: system ROM S3, writes ignored
    }
    void wr16(uint32_t adr, uint16_t d) { wr8(adr, (uint8_t)d); wr8(adr + 1, (uint8_t)(d >> 8)); }
    void wr20(uint32_t adr, uint32_t d) { wr8(adr, (uint8_t)d); wr8(adr + 1, (uint8_t)(d >> 8)); wr8(adr + 2, (uint8_t)((d >> 16) & MASK_4)); }
    void wr24(uint32_t adr, uint32_t d) { wr8(adr, (uint8_t)d); wr8(adr + 1, (uint8_t)(d >> 8)); wr8(adr + 2, (uint8_t)(d >> 16)); }

    // ---- Vm interface
    bool load(const uint8_t *rom, size_t size) override {
        if (!rom || size != 0x40000) return false;
        std::fill(mem_.begin(), mem_.end(), (uint8_t)0xff);
        memcpy(&mem_[0xC0000], rom, 0x40000);
        romHash_ = 2166136261u;
        for (size_t i = 0; i < size; i++) romHash_ = (romHash_ ^ rom[i]) * 16777619u;
        reset();
        return true;
    }

    void reset() override {
        // RAM areas only (0x00000-0xBFFFF); 0xC0000-0xFFFFF holds the loaded system ROM
        std::fill(mem_.begin(), mem_.begin() + 0xC0000, (uint8_t)0xff);
        state = 0;
        memset(keyDown_, 0, sizeof keyDown_);
        lcd1.init();
        lcd2.init();
        memset(cpu_.imem, 0, sizeof cpu_.imem);
        cpu_.halt = false;
        cpu_.off = false;
        cpu_.CallSubLevel = 0;
        powered_ = false;
    }

    void run(uint32_t cycles) override {
        uint64_t target = state + cycles;
        while (state < target) {
            uint64_t before = state;
            tick();
            if (state == before) state += 1;
        }
    }

    void key(int gk, bool down) override {
        int id = mapKey(gk);
        if (id < 0) return;
        bool was = keyDown_[id & 0xff];
        keyDown_[id & 0xff] = down;
        // The PC-E500 is powered on by the ON/BREAK key (PockEmul Ce500::TurnON).
        if (down && !was && id == K_BRK && !powered_) {
            powered_ = true;
            cpu_.halt = false;
            cpu_.off = false;
            cpu_.Reset();
        }
    }
    void releaseKeys() override { memset(keyDown_, 0, sizeof keyDown_); }

    void pixels(uint8_t *out) const override {
        memset(out, 0, 240 * 32);
        auto px = [&](int x, int y) { if (x >= 0 && x < 240 && y >= 0 && y < 32) out[y * 240 + x] = 1; };
        if (lcd2.on_off) {
            for (int i = 0; i < 64; i++)
                for (int j = 0; j < 8; j++) {
                    uint8_t data = lcd2.imem[j * 0x40 + i];
                    for (int b = 0; b < 8; b++) {
                        if (!((data >> b) & 1)) continue;
                        int y = lcd2.computeSL(j * 8 + b);
                        if (y < 32) px(i, y);
                        int y2 = lcd2.computeSL(j * 8 + b - 32);
                        if (y2 >= 0 && y2 < 32) px(239 - i, y2);
                    }
                }
        }
        if (lcd1.on_off) {
            for (int i = 0; i < 56; i++)
                for (int j = 0; j < 8; j++) {
                    uint8_t data = lcd1.imem[j * 0x40 + i];
                    for (int b = 0; b < 8; b++) {
                        if (!((data >> b) & 1)) continue;
                        int y = lcd1.computeSL(j * 8 + b);
                        if (y < 32) px(64 + i, y);
                        int y2 = lcd1.computeSL(j * 8 + b - 32);
                        if (y2 >= 0 && y2 < 32) px(175 - i, y2);
                    }
                }
        }
    }

private:
    Sc62015 cpu_;
    std::vector<uint8_t> mem_;
    uint32_t romHash_ = 0;
    Hd61102 lcd1, lcd2;
    bool keyDown_[256] = {};
    bool powered_ = false;

    // Ce500::MemMirror: 0x80000-0xBFFFF mirrors the 32 KB internal RAM at 0xB8000.
    static void memMirror(uint32_t *d) {
        if (*d >= 0x80000 && *d <= 0xBFFFF) {
            *d = (*d & 0x7fff) | 0xB8000;
        }
    }

    // Ce500::disp
    uint8_t disp(int cmd, uint32_t data) {
        switch (cmd) {
        case 6: lcd2.instruction(0x100 | (int)data, state); break;
        case 0xa: lcd1.instruction(0x100 | (int)data, state); break;
        case 4: lcd2.instruction((int)data, state); break;
        case 8: lcd1.instruction((int)data, state); break;
        case 0: lcd1.instruction((int)data, state); lcd2.instruction((int)data, state); break;
        case 2: lcd1.instruction(0x100 | (int)data, state); lcd2.instruction(0x100 | (int)data, state); break;
        case 7: return lcd2.instruction(0x300, state);
        case 0xb: return lcd1.instruction(0x300, state);
        default: break;
        }
        return 0;
    }

    // g850 GK code -> PockEmul PC-E500 key id (-1 = unmapped)
    // NOTE: g850::Machine::GK_* follow the G850 physical key order (Q W E R T Y U ...),
    // they are NOT alphabetical, so every key needs an explicit entry.
    static int mapKey(int gk) {
        using G = g850::Machine;
        switch (gk) {
        case G::GK_Q: return 'Q'; case G::GK_W: return 'W'; case G::GK_E: return 'E';
        case G::GK_R: return 'R'; case G::GK_T: return 'T'; case G::GK_Y: return 'Y';
        case G::GK_U: return 'U'; case G::GK_I: return 'I'; case G::GK_O: return 'O';
        case G::GK_P: return 'P'; case G::GK_A: return 'A'; case G::GK_S: return 'S';
        case G::GK_D: return 'D'; case G::GK_F: return 'F'; case G::GK_G: return 'G';
        case G::GK_H: return 'H'; case G::GK_J: return 'J'; case G::GK_K: return 'K';
        case G::GK_L: return 'L'; case G::GK_Z: return 'Z'; case G::GK_X: return 'X';
        case G::GK_C: return 'C'; case G::GK_V: return 'V'; case G::GK_B: return 'B';
        case G::GK_N: return 'N'; case G::GK_M: return 'M';
        case G::GK_0: return '0'; case G::GK_1: return '1'; case G::GK_2: return '2';
        case G::GK_3: return '3'; case G::GK_4: return '4'; case G::GK_5: return '5';
        case G::GK_6: return '6'; case G::GK_7: return '7'; case G::GK_8: return '8';
        case G::GK_9: return '9';
        case G::GK_COMMA: return ',';
        case G::GK_PERIOD: return '.';
        case G::GK_SEMICOLON: return ';';
        case G::GK_PLUS: return '+';
        case G::GK_MINUS: return '-';
        case G::GK_ASTER: return '*';
        case G::GK_SLASH: return '/';
        case G::GK_EQUAL: return '=';
        case G::GK_LKAKKO: return '(';
        case G::GK_RKAKKO: return ')';
        case G::GK_SPACE: return ' ';
        case G::GK_RETURN: return K_RET;
        case G::GK_BREAK: return K_BRK;
        case G::GK_OFF: return K_POW_OFF;
        case G::GK_2NDF: return K_SHT;
        case G::GK_SHIFT: return K_SHT2;
        case G::GK_BASIC: return K_BASIC;
        case G::GK_CLS: return K_CCE;
        case G::GK_UP: return K_UA;
        case G::GK_DOWN: return K_DA;
        case G::GK_LEFT: return K_LA;
        case G::GK_RIGHT: return K_RA;
        case G::GK_ANS: return K_KANA;      // ANS key = K_KANA in e500.map (0xdc)
        case G::GK_KANA: return K_HEX;
        case G::GK_INSERT: return K_INS;
        case G::GK_BACKSPACE: return K_BS;
        case G::GK_SIN: return K_SIN;
        case G::GK_COS: return K_COS;
        case G::GK_TAN: return K_TAN;
        case G::GK_LN: return K_LN;
        case G::GK_LOG: return K_LOG;
        case G::GK_SQR: return K_ROOT;      // sqrt(x)
        case G::GK_SQU: return K_SQR;       // x^2
        case G::GK_DEG: return K_DEG;
        case G::GK_FE: return K_FSE;
        case G::GK_MPLUS: return K_MPLUS;
        case G::GK_RCM: return K_XM;
        case G::GK_CONST: return K_STAT;
        case G::GK_HAT: return K_POT;       // x^y
        // PF1..PF5: Cardputer Zero G850 key layer has no PF keys (its F1..F6 share the
        // SIN/COS/TAN/LN/LOG/SQR keys), so the PF row sits on the Alt+W/U/I/P/N codes.
        case G::GK_TEXT: return K_F1;
        case G::GK_MDF: return K_F2;
        case G::GK_CAPS: return K_F3;
        case G::GK_PI: return K_F4;
        case G::GK_NPR: return K_F5;
        default: return -1;
        }
    }

    bool isKey(int id) const { return keyDown_[id & 0xff]; }

    // Ce500::getKey (matrix strobe in IMEM_KOH/IMEM_KOL -> IMEM_KI)
    void getKey() {
        uint8_t data = 0;
        uint32_t ks = ((uint32_t)cpu_.imem[IMEM_KOH] << 8) + cpu_.imem[IMEM_KOL];
        if (ks & 1) {
            if (isKey(K_EXTMENU)) data |= 0x01;
            if (isKey('Q'))       data |= 0x02;
            if (isKey(K_MENU))    data |= 0x04;
            if (isKey('A'))       data |= 0x08;
            if (isKey(K_BASIC))   data |= 0x10;
            if (isKey('Z'))       data |= 0x20;
            if (isKey(K_SHT2))    data |= 0x40;
            if (isKey(K_CTRL))    data |= 0x80;
        }
        if (ks & 2) {
            if (isKey('W'))       data |= 0x01;
            if (isKey('E'))       data |= 0x02;
            if (isKey('S'))       data |= 0x04;
            if (isKey('D'))       data |= 0x08;
            if (isKey('X'))       data |= 0x10;
            if (isKey('C'))       data |= 0x20;
            if (isKey(K_SML))     data |= 0x40;
            if (isKey(K_KANA))    data |= 0x80;
        }
        if (ks & 4) {
            if (isKey('R'))       data |= 0x01;
            if (isKey('T'))       data |= 0x02;
            if (isKey('F'))       data |= 0x04;
            if (isKey('G'))       data |= 0x08;
            if (isKey('V'))       data |= 0x10;
            if (isKey('B'))       data |= 0x20;
            if (isKey(' '))       data |= 0x40;
            if (isKey(K_DA))      data |= 0x80;
        }
        if (ks & 8) {
            if (isKey('Y'))       data |= 0x01;
            if (isKey('U'))       data |= 0x02;
            if (isKey('H'))       data |= 0x04;
            if (isKey('J'))       data |= 0x08;
            if (isKey('N'))       data |= 0x10;
            if (isKey('M'))       data |= 0x20;
            if (isKey(K_UA))      data |= 0x40;
            if (isKey(K_LA))      data |= 0x80;
        }
        if (ks & 0x10) {
            if (isKey('I'))       data |= 0x01;
            if (isKey('O'))       data |= 0x02;
            if (isKey('K'))       data |= 0x04;
            if (isKey('L'))       data |= 0x08;
            if (isKey(','))       data |= 0x10;
            if (isKey(';'))       data |= 0x20;
            if (isKey(K_RA))      data |= 0x40;
            if (isKey(K_RET))     data |= 0x80;
        }
        if (ks & 0x20) {
            if (isKey(K_RCL))     data |= 0x01;
            if (isKey(K_HYP))     data |= 0x02;
            if (isKey(K_HEX))     data |= 0x04;
            if (isKey(K_EXP))     data |= 0x08;
            if (isKey('7'))       data |= 0x10;
            if (isKey('4'))       data |= 0x20;
            if (isKey('1'))       data |= 0x40;
            if (isKey('0'))       data |= 0x80;
        }
        if (ks & 0x40) {
            if (isKey(K_STO))     data |= 0x01;
            if (isKey(K_SIN))     data |= 0x02;
            if (isKey(K_DEG))     data |= 0x04;
            if (isKey(K_POT))     data |= 0x08;
            if (isKey('8'))       data |= 0x10;
            if (isKey('5'))       data |= 0x20;
            if (isKey('2'))       data |= 0x40;
            if (isKey(K_SIGN))    data |= 0x80;
        }
        if (ks & 0x80) {
            if (isKey(K_CCE))     data |= 0x01;
            if (isKey(K_COS))     data |= 0x02;
            if (isKey(K_LN))      data |= 0x04;
            if (isKey(K_ROOT))    data |= 0x08;
            if (isKey('9'))       data |= 0x10;
            if (isKey('6'))       data |= 0x20;
            if (isKey('3'))       data |= 0x40;
            if (isKey('.'))       data |= 0x80;
        }
        if (ks & 0x100) {
            if (isKey(K_STAT))    data |= 0x01;
            if (isKey(K_TAN))     data |= 0x02;
            if (isKey(K_LOG))     data |= 0x04;
            if (isKey(K_SQR))     data |= 0x08;
            if (isKey('/'))       data |= 0x10;
            if (isKey('*'))       data |= 0x20;
            if (isKey('-'))       data |= 0x40;
            if (isKey('+'))       data |= 0x80;
        }
        if (ks & 0x200) {
            if (isKey(')'))       data |= 0x01;
            if (isKey(K_FSE))     data |= 0x02;
            if (isKey(K_1X))      data |= 0x04;
            if (isKey('('))       data |= 0x08;
            if (isKey(K_DEL))     data |= 0x10;
            if (isKey(K_BS))      data |= 0x20;
            if (isKey(K_INS))     data |= 0x40;
            if (isKey('='))       data |= 0x80;
        }
        if (ks & 0x400) {
            if (isKey('P'))       data |= 0x01;
            if (isKey(K_SHT))     data |= 0x02;
            if (isKey(K_F5))      data |= 0x04;
            if (isKey(K_F4))      data |= 0x08;
            if (isKey(K_F3))      data |= 0x10;
            if (isKey(K_F2))      data |= 0x20;
            if (isKey(K_F1))      data |= 0x40;
        }
        if (ks & 0x800) {
            if (isKey(K_POW_OFF)) data |= 0x01;
            if (isKey(K_BRK))     data |= 0x02;
        }
        if (isKey(K_BRK)) {
            cpu_.opr_imem(IMEM_ISR, OPR_OR, INT_ONKEY);
            cpu_.setImemBit(IMEM_SSR, 4, 1);
        } else {
            cpu_.setImemBit(IMEM_SSR, 4, 0);
        }
        if (data) cpu_.opr_imem(IMEM_ISR, OPR_OR, INT_KEY);
        cpu_.imem[IMEM_KI] = data;
    }

    void tick() {
        if (!powered_) { state += 4; return; }
        if (cpu_.off) {
            // software power off: only the ON/BREAK key wakes the machine
            getKey();
            if (cpu_.get_imem(IMEM_ISR) & INT_ONKEY) cpu_.off = false;
            else { state += 4; return; }
        }
        getKey();
        if (cpu_.get_imem(IMEM_ISR)) cpu_.halt = false;
        uint8_t imr = (uint8_t)cpu_.get_imem(IMEM_IMR), isr = (uint8_t)cpu_.get_imem(IMEM_ISR);
        if ((imr & 0x80) && (imr & isr)) {
            uint32_t s = cpu_.get_reg(REG_S);
            cpu_.set_reg(REG_S, s - SIZE_20 - 2);
            uint32_t ns = cpu_.get_reg(REG_S);
            wr20(ns + 2, cpu_.get_reg(REG_P));
            wr8(ns + 1, (uint8_t)cpu_.get_reg(REG_F));
            wr8(ns, imr);
            cpu_.opr_imem(IMEM_IMR, OPR_AND, 0x7f);
            cpu_.set_reg(REG_P, rd20(VECT_IR));
        }
        cpu_.step();
    }
};

#include "sc62015_impl.inc"

namespace pz {
Vm *createE500Vm() { return new Pce500(); }
}