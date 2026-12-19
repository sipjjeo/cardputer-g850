// pb1000.cpp - Casio PB-1000 (Hitachi HD61700) for pockemul-zero.
//
// Qt-free port of PockEmul:
//   src/machine/casio/pb1000.cpp      (Cpb1000: memory map, LCD glue, key matrix)
//   src/cpu/hd61700.cpp/.h           (HD61700 CPU core, see hd61700.cpp)
//   src/cpu/hd44352.cpp/.h           (HD44352 LCD controller)
//   src/lcd/Lcdc_pb1000.cpp          (192x32 dot LCD: 2 x 16 chars x 6 dots)
//   src/core/Inter.cpp               (Ctimer subset, see PbTimer in hd61700.h)
//
// ROM set (PockEmul resources/pb1000): rom0.bin 6144 B (CPU ROM @0x0000),
// rom1.bin 32768 B (@0x8000), chr.bin 2048 B (HD44352 charset, 0x800 used).
#include "vm.h"
#include "hd61700.h"
#include "hd44352.h"
#include "g850.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <strings.h>
#include <dirent.h>
#include <string>
#include <vector>

namespace {

using namespace pz;
using g850::Machine;

// PockEmul Keyb.h ids used by Cpb1000::getKey()
enum {
    K_BRK = 0x03, K_DA = 0x04, K_UA = 0x05, K_LA = 0x06, K_RA = 0x07, K_INS = 0x09,
    K_CLR = 0x0c, K_RET = 0x0d, K_SHT = 0x11, K_SHT2 = 0x12, K_SML = 0x14,
    K_POW_ON = 0xc7, K_POW_OFF = 0xc8, K_STOP = 0xd2, K_BS = 0xd6, K_MENU = 0xda,
    K_CAL = 0xe1, K_F1 = 0xf6,
    K_TS_00 = 0x100, K_TS_01 = 0x101, K_TS_02 = 0x102, K_TS_03 = 0x103,
    K_TS_10 = 0x110, K_TS_11 = 0x111, K_TS_12 = 0x112, K_TS_13 = 0x113,
    K_TS_20 = 0x120, K_TS_21 = 0x121, K_TS_22 = 0x122, K_TS_23 = 0x123,
    K_TS_30 = 0x130, K_TS_31 = 0x131, K_TS_32 = 0x132, K_TS_33 = 0x133,
    K_NEWALL = 0x200, K_LCKEY = 0x201, K_CALC = 0x202, K_MEMO = 0x203,
    K_OUT = 0x204, K_IN = 0x205, K_MEMO_IN = 0x206, K_ANS = 0x207, K_CON = 0x209
};

static const int kClockHz = 910000; // PockEmul Cpb1000::setfrequency(910000/1)
static const uint32_t kMemSize = 0x20000;

class Pb1000Vm : public Vm, public Pb1000Host {
public:
    CHD61700 cpu;
    CHD44352 lcd;
    uint8_t mem[kMemSize];
    bool keyHeld[0x400];
    bool shiftHeld = false;
    bool off = true;
    uint8_t pdi = 0xfb;        // I/O port (Cpb1000::readPort / writePort)
    uint8_t m_kb_matrix = 0;
    uint8_t adrBus = 0;
    uint32_t romHash_ = 0;
    std::vector<uint8_t> rom0_, rom1_, charset_;
    bool hasChr_ = false;

    Pb1000Vm() : cpu(this) {
        memset(mem, 0xff, sizeof mem);
        memset(keyHeld, 0, sizeof keyHeld);
    }

