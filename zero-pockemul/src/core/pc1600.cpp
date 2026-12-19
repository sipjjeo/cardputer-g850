// pockemul-zero core: SHARP PC-1600 (LH5803 + Z80 dual CPU pocket computer).
//
// Qt-free port of PockEmul:
//   src/machine/sharp/pc1600.cpp   (Cpc1600: memory banks, dual CPU switch, Z80 I/O)
//   src/cpu/lh5810.cpp             (LH5810 I/O + interrupt controller)
//   src/cpu/lu57813p.cpp           (LU57813P RTC / sub-CPU serial glue)
//   src/cpu/hd61102.cpp            (HD61102 x2 LCD controller)
//   src/lcd/Lcdc_pc1600.cpp        (156x32 dot LCD from the two HD61102 VRAMs)
// CPU cores: lh5801.cpp (LH5801/LH5803) and z80.c (Z80).
//
// ROM set (all 16384 B, loaded from the same directory as the chosen ROM file):
//   romI-0.bin   -> 0x00000    romII-0.bin  -> 0x04000
//   rom3b.bin    -> 0x30000    romIII-3.bin -> 0x34000
//   romIV-6.bin  -> 0x68000    rom1500.bin  -> 0x7C000
// The primary slot file (PC-1600.ROM) supplies romI-0 when its size is 16 KB;
// a merged 6 x 16 KB image is also accepted (romI, romII, rom3b, romIII, romIV, rom1500).
#include "vm.h"
#include "lh5801.h"
#include "g850.h"
extern "C" {
#include "z80.h"
}
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <strings.h>
#include <dirent.h>
#include <ctime>
#include <vector>
#include <string>

extern const uint8_t *z80_page[4];
extern uint8_t *z80_wpage[4];

namespace {

using namespace pz;
using g850::Machine;

static const uint32_t kMemSize = 0xE0000;
static const int kClockHz = 3500000;

// ---------------------------------------------------------------- timer pulses
// PockEmul Ctimer::GetTP(): toggles every (freq/freqTP)/2 states.
struct Pulse {
    uint64_t prev = 0;
    bool tp = false;
    uint64_t half = 27343;
    void init(int freqTP) {
        prev = 0;
        tp = false;
        half = (uint64_t)((kClockHz / freqTP) / 2);
        if (half < 1) half = 1;
    }
    bool get(uint64_t state) {
        if (prev == 0) prev = state;
        while (state - prev >= half) {
            tp = !tp;
            prev += half;
        }
        return tp;
    }
};

// ---------------------------------------------------------------- LH5810
struct Lh5810 {
    enum Reg { RESET = 0, U, L, G, MSK, IF, DDA, DDB, OPA, OPB, OPC, F };
    uint8_t r_reset = 0, r_g = 0, r_u = 0, r_l = 0, r_msk = 0, r_if = 0;
    uint8_t r_dda = 0, r_ddb = 0, r_opa = 0, r_opb = 0, r_opc = 0, r_f = 0;
    bool IRQ = false, INT = false, SDO = false, SDI = false, CLI = false, CLO = false;
    bool New_L = false, New_G = false, New_F = false, New_OPC = false;
    int FX = 0, FY = 0;
    bool modulationSend = false;
    uint16_t RolReg = 0xffff;
    uint8_t bitCount = 0;
    bool bit = false;
    uint64_t lastPulseState = 0, clockRateState = 0;
    int clockRate = 1;

    void Reset() {
        r_reset = 0; r_u = 0; r_l = 0;
        r_g = r_msk = r_if = r_opa = r_opb = r_opc = 0;
        r_f = 0;
        r_dda = r_ddb = 0;
        SDO = SDI = CLI = CLO = false;
        IRQ = INT = false;
        New_L = false;
        New_G = New_F = true;
        modulationSend = false;
        RolReg = 0xffff;
        bitCount = 0; bit = false;
        FX = FY = 0;
        lastPulseState = clockRateState = 0;
        clockRate = 1;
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
        case OPA: return (uint8_t)(r_opa & ~r_dda);
        case OPB: return (uint8_t)(r_opb & ~r_ddb);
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
    // direct bit set/clear (not masked by DDA/DDB) — used by the PC-1600 glue
    void SetRegBit(int reg, int bitIdx, bool value) {
        uint8_t *p = nullptr;
        switch (reg) {
        case U: p = &r_u; break;
        case L: p = &r_l; break;
        case G: p = &r_g; break;
        case MSK: p = &r_msk; break;
        case IF: p = &r_if; break;
        case DDA: p = &r_dda; break;
        case DDB: p = &r_ddb; break;
        case OPA: p = &r_opa; break;
        case OPB: p = &r_opb; break;
        case OPC: New_OPC = true; p = &r_opc; break;
        case F: p = &r_f; break;
        default: return;
        }
        if (value) *p |= (uint8_t)(1u << bitIdx);
        else *p &= (uint8_t)~(1u << bitIdx);
    }
    void startSerial(uint64_t st) {
        RolReg = (uint16_t)((0xff00u | r_l) << 1);
        bitCount = 0;
        lastPulseState = clockRateState = st;
    }
    void step(uint64_t st) {
        INT = false;
        if (New_F) {
            FX = r_f & 0x07;
            FY = (r_f >> 3) & 0x07;
            New_F = false;
            modulationSend = (r_f & 0x40) != 0;
            bit = false;
        }
        if (modulationSend) {
            bit = (RolReg & 0x01) != 0;
            uint64_t waitState = ((bit ? (0x40u << FX) : (0x40u << FY)) / 2);
            if (waitState == 0) waitState = 1;
            if (st >= lastPulseState && (st - lastPulseState) >= waitState) {
                SDO = !SDO;
                while (st >= lastPulseState && (st - lastPulseState) >= waitState) lastPulseState += waitState;
            }
        }
        if (clockRate <= 0) clockRate = 1;
        if (st >= clockRateState && (st - clockRateState) >= (uint64_t)clockRate) {
            CLO = true;
            bitCount++;
            if (bitCount == 9) SetRegBit(IF, 3, true);
            RolReg >>= 1;
            RolReg |= 0x8000;
            while (st >= clockRateState && (st - clockRateState) >= (uint64_t)clockRate) clockRateState += clockRate;
        }
        if (CLO && st >= clockRateState && (st - clockRateState) > (uint64_t)(clockRate / 10)) CLO = false;
        if (New_G) {
            switch (r_g & 0x07) {
            case 0x00: clockRate = 1; break;
            case 0x01: clockRate = 2; break;
            case 0x02: clockRate = 128; break;
            case 0x03: clockRate = 256; break;
            case 0x04: clockRate = 512; break;
            case 0x05: clockRate = 1024; break;
            case 0x06: clockRate = 2048; break;
            case 0x07: clockRate = 4096; break;
            default: clockRate = 1; break;
            }
            clockRateState = st;
            New_G = false;
        }
        if (New_L) {
            SetRegBit(IF, 3, false);
            New_L = false;
            startSerial(st);
        }
        if (IRQ) r_if |= 0x01;
        if (r_opb & 0x80) r_if |= 0x02;
        if (((r_msk & 0x01) && IRQ) || ((r_msk & 0x02) && (r_opb & 0x80))) INT = true;
    }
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
        // PockEmul: busy when < 2000ns since the last command (7 states @ 3.5 MHz)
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
    uint8_t statusOrZero() const { return status; }
    int computeSL(int ord) const {
        int y = ord - (int)displaySL;
        if (y < 0) y += 64;
        return y;
    }
};

// ---------------------------------------------------------------- LU57813P (RTC / sub CPU glue)
struct Lu57813 {
    uint8_t imem[0x40];
    uint8_t password[0x10];
    uint8_t sp = 0;
    uint8_t reg_out = 0;
    uint8_t irq_mask = 0;
    uint8_t digitalvalue = 0;
    bool output_pending = false;
    bool Kon = false;
    uint64_t previous_state = 0;
    struct {
        uint8_t seconds, minutes, hours, days, weekday, month;
    } dt;

    static uint8_t toBcd(int d) { return (uint8_t)(((d / 10) << 4) | (d % 10)); }