    // ------------------------------------------------------------ Pb1000Host
    void MemBank(uint32_t &d) {
        if (d >= 0x00C00 && d <= 0x00C0F) { adrBus = (uint8_t)d; d += 0xC00; }
    }
    // Cpb1000::Get_16rPC
    uint16_t Get_16rPC(uint32_t adr) override {
        return (uint16_t)((mem[adr] << 8) + mem[(adr + 1) & (kMemSize - 1)]);
    }
    // CpcXXXX::Get_PC -> Chk_Adr_R (MemBank only, always readable)
    uint8_t Get_PC(uint32_t adr) override {
        adr &= kMemSize - 1;
        // ROM0 (0x000-0xBFF) is a 16-bit word space (memdef ROM0 memorg=1):
        // data reads return the high byte of the word, like instruction fetch.
        if (adr < 0x0C00) return mem[adr << 1];
        MemBank(adr);
        return mem[adr];
    }
    uint32_t get_mem(uint32_t adr, int) override { return Get_PC(adr); }
    // CpcXXXX::Set_8 -> Cpb1000::Chk_Adr write filter
    void Set_8(uint32_t adr, uint8_t data) override {
        adr &= kMemSize - 1;
        MemBank(adr);
        bool ok = (adr >= 0x1800 && adr <= 0x180F) ||
                  (adr >= 0x06100 && adr <= 0x061FF) ||
                  (adr >= 0x06000 && adr <= 0x07FFF) ||
                  (adr >= 0x18000 && adr <= 0x1FFFF);
        if (ok) mem[adr] = data;
    }
    void lcdDataWrite(uint8_t d) override { lcd.data_write(d); }
    uint8_t lcdDataRead() override { return lcd.data_read(); }
    void lcdControlWrite(uint8_t d) override { lcd.control_write(d); }
    void lcdSync() override { lcd.sync(); }
    // port.pas WritePd only samples the port (OldPort); pdi is driven by peripherals
    void writePort(uint8_t d) override { (void)d; }
    uint8_t readPort() override { return pdi; }
    void setKey(uint16_t d) override { m_kb_matrix = (uint8_t)d; }

    // Cpb1000::getKey() with KEY(x) -> keyHeld[x]
    bool K(int c) const { return (c >= 0 && c < 0x400) && keyHeld[c]; }
    uint16_t getKey() override {
        uint32_t ko = 0;
        uint16_t data = 0;
        m_kb_matrix &= 0x0F;
        switch (m_kb_matrix) {
        case 0: return 0;
        case 13: ko = 0xffff; break;
        case 14:
        case 15: return 0;
        default: ko = (1u << (m_kb_matrix - 1)); break;
        }
        if (ko & 1) {
            if (K(K_POW_OFF)) data |= 0x20;
            if (K(K_BRK)) data |= 0x80;
        }
        if (ko & 0x02) {
            if (K(':')) data |= 0x01;
            if (K(';')) data |= 0x02;
            if (K('=')) data |= 0x04;
            if (K('&')) data |= 0x08;
            if (K('$')) data |= 0x10;
            if (K('"')) data |= 0x20;
            if (K(',')) data |= 0x80;
            if (K(K_MEMO_IN)) data |= 0x2000;
            if (K(K_IN)) data |= 0x4000;
            if (K(K_RET)) data |= 0x8000;
        }
        if (ko & 0x04) {
            if (K('Y')) data |= 0x01;
            if (K('T')) data |= 0x02;
            if (K('R')) data |= 0x04;
            if (K('E')) data |= 0x08;
            if (K('W')) data |= 0x10;
            if (K('Q')) data |= 0x20;
            if (K('U')) data |= 0x80;
            if (K(K_MEMO)) data |= 0x2000;
            if (K(K_OUT)) data |= 0x4000;
            if (K(K_RA)) data |= 0x8000;
        }
        if (ko & 0x08) {
            if (K('G')) data |= 0x01;
            if (K('F')) data |= 0x02;
            if (K('D')) data |= 0x04;
            if (K('S')) data |= 0x08;
            if (K('A')) data |= 0x10;
            if (K(K_SML)) data |= 0x20;
            if (K('H')) data |= 0x80;
            if (K(K_CAL)) data |= 0x2000;
            if (K(K_CALC)) data |= 0x4000;
            if (K(K_DA)) data |= 0x8000;
        }
        if (ko & 0x10) {
            if (K('N')) data |= 0x01;
            if (K('B')) data |= 0x02;
            if (K('V')) data |= 0x04;
            if (K('C')) data |= 0x08;
            if (K('X')) data |= 0x10;
            if (K('Z')) data |= 0x20;
            if (K('M')) data |= 0x80;
            if (K(K_MENU)) data |= 0x2000;
            if (K(K_LA)) data |= 0x4000;
            if (K(K_UA)) data |= 0x8000;
        }
        if (ko & 0x20) {
            if (K(K_CLR)) data |= 0x01;
            if (K(K_BS)) data |= 0x02;
            if (K(K_NEWALL)) data |= 0x04;
            if (K(K_INS)) data |= 0x08;
            if (K(K_STOP)) data |= 0x10;
            if (K(')')) data |= 0x20;
            if (K(K_CON)) data |= 0x80;
            if (K(K_LCKEY)) data |= 0x2000;
        }
        if (ko & 0x40) {
            if (K('7')) data |= 0x02;
            if (K('8')) data |= 0x04;
            if (K('9')) data |= 0x08;
            if (K('(')) data |= 0x10;
            if (K('/')) data |= 0x20;
            if (K('^')) data |= 0x80;
            if (K(K_TS_00)) data |= 0x1000;
            if (K(K_TS_01)) data |= 0x2000;
            if (K(K_TS_02)) data |= 0x4000;
            if (K(K_TS_03)) data |= 0x8000;
        }
        if (ko & 0x80) {
            if (K('O')) data |= 0x01;
            if (K('P')) data |= 0x02;
            if (K('4')) data |= 0x04;
            if (K('5')) data |= 0x08;
            if (K('6')) data |= 0x10;
            if (K('*')) data |= 0x20;
            if (K('I')) data |= 0x80;
            if (K(K_TS_10)) data |= 0x1000;
            if (K(K_TS_11)) data |= 0x2000;
            if (K(K_TS_12)) data |= 0x4000;
            if (K(K_TS_13)) data |= 0x8000;
        }
        if (ko & 0x100) {
            if (K('K')) data |= 0x01;
            if (K('L')) data |= 0x02;
            if (K('1')) data |= 0x04;
            if (K('2')) data |= 0x08;
            if (K('3')) data |= 0x10;
            if (K('+')) data |= 0x20;
            if (K('J')) data |= 0x80;
            if (K(K_TS_20)) data |= 0x1000;
            if (K(K_TS_21)) data |= 0x2000;
            if (K(K_TS_22)) data |= 0x4000;
            if (K(K_TS_23)) data |= 0x8000;
        }
        if (ko & 0x200) {
            if (K('0')) data |= 0x02;
            if (K('.')) data |= 0x04;
            if (K(K_ANS)) data |= 0x08;
            if (K(K_RET)) data |= 0x10;
            if (K('-')) data |= 0x20;
            if (K(' ')) data |= 0x80;
            if (K(K_TS_30)) data |= 0x1000;
            if (K(K_TS_31)) data |= 0x2000;
            if (K(K_TS_32)) data |= 0x4000;
            if (K(K_TS_33)) data |= 0x8000;
        }
        if (ko & 0x400) {
            if (shiftHeld || K(K_SHT) || K(K_SHT2)) data |= 0x40;
        }
        if (ko & 0x800) {
            if (K(K_F1)) data |= 0x40;
        }
        return data;
    }

    // ------------------------------------------------------------ helpers
    void lcdReset() { lcd.Reset(); }
    void powerOn() {
        // Cpb1000::TurnON(): CpcXXXX::TurnON() -> off=0; Reset(); pCPU->init()
        off = false;
        // Cpb1000::Reset()
        memset(&mem[0x1800], 0xff, 0x0F);
        m_kb_matrix = 0;
        pdi = 0xDC; // ResetAll: presence of the supply voltage
        // pCPU->init() (CHD61700::init): Reset() -> device_reset() + timers + line status
        cpu.init();
    }

    // Cpb1000::run() + CpcXXXX::run() for a single CPU step
    void machineRun() {
        lcd_on_timer_rate = lcd.on_timer_rate;
        if (!off) {
            cpu.step();
        } else {
            timer.state += 20; // CpcXXXX::run while off
        }
        if (off && K(K_POW_ON)) { powerOn(); keyHeld[K_POW_ON] = false; }
    }

    // ------------------------------------------------------------ Vm
    const char *id() const override { return "pb1000"; }

    static bool readFile(const std::string &p, std::vector<uint8_t> &out) {
        FILE *f = fopen(p.c_str(), "rb");
        if (!f) return false;
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (sz <= 0 || sz > 0x400000) { fclose(f); return false; }
        out.resize((size_t)sz);
        size_t n = fread(out.data(), 1, out.size(), f);
        fclose(f);
        if (n != out.size()) return false;
        return true;
    }