    void init() {
        memset(imem, 0, sizeof imem);
        memset(password, 0, sizeof password);
        sp = 0; reg_out = 0; irq_mask = 0; digitalvalue = 0;
        output_pending = false; Kon = false; previous_state = 0;
        time_t now = time(nullptr);
        struct tm *t = localtime(&now);
        if (t) {
            dt.seconds = toBcd(t->tm_sec);
            dt.minutes = toBcd(t->tm_min);
            dt.hours = toBcd(t->tm_hour);
            dt.days = toBcd(t->tm_mday);
            dt.weekday = (uint8_t)(t->tm_wday % 7);
            dt.month = (uint8_t)(t->tm_mon + 1);
        } else {
            dt = {0, 0, 0, 0x01, 0, 1};
        }
    }
    void incrementMonth() {
        dt.month++;
        if (dt.month == 13) dt.month = 1;
    }
    void incrementDay() {
        dt.days++;
        if ((dt.days & 0x0f) >= 10) {
            dt.days &= 0xf0;
            dt.days += 0x10;
        }
        dt.weekday++;
        if (dt.weekday == 7) dt.weekday = 0;
        switch (dt.month) {
        case 1: case 3: case 5: case 7: case 8: case 10: case 12:
            if (dt.days == 0x32) { dt.days = 1; incrementMonth(); }
            break;
        default:
            if (dt.days == 0x31) { dt.days = 1; incrementMonth(); }
            break;
        }
    }
    void addRetrace() {
        dt.seconds++;
        if ((dt.seconds & 0x0f) < 10) return;
        dt.seconds &= 0xf0;
        dt.seconds += 0x10;
        if (dt.seconds < 0x60) return;
        dt.seconds = 0;
        dt.minutes++;
        if ((dt.minutes & 0x0f) < 10) return;
        dt.minutes &= 0xf0;
        dt.minutes += 0x10;
        if (dt.minutes < 0x60) return;
        dt.minutes = 0;
        dt.hours++;
        if ((dt.hours & 0x0f) < 10) return;
        dt.hours &= 0xf0;
        dt.hours += 0x10;
        if (dt.hours < 0x24) return;
        dt.hours = 0;
        incrementDay();
    }
    void store(uint8_t value) {
        if (sp < 0x40) imem[sp] = value;
        sp++;
    }
    void request(uint8_t value) {
        switch (value) {
        case 0x01: reg_out = 0x00; break;
        case 0x03: reg_out = 0x00; break;
        case 0x05: reg_out = 0xc0; break;
        case 0x06: reg_out = digitalvalue; break;
        case 0x07: reg_out = 0xC0; break;
        case 0x0a: reg_out = 0xa0; break;
        case 0x0c: reg_out = (uint8_t)(0x20 | (password[0] == 0 ? 0x00 : 0x04)); break;
        case 0x0d: reg_out = 0x00; break; // get_irq() in PockEmul always returns 0
        case 0x0e: reg_out = irq_mask; break;
        case 0x0f: irq_mask = (uint8_t)((imem[0] << 4) + imem[1]); break;
        default: break;
        }
        output_pending = true;
    }
    void action(uint8_t value) {
        switch (value) {
        case 0x04:
            if (memcmp(password, imem, 0x10) == 0) password[0] = 0;
            break;
        case 0x05: memcpy(password, imem, 0x10); break;
        case 0x07: case 0x09: case 0x0b: break;
        case 0x0c:
            sp = 0;
            store(dt.month);
            store((uint8_t)(dt.days >> 4));
            store((uint8_t)(dt.days & 0x0f));
            store((uint8_t)(dt.hours >> 4));
            store((uint8_t)(dt.hours & 0x0f));
            store((uint8_t)(dt.minutes >> 4));
            store((uint8_t)(dt.minutes & 0x0f));
            store((uint8_t)(dt.seconds >> 4));
            store((uint8_t)(dt.seconds & 0x0f));
            sp = 0;
            break;
        case 0x0d:
            if (imem[0] != 0x0f) dt.month = imem[0];
            if (imem[1] != 0x0f && imem[2] != 0x0f) dt.days = (uint8_t)(((imem[1] & 0x0f) << 4) | (imem[2] & 0x0f));
            if (imem[3] != 0x0f && imem[4] != 0x0f) dt.hours = (uint8_t)(((imem[3] & 0x0f) << 4) | (imem[4] & 0x0f));
            if (imem[5] != 0x0f && imem[6] != 0x0f) dt.minutes = (uint8_t)(((imem[5] & 0x0f) << 4) | (imem[6] & 0x0f));
            if (imem[7] != 0x0f && imem[8] != 0x0f) dt.seconds = (uint8_t)(((imem[7] & 0x0f) << 4) | (imem[8] & 0x0f));
            break;
        case 0x0e: break;
        case 0x0f:
            output_pending = true;
            reg_out = (sp < 0x40) ? imem[sp] : 0;
            sp++;
            break;
        default: break;
        }
    }
    void command(uint8_t val) {
        uint8_t oper = val >> 4;
        uint8_t value = val & 0x0f;
        switch (oper) {
        case 0x00: sp = 0; store((uint8_t)(0x0f - value)); break;
        case 0x05: request(value); break;
        case 0x06: action(value); break;
        case 0x07: store((uint8_t)(0x0f - value)); break;
        case 0x09: case 0x0a: break;
        case 0x0c:
            if (value == 0x03) sp = 0x20;
            break;
        default: break;
        }
    }
    uint8_t getRegOut() { output_pending = false; return reg_out; }
    void step(uint64_t state, bool konNow) {
        if (previous_state == 0) previous_state = state;
        if (state - previous_state >= (uint64_t)kClockHz) {
            addRetrace();
            previous_state = state;
        }
        Kon = konNow;
    }
};

// ---------------------------------------------------------------- PC-1600 machine
class Pc1600 : public Vm, public LH5801Host {
public:
    Pc1600() { mem_.resize(kMemSize, 0); reset(); }

    const char *id() const override { return "pc1600"; }
    int width() const override { return 156; }
    int height() const override { return 32; }
    int clockHz() const override { return kClockHz; }
    int romBanks() const override { return 6; }
    uint32_t romHash() const override { return romHash_; }