    bool loadFile(const char *path) override {
        if (!path) return false;
        std::string p(path);
        size_t slash = p.find_last_of('/');
        std::string dir = slash == std::string::npos ? std::string(".") : p.substr(0, slash);
        std::vector<uint8_t> mainBuf;
        if (!readFile(p, mainBuf)) return false;
        std::vector<uint8_t> r0, r1, chr;
        if (mainBuf.size() == 0x1800) {
            r0 = mainBuf;
            // sibling chips, case-insensitive
            DIR *d = opendir(dir.c_str());
            if (!d) return false;
            struct dirent *de;
            while ((de = readdir(d))) {
                if (!strcasecmp(de->d_name, "rom1.bin")) readFile(dir + "/" + de->d_name, r1);
                else if (!strcasecmp(de->d_name, "chr.bin")) readFile(dir + "/" + de->d_name, chr);
            }
            closedir(d);
        } else if (mainBuf.size() == 0x8000) {
            r1 = mainBuf;
            DIR *d = opendir(dir.c_str());
            if (!d) return false;
            struct dirent *de;
            while ((de = readdir(d))) {
                if (!strcasecmp(de->d_name, "rom0.bin")) readFile(dir + "/" + de->d_name, r0);
                else if (!strcasecmp(de->d_name, "chr.bin")) readFile(dir + "/" + de->d_name, chr);
            }
            closedir(d);
        } else {
            fprintf(stderr, "[pb1000] unsupported ROM size %zu (need rom0.bin 6144 B or rom1.bin 32768 B)\n", mainBuf.size());
            return false;
        }
        if (r0.size() != 0x1800 || r1.size() != 0x8000) {
            fprintf(stderr, "[pb1000] ROM set incomplete: rom0=%zu rom1=%zu in %s (need rom0.bin 6144 B + rom1.bin 32768 B)\n",
                    r0.size(), r1.size(), dir.c_str());
            return false;
        }
        rom0_ = r0; rom1_ = r1;
        if (chr.size() >= 0x800) {
            chr.resize(0x800);
            charset_ = chr;
            hasChr_ = true;
        } else {
            hasChr_ = false;
            fprintf(stderr, "[pb1000] warning: chr.bin (%zu B, need 2048 B) not found in %s; LCD glyphs will be blank\n", chr.size(), dir.c_str());
        }
        // build the 128 KB memory image
        memset(mem, 0xff, sizeof mem);
        memcpy(&mem[0x0000], rom0_.data(), 0x1800);
        memcpy(&mem[0x8000], rom1_.data(), 0x8000);
        // hash over the ROM images + charset
        romHash_ = 2166136261u;
        auto mix = [&](const std::vector<uint8_t> &v) {
            for (uint8_t b : v) romHash_ = (romHash_ ^ b) * 16777619u;
        };
        mix(rom0_); mix(rom1_); mix(charset_);
        // HD44352 charset (CHD44352::init -> Reset() + 0x800 bytes)
        lcd.loadCharset(hasChr_ ? charset_.data() : NULL, charset_.size());
        reset();
        return true;
    }

    bool load(const uint8_t *rom, size_t size) override {
        // Direct load = rom0.bin only; sibling ROMs must have been set by loadFile().
        if (!rom || size != 0x1800) return false;
        memset(mem, 0xff, sizeof mem);
        memcpy(&mem[0x0000], rom, 0x1800);
        if (rom1_.size() == 0x8000) memcpy(&mem[0x8000], rom1_.data(), 0x8000);
        reset();
        return true;
    }

    void reset() override {
        // cold boot: machine is switched off until ON/BREAK
        memset(&mem[0x1800], 0xff, 0x0F);
        off = true;
        pdi = 0xfb;
        m_kb_matrix = 0;
        shiftHeld = false;
        memset(keyHeld, 0, sizeof keyHeld);
        timer = PbTimer();
        lcd.Reset();
        if (hasChr_) {
            // reload charset (Reset() clears video RAM only; charset array is untouched,
            // but a fresh reset after load must keep the loaded glyphs)
        }
        cpu.init();
    }

    void run(uint32_t cycles) override {
        uint64_t target = timer.state + cycles;
        while (timer.state < target) {
            uint64_t before = timer.state;
            machineRun();
            if (timer.state == before) timer.state += 1;
        }
    }

    // GK -> PB-1000 scancode (PockEmul pb1000.map). Return -1 to ignore.
    void key(int gk, bool down) override {
        // shift state (UI sends GK_SHIFT for shifted symbols)
        if (gk == Machine::GK_SHIFT) {
            shiftHeld = down;
            keyHeld[K_SHT] = down;
            return;
        }
        int code = gkToScancode(gk);
        if (code < 0) return;
        bool was = keyHeld[code];
        keyHeld[code] = down;
        // Power on with ON/BREAK when the machine is off (Cpb1000::run KEY(K_POW_ON))
        if (down && !was && code == K_BRK && off) powerOn();
    }
    int gkToScancode(int gk) {
        using namespace g850;
        switch (gk) {
        case Machine::GK_0: return '0';
        case Machine::GK_1: return '1';
        case Machine::GK_2: return '2';
        case Machine::GK_3: return '3';
        case Machine::GK_4: return '4';
        case Machine::GK_5: return '5';
        case Machine::GK_6: return '6';
        case Machine::GK_7: return '7';
        case Machine::GK_8: return '8';
        case Machine::GK_9: return '9';
        case Machine::GK_PERIOD: return '.';
        case Machine::GK_COMMA: return ',';
        case Machine::GK_SEMICOLON: return shiftHeld ? ':' : ';';
        case Machine::GK_PLUS: return '+';
        case Machine::GK_MINUS: return '-';
        case Machine::GK_ASTER: return '*';
        case Machine::GK_SLASH: return '/';
        case Machine::GK_HAT: return '^';
        case Machine::GK_EQUAL: return '=';
        case Machine::GK_LKAKKO: return '(';
        case Machine::GK_RKAKKO: return ')';
        case Machine::GK_SPACE: return ' ';
        case Machine::GK_RETURN: return K_RET;
        case Machine::GK_BREAK: return K_BRK;
        case Machine::GK_BACKSPACE: return K_BS;
        case Machine::GK_INSERT: return K_INS;
        case Machine::GK_UP: return K_UA;
        case Machine::GK_DOWN: return K_DA;
        case Machine::GK_LEFT: return K_LA;
        case Machine::GK_RIGHT: return K_RA;
        case Machine::GK_SIN: return K_F1;     // [F] function-prefix key
        case Machine::GK_2NDF: return K_SHT2;
        case Machine::GK_CLS: return K_CLR;
        case Machine::GK_ANS: return K_ANS;
        case Machine::GK_OFF: return K_POW_OFF;
        default: break;
        }
        // letters (case-insensitive); shifted letters produce & $ " for the
        // PB-1000 matrix (UI sym layer uses SHIFT+Y/R/W for & $ ")
        if (gk >= Machine::GK_A && gk <= Machine::GK_Z) {
            int c = 'A' + (gk - Machine::GK_A);
            if (shiftHeld) {
                if (c == 'Y') return '&';
                if (c == 'R') return '$';
                if (c == 'W') return '"';
            }
            return c;
        }
        // alt-layer extras
        if (gk == Machine::GK_MPLUS) return K_CON;
        if (gk == Machine::GK_RCM) return K_LCKEY;
        if (gk == Machine::GK_DEG) return K_CALC;
        if (gk == Machine::GK_CONST) return K_CAL;
        if (gk == Machine::GK_CAPS) return K_SML;
        if (gk == Machine::GK_BASIC) return K_MENU;
        if (gk == Machine::GK_TEXT) return K_MEMO;
        if (gk == Machine::GK_NPR) return K_STOP;
        return -1;
    }

    void releaseKeys() override {
        memset(keyHeld, 0, sizeof keyHeld);
        shiftHeld = false;
    }

    void pixels(uint8_t *out) const override {
        lcd.render(out);
    }

    int width() const override { return 192; }
    int height() const override { return 32; }
    int clockHz() const override { return kClockHz; }
    int romBanks() const override { return 2; }
    uint32_t romHash() const override { return romHash_; }
};

} // namespace

namespace pz {
Vm *createPb1000Vm() { return new Pb1000Vm(); }

} // namespace pz