    bool load(const uint8_t *rom, size_t size) override {
        if (!rom || size != 0x4000) return false;
        memset(mem_.data(), 0, kMemSize);
        memcpy(&mem_[0x00000], rom, 0x4000);
        uint32_t h = 2166136261u;
        for (size_t i = 0; i < size; i++) h = (h ^ rom[i]) * 16777619u;
        romHash_ = h;
        reset();
        return true;
    }

    // Load from the ROM directory: main file + sibling chips.
    bool loadFile(const char *path) override {
        if (!path) return false;
        std::string p(path);
        size_t slash = p.find_last_of('/');
        std::string dir = slash == std::string::npos ? std::string(".") : p.substr(0, slash);
        std::string base = slash == std::string::npos ? p : p.substr(slash + 1);
        static const char *kParts[6] = {"romI-0.bin", "romII-0.bin", "rom3b.bin", "romIII-3.bin", "romIV-6.bin", "rom1500.bin"};
        static const uint32_t kOffs[6] = {0x00000, 0x04000, 0x30000, 0x34000, 0x68000, 0x7C000};
        std::vector<uint8_t> buf(kMemSize, 0);

        // main file: 16 KB -> romI slot; merged 6 x 16 KB image -> all slots
        FILE *f = fopen(path, "rb");
        if (!f) return false;
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        std::vector<uint8_t> mainBuf;
        if (sz > 0 && sz <= 0x18001) {
            mainBuf.resize((size_t)sz);
            if (fread(mainBuf.data(), 1, (size_t)sz, f) != (size_t)sz) { fclose(f); return false; }
        }
        fclose(f);
        int haveMask = 0;
        if (sz == 0x4000) {
            memcpy(&buf[kOffs[0]], mainBuf.data(), 0x4000);
            haveMask |= 1;
        } else if (sz == 0x18000 || sz == 0x18001) {
            uint32_t off = 0;
            for (int i = 0; i < 6; i++) {
                memcpy(&buf[kOffs[i]], &mainBuf[off], 0x4000);
                off += 0x4000;
                haveMask |= (1 << i);
            }
        }

        // sibling chips found case-insensitively in the same directory
        DIR *d = opendir(dir.c_str());
        if (!d) return false;
        struct dirent *de;
        while ((de = readdir(d))) {
            for (int i = 0; i < 6; i++) {
                if (strcasecmp(de->d_name, kParts[i]) != 0) continue;
                std::string fp = dir + "/" + de->d_name;
                FILE *g = fopen(fp.c_str(), "rb");
                if (!g) continue;
                std::vector<uint8_t> part(0x4000);
                size_t n = fread(part.data(), 1, 0x4000, g);
                fclose(g);
                if (n == 0x4000) {
                    memcpy(&buf[kOffs[i]], part.data(), 0x4000);
                    haveMask |= (1 << i);
                }
            }
        }
        closedir(d);
        (void)base;
        if ((haveMask & 0x3f) != 0x3f) {
            fprintf(stderr, "[pc1600] ROM set incomplete (mask=%02x): need romI-0, romII-0, rom3b, romIII-3, romIV-6, rom1500 in %s\n", haveMask, dir.c_str());
            return false;
        }
        mem_.swap(buf);
        romHash_ = 2166136261u;
        for (uint32_t i = 0; i < kMemSize; i++) romHash_ = (romHash_ ^ mem_[i]) * 16777619u;
        reset();
        return true;
    }

    void reset() override {
        bank1_ = bank2_ = bank3_ = bank4_ = 0;
        master_ = true;
        switchPending_ = false;
        memset(io_, 0, sizeof io_);
        memset(keyDown_, 0, sizeof keyDown_);
        lastKeyActive_ = false;
        breakPending_ = false;
        ksReg_ = 0;
        lastZcyc_ = 0;

        state = 0;
        lh_.Reset();
        lcd1_.init();
        lcd2_.init();
        lu_.init();
        tp64_.init(64);
        tp2_.init(2);

        // Z80
        memset(&z80_, 0, sizeof z80_);
        z80_init(&z80_);
        z80_.userdata = this;
        z80_.port_in = cbIn;
        z80_.port_out = cbOut;
        z80_.cyc = 0;

        // LH5803 (sub CPU): carries a Reset flag consumed at its next step
        cpu_.Reset();

        setMaster(true);
    }

    void run(uint32_t cycles) override {
        uint64_t target = state + cycles;
        while (state < target) {
            uint64_t before = state;
            tick();
            if (state == before) state += 4; // defensive: never spin
        }
    }

    void key(int gk, bool down) override {
        if (gk <= 0 || gk >= Machine::GK_COUNT) return;
        if (down) {
            if (!keyDown_[gk]) {
                keyDown_[gk] = true;
                lastKeyActive_ = true;
                if (gk == Machine::GK_BREAK) breakPending_ = true;
            }
        } else {
            keyDown_[gk] = false;
        }
    }

    void releaseKeys() override {
        memset(keyDown_, 0, sizeof keyDown_);
    }

    void pixels(uint8_t *out) const override {
        memset(out, 0, 156 * 32);
        drawHalf(lcd1_, out, 0, 64);
        drawHalf(lcd2_, out, 64, 64);
        if (lcd1_.on_off) {
            for (int i = 0; i < 28; i++) {
                for (int j = 0; j < 8; j++) {
                    uint8_t data = lcd1_.imem[j * 0x40 + i];
                    for (int b = 0; b < 8; b++) {
                        int y = lcd1_.computeSL(j * 8 + b - 32);
                        if (y >= 0 && y < 32) out[y * 156 + 128 + i] = (data >> b) & 1;
                    }
                }
            }
        }
    }

    // ---- LH5801Host (LH5803 side, non-master) ----
    uint8_t rd(uint32_t adr) override {
        adr = lhMirror(adr);
        uint32_t m = (adr <= 0x7FFF) ? (adr + 0x8000) : (adr + 0x70000);
        if (m >= kMemSize) return 0xFF;
        return mem_[m];
    }

    void wr(uint32_t adr, uint8_t data) override {
        adr = lhMirror(adr);
        if (adr <= 0x3FFF) return;                                 // CE161/CE155/CE159 absent
        if (adr >= 0x4000 && adr <= 0x57FF) { if (adr + 0x8000 < kMemSize) mem_[adr + 0x8000] = data; return; }
        if (adr >= 0x5800 && adr <= 0x6FFF) return;                // CE155/CE151 absent
        if (adr >= 0x7000 && adr <= 0x7FFF) { if (adr + 0x8000 < kMemSize) mem_[adr + 0x8000] = data; return; }
        if (adr >= 0x1A030 && adr <= 0x1A03F) {
            if (adr == 0x1A038) switchPending_ = true;
        }
        uint32_t m = adr + 0x70000;
        if (m < kMemSize) mem_[m] = data;
    }

    uint8_t in8(uint32_t port) override {
        (void)port;
        return 1; // PockEmul: pPC->in(0) falls through and returns 1
    }

private:
    static uint32_t lhMirror(uint32_t d) {
        if (d >= 0x7400 && d <= 0x744F) d += 0x200;
        else if (d >= 0x7500 && d <= 0x754F) d += 0x200;
        return d;
    }

    void drawHalf(const Hd61102 &lcd, uint8_t *out, int x0, int cols) const {
        if (!lcd.on_off) return;
        for (int i = 0; i < cols; i++) {
            for (int j = 0; j < 8; j++) {
                uint8_t data = lcd.imem[j * 0x40 + i];
                for (int b = 0; b < 8; b++) {
                    int y = lcd.computeSL(j * 8 + b);
                    if (y >= 0 && y < 32) out[y * 156 + x0 + i] = (data >> b) & 1;
                }
            }
        }
    }

    // ---- CPU switch helpers ----
    void setMaster(bool master) {
        master_ = master;
        if (master) {
            updatePages();
        }
    }

    // ---- Z80 callbacks ----
    static uint8_t cbIn(z80 *z, uint8_t port) { return ((Pc1600 *)z->userdata)->z80In(port); }
    static void cbOut(z80 *z, uint8_t port, uint8_t val) { ((Pc1600 *)z->userdata)->z80Out(port, val); }

    void updatePages() {
        static uint8_t zeroPage[0x4000] = {0};
        // page 0: 0x0000-0x3FFF
        if (bank1_ == 0) { z80_page[0] = mem_.data() + 0x0000; z80_wpage[0] = nullptr; }
        else { z80_page[0] = zeroPage; z80_wpage[0] = nullptr; }
        // page 1: 0x4000-0x7FFF
        switch (bank2_) {
        case 0: z80_page[1] = mem_.data() + 0x04000; break;
        case 1: z80_page[1] = mem_.data() + 0x14000; break;
        case 3: z80_page[1] = mem_.data() + ((io_[0x3D] & 0x04) ? 0x34000 : 0x30000); break;
        default: z80_page[1] = zeroPage; break;
        }
        z80_wpage[1] = nullptr;
        // page 2: 0x8000-0xBFFF
        uint8_t rambank = io_[0x28];
        switch (bank3_) {
        case 0:
            z80_page[2] = mem_.data() + 0x08000; z80_wpage[2] = nullptr; break;
        case 1:
            z80_page[2] = mem_.data() + 0x18000; z80_wpage[2] = nullptr; break;
        case 2:
        case 3:
            if (rambank == 0) {
                // PockEmul Chk_Adr/Chk_Adr_R: *d += bank3 * 0x10000 for a Z80
                // address in 0x8000..0xBFFF, i.e. mem base = 0x8000 + bank3*0x10000
                // (0x28000 / 0x38000), NOT 0x20000 / 0x30000.
                uint32_t base = 0x8000u + (uint32_t)bank3_ * 0x10000u;
                z80_page[2] = mem_.data() + base;
                z80_wpage[2] = mem_.data() + base;
            } else {
                uint32_t base = 0xA0000u + (uint32_t)(rambank - 1) * 0x8000u + (uint32_t)(bank3_ - 2) * 0x4000u;
                if (base + 0x4000 > kMemSize) base = kMemSize - 0x4000;
                z80_page[2] = mem_.data() + base;
                z80_wpage[2] = mem_.data() + base;
            }
            break;
        case 6:
            z80_page[2] = mem_.data() + 0x68000; z80_wpage[2] = nullptr; break;
        default:
            z80_page[2] = zeroPage; z80_wpage[2] = nullptr; break;
        }
        // page 3: 0xC000-0xFFFF
        if (bank4_ == 0) {
            z80_page[3] = mem_.data() + 0x0C000;
            z80_wpage[3] = mem_.data() + 0x0C000;
        } else {
            z80_page[3] = zeroPage; z80_wpage[3] = nullptr;
        }
    }

    uint8_t *curImem() { return master_ ? io_ : cpu_.imem; }

    // CLH5810_PC1600::step(): 1/64 s pulse on PB5, ON/Break on PB7, then LH5810 step
    void lhStep() {
        lh_.SetRegBit(Lh5810::OPB, 5, tp64_.get(state));
        lh_.SetRegBit(Lh5810::OPB, 7, lu_.Kon);
        lh_.step(state);
        ksReg_ = lh_.GetReg(Lh5810::OPA);
    }

    uint8_t lhReadPort(uint8_t port) {
        switch (port) {
        case 0x10: return lh_.GetReg(Lh5810::RESET);
        case 0x11: return lh_.GetReg(Lh5810::U);
        case 0x12: return lh_.GetReg(Lh5810::L);
        case 0x13: return lh_.GetReg(Lh5810::F);
        case 0x14: return 0; // RESET is write-only in PockEmul (default: 0)
        case 0x15: return lh_.GetReg(Lh5810::U);
        case 0x16: return lh_.GetReg(Lh5810::L);
        case 0x17: return lh_.GetReg(Lh5810::F);
        case 0x18: return lh_.GetReg(Lh5810::OPC);
        case 0x19: return lh_.GetReg(Lh5810::G);
        case 0x1A: return lh_.GetReg(Lh5810::MSK);
        case 0x1B: return lh_.GetReg(Lh5810::IF);
        case 0x1C: return lh_.GetReg(Lh5810::DDA);
        case 0x1D: return lh_.GetReg(Lh5810::DDB);
        case 0x1E: return lh_.GetReg(Lh5810::OPA);
        case 0x1F: return lh_.GetReg(Lh5810::OPB);
        default: return 0;
        }
    }
    void lhWritePort(uint8_t port, uint8_t val) {
        switch (port) {
        case 0x14: lh_.SetReg(Lh5810::RESET, val); break;
        case 0x15: lh_.SetReg(Lh5810::U, val); break;
        case 0x16: lh_.SetReg(Lh5810::L, val); break;
        case 0x17: lh_.SetReg(Lh5810::F, val); break;
        case 0x18: lh_.SetReg(Lh5810::OPC, val); break;
        case 0x19: lh_.SetReg(Lh5810::G, val); break;
        case 0x1A: lh_.SetReg(Lh5810::MSK, val); break;
        case 0x1B: lh_.SetReg(Lh5810::IF, val); break;
        case 0x1C: lh_.SetReg(Lh5810::DDA, val); break;
        case 0x1D: lh_.SetReg(Lh5810::DDB, val); break;
        case 0x1E: lh_.SetReg(Lh5810::OPA, val); break;
        case 0x1F: lh_.SetReg(Lh5810::OPB, val); break;
        default: break;
        }
    }

    uint8_t getKey() {
        struct KeyCell { uint8_t row; uint8_t bit; int gk; };
        static const KeyCell kMatrix[] = {
            // row 0 (ks bit0)
            {0, 0, Machine::GK_2}, {0, 1, Machine::GK_5}, {0, 2, Machine::GK_8}, {0, 3, Machine::GK_H},
            {0, 4, Machine::GK_SHIFT}, {0, 5, Machine::GK_Y}, {0, 6, Machine::GK_N}, {0, 7, Machine::GK_UP},
            // row 1
            {1, 0, Machine::GK_PERIOD}, {1, 1, Machine::GK_MINUS}, {1, 2, Machine::GK_OFF}, {1, 3, Machine::GK_S},
            {1, 4, Machine::GK_SIN}, {1, 5, Machine::GK_W}, {1, 6, Machine::GK_X}, {1, 7, Machine::GK_INSERT},
            // row 2
            {2, 0, Machine::GK_1}, {2, 1, Machine::GK_4}, {2, 2, Machine::GK_7}, {2, 3, Machine::GK_J},
            {2, 4, Machine::GK_LOG}, {2, 5, Machine::GK_U}, {2, 6, Machine::GK_M}, {2, 7, Machine::GK_0},
            // row 3
            {3, 0, Machine::GK_RKAKKO}, {3, 1, Machine::GK_L}, {3, 2, Machine::GK_O}, {3, 3, Machine::GK_K},
            {3, 4, Machine::GK_SQR}, {3, 5, Machine::GK_I}, {3, 6, Machine::GK_LKAKKO}, {3, 7, Machine::GK_RETURN},
            // row 4
            {4, 0, Machine::GK_PLUS}, {4, 1, Machine::GK_ASTER}, {4, 2, Machine::GK_SLASH}, {4, 3, Machine::GK_D},
            {4, 4, Machine::GK_COS}, {4, 5, Machine::GK_E}, {4, 6, Machine::GK_C}, {4, 7, Machine::GK_RCM},
            // row 5
            {5, 0, Machine::GK_EQUAL}, {5, 1, Machine::GK_LEFT}, {5, 2, Machine::GK_P}, {5, 3, Machine::GK_F},
            {5, 4, Machine::GK_TAN}, {5, 5, Machine::GK_R}, {5, 6, Machine::GK_V}, {5, 7, Machine::GK_SPACE},
            // row 6
            {6, 0, Machine::GK_RIGHT}, {6, 1, Machine::GK_MDF}, {6, 2, Machine::GK_CLS}, {6, 3, Machine::GK_A},
            {6, 4, Machine::GK_2NDF}, {6, 5, Machine::GK_Q}, {6, 6, Machine::GK_Z}, {6, 7, Machine::GK_CAPS},
            // row 7
            {7, 0, Machine::GK_3}, {7, 1, Machine::GK_6}, {7, 2, Machine::GK_9}, {7, 3, Machine::GK_G},
            {7, 4, Machine::GK_LN}, {7, 5, Machine::GK_T}, {7, 6, Machine::GK_B}, {7, 7, Machine::GK_DOWN},
        };
        uint8_t data = 0;
        if (lastKeyActive_) {
            uint8_t ks1 = lh_.GetReg(Lh5810::OPB);
            if (!(ks1 & 0x40)) {
                if (keyDown_[Machine::GK_FE]) data |= 0x01;       // CTRL
                if (keyDown_[Machine::GK_KANA]) data |= 0x02;     // KBII
                if (keyDown_[Machine::GK_BACKSPACE]) data |= 0x04; // BS
            }
        }
        uint8_t ks = (uint8_t)(ksReg_ ^ 0xff);
        if (lastKeyActive_ && ks) {
            for (const KeyCell &c : kMatrix) {
                if ((ks & (1u << c.row)) && keyDown_[c.gk]) data |= (uint8_t)(1u << c.bit);
            }
        }
        return (uint8_t)(data ^ 0xff);
    }

    uint8_t z80In(uint8_t port) {
        uint8_t v = io_[port];
        switch (port) {
        case 0x10: case 0x11: case 0x12: case 0x13:
        case 0x14: case 0x15: case 0x16: case 0x17:
        case 0x18: case 0x19: case 0x1A: case 0x1B:
        case 0x1C: case 0x1D: case 0x1E: case 0x1F:
            lhStep();
            v = lhReadPort(port);
            break;
        case 0x22: v = 0; break; // TC8576P SSR (not emulated)
        case 0x23: v = 0; break; // TC8576P PSR
        case 0x33:
            if (lu_.output_pending) v = lu_.getRegOut();
            break;
        case 0x37: v = getKey(); break;
        case 0x55: v = lcd2_.instruction(0x200, state); break;
        case 0x59: v = lcd1_.instruction(0x200, state); break;
        case 0x57: v = lcd2_.instruction(0x300, state); break;
        case 0x5B: v = lcd1_.instruction(0x300, state); break;
        case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x76: case 0x77:
        case 0x78: case 0x79: case 0x7A: case 0x7B: case 0x7C: case 0x7D: case 0x7E: case 0x7F:
            io_[0x78] |= 0x48; // disk loaded, not write protected
            io_[0x7A] &= (uint8_t)0xFE;
            io_[0x7A] |= 0x42;
            v = 0; // bus read: nothing attached
            break;
        case 0x80: case 0x81: case 0x82: case 0x83:
            v = 0; // printer bus: nothing attached
            break;
        default: break;
        }
        io_[port] = v;
        return v;
    }

    void z80Out(uint8_t port, uint8_t val) {
        io_[port] = val; // PockEmul z80outport writes imem[address] before out()
        switch (port) {
        case 0x10: case 0x11: case 0x12: case 0x13:
        case 0x14: case 0x15: case 0x16: case 0x17:
        case 0x18: case 0x19: case 0x1A: case 0x1B:
        case 0x1C: case 0x1D: case 0x1E: case 0x1F:
            lhWritePort(port, val);
            lhStep();
            break;
        case 0x21: lu_.command(val); break;
        case 0x22: case 0x23: break; // TC8576P (not emulated)
        case 0x31:
            bank1_ = (uint8_t)(val & 0x01);
            bank2_ = (uint8_t)((val >> 1) & 0x07);
            bank3_ = (uint8_t)((val >> 4) & 0x07);
            bank4_ = (uint8_t)((val >> 7) & 0x01);
            break;
        case 0x38: switchPending_ = true; break;
        case 0x50:
            lcd1_.instruction(val, state);
            lcd2_.instruction(val, state);
            break;
        case 0x54: lcd2_.instruction(val, state); break;
        case 0x58: lcd1_.instruction(val, state); break;
        case 0x52:
            lcd1_.instruction(0x100 | val, state);
            lcd2_.instruction(0x100 | val, state);
            break;
        case 0x56: lcd2_.instruction(0x100 | val, state); break;
        case 0x5A: lcd1_.instruction(0x100 | val, state); break;
        default: break;
        }
    }

    void tick() {
        if (master_) {
            updatePages();
            uint32_t c0 = (uint32_t)z80_.cyc;
            bool wasEi = (z80_.iff_delay == 0);
            z80_exec_one(&z80_);
            if (wasEi && z80_.iff_delay != 0) {
                // PockEmul EI(): clears the pending-interrupt latch imem[0x32]
                io_[0x32] = 0;
            }
            // PockEmul CZ80::step(): accept INT right after the instruction
            // (IM 2, vector = (I<<8) | (imem[0x39] & 0x7f)); z80_take_interrupts does the jump.
            if (z80_.iff1 && z80_.iff2 && (io_[0x32] & io_[0x35])) {
                z80_gen_int(&z80_, (uint8_t)(io_[0x39] & 0x7f));
            }
            z80_take_interrupts(&z80_);
            state += (uint32_t)(z80_.cyc - c0);
        } else {
            uint64_t before = state;
            cpu_.step();
            cpu_.lh5801.bf = 1; // CLH5803::step(): SDP/RDP/OFF are NOPs
            cpu_.lh5801.dp = 0;
            if (state == before) state += 2;
        }

        if (switchPending_) {
            if (master_) {
                if (z80_.halted) {
                    master_ = false;
                    switchPending_ = false;
                    memcpy(&mem_[0x8A30], &io_[0x30], 0x10);
                }
            } else {
                master_ = true;
                z80_.halted = false;
                switchPending_ = false;
                memcpy(&io_[0x30], &mem_[0x8A30], 0x10);
            }
        }

        // OPC bit6 <- bit7 (PockEmul run())
        lh_.SetRegBit(Lh5810::OPC, 6, (lh_.GetReg(Lh5810::OPC) & 0x80) != 0);

        // 1/64 s and 1/2 s timer pulses into the current CPU's imem[0x32]
        uint8_t *im = curImem();
        uint8_t b4 = tp64_.get(state) ? 1 : 0;
        if (b4) im[0x32] |= 0x10; else im[0x32] &= (uint8_t)~0x10;
        bool tips = tp2_.get(state);
        if (((im[0x32] >> 6) & 1) != (tips ? 1 : 0)) {
            if (tips) im[0x32] |= 0x40; else im[0x32] &= (uint8_t)~0x40;
            // KLU57813P::step()
            bool konNow = false;
            if (breakPending_) { breakPending_ = false; konNow = true; lastKeyActive_ = false; }
            lu_.step(state, konNow);
        }
        if (lu_.Kon) lhStep(); // if (pLU57813P->Get_Kon()) pLH5810->step();
    }

    std::vector<uint8_t> mem_;
    uint8_t io_[256] = {};
    uint8_t keyDown_[Machine::GK_COUNT] = {};
    bool lastKeyActive_ = false;
    bool breakPending_ = false;
    uint8_t ksReg_ = 0;

    uint8_t bank1_ = 0, bank2_ = 0, bank3_ = 0, bank4_ = 0;
    bool master_ = true;
    bool switchPending_ = false;

    z80 z80_;
    CLH5801 cpu_{this};
    Lh5810 lh_;
    Hd61102 lcd1_, lcd2_;
    Lu57813 lu_;
    Pulse tp64_, tp2_;
    uint32_t lastZcyc_ = 0;
    uint32_t romHash_ = 0;
};

} // namespace

namespace pz {
Vm *createPc1600Vm() { return new Pc1600(); }
}