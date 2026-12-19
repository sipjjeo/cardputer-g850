// pockemul-zero core: Canon X-07 pocket computer (Z80 NSC800 @ 1.44 MHz + CT6834 LCD/keyboard CCU).
// Qt-free port of PockEmul src/machine/cx07.cpp + src/cpu/ct6834.cpp (GPL-2.0-or-later).
#include "vm.h"
extern "C" {
#include "z80.h"
}
#include "x07char.h"
#include <cstring>
#include <cstdio>
#include <ctime>
#include <vector>

// The z80.c in this tree is built with Z80_PAGED: memory access goes through the
// global 16 KB page tables (owned by whichever VM is active), not the callbacks.
extern const uint8_t *z80_page[4];
extern uint8_t *z80_wpage[4];

namespace {

using namespace pz;

static const int NB_POINT_CAR_X = 6;
static const int NB_POINT_CAR_Y = 8;
static const int MAX_X = 120;
static const int MAX_Y = 32;

struct CmdDef { uint8_t send; int rsp; const char *name; };
static const CmdDef CMD_T6834[0x47] = {
    {   1,   0, "Unknown"},          // 0x00
    {   1,   8, "TimeCall"},         // 0x01
    {   1,   1, "Stick"},            // 0x02
    {   1,   1, "Strig"},            // 0x03
    {   1,   1, "Strig1"},           // 0x04
    {   3,   1, "RamRead"},          // 0x05
    {   4,   0, "RamWrite"},         // 0x06
    {   3,   0, "ScrollSet"},        // 0x07
    {   1,   0, "ScrollExet"},       // 0x08
    {   2,   0, "LineClear"},        // 0x09
    {   9,   0, "TimeSet"},          // 0x0A
    {   1,   0, "CalcDay"},          // 0x0B
    {   9,   0, "AlarmSet"},         // 0x0C
    {   1,   0, "BuzzerOff"},        // 0x0D
    {   1,   0, "BuzzerOn"},         // 0x0E
    {   2, 120, "TrfLine"},          // 0x0F
    {   3,   1, "TestPoint"},        // 0x10
    {   3,   0, "Pset"},             // 0x11
    {   3,   0, "Preset"},           // 0x12
    {   3,   0, "Peor"},             // 0x13
    {   5,   0, "Line"},             // 0x14
    {   4,   0, "Circle"},           // 0x15
    {0x82,   0, "UDKWrite"},         // 0x16
    {   2,0x80, "UDKRead"},          // 0x17
    {   1,   0, "UDKOn"},            // 0x18
    {   1,   0, "UDKOff"},           // 0x19
    {  10,   0, "UDCWrite"},         // 0x1A
    {   2,   8, "UDCRead"},          // 0x1B
    {   1,   0, "UDCInt"},           // 0x1C
    {0x81,   0, "StartPgmWrite"},    // 0x1D
    {0x81,   0, "SPWriteCont"},      // 0x1E
    {   1,   0, "SPOn"},             // 0x1F
    {   1,   0, "SPOff"},            // 0x20
    {   1,0x80, "StartPgmRead"},     // 0x21
    {   1,   1, "OnStat"},           // 0x22
    {   1,   0, "OFFReq"},           // 0x23
    {   4,   0, "Locate"},           // 0x24
    {   1,   0, "CursOn"},           // 0x25
    {   1,   0, "CursOff"},          // 0x26
    {   3,   1, "TestKey"},          // 0x27
    {   2,   1, "TestChr"},          // 0x28
    {   1,   0, "InitSec"},          // 0x29
    {   2,   0, "InitDate"},         // 0x2A
    {   1,   0, "ScrOff"},           // 0x2B
    {   1,   0, "ScrOn"},            // 0x2C
    {   1,   0, "KeyBufferClear"},   // 0x2D
    {   1,   0, "ClsScr"},           // 0x2E
    {   1,   0, "Home"},             // 0x2F
    {   1,   0, "AffUdkOn"},         // 0x30
    {   1,   0, "AffUDKOff"},        // 0x31
    {   1,   0, "RepateKeyOn"},      // 0x32
    {   1,   0, "RepateKeyOff"},     // 0x33
    {   1,   0, "UDK=KANA"},         // 0x34
    {0x82,   0, "UdkContWrite"},     // 0x35
    {   1,   8, "AlarmRead"},        // 0x36
    {   1,   1, "BuzzZero"},         // 0x37
    {   1,   0, "ClickOff"},         // 0x38
    {   1,   0, "ClickOn"},          // 0x39
    {   1,   0, "LocateClose"},      // 0x3A
    {   1,   0, "KeybOn"},           // 0x3B
    {   1,   0, "KeybOff"},          // 0x3C
    {   1,   0, "ExecStartPgm"},     // 0x3D
    {   1,   0, "UnexecStartPgm"},   // 0x3E
    {   1,   0, "Sleep"},            // 0x3F
    {   1,   0, "UDKInit"},          // 0x40
    {   9,   0, "AffUDC"},           // 0x41
    {   1,   8, "ReadCar"},          // 0x42
    {   3,   2, "ScanR"},            // 0x43
    {   3,   2, "ScanL"},            // 0x44
    {   1,   1, "TimeChk"},          // 0x45
    {   1,   1, "AlmChk"},           // 0x46
};

static const int UDK_OFS[12] = { 0, 42, 84, 126, 168, 210, 256, 298, 340, 382, 424, 466 };
static const int UDK_SIZE[12] = { 42, 42, 42, 42, 42, 46, 42, 42, 42, 42, 42, 46 };

struct PortFX { uint8_t F0, F1, F2, F3, F4, F5, F6, F7; };

enum {
    K_OFF = 0x01, K_Q, K_W, K_E, K_R, K_T, K_Y, K_U, K_A, K_S, K_D, K_F, K_G, K_H, K_J, K_K,
    K_Z, K_X, K_C, K_V, K_B, K_N, K_M, K_COMMA, K_BASIC, K_TEXT, K_CAPS, K_KANA, K_TAB, K_SPACE,
    K_DOWN, K_UP, K_LEFT, K_RIGHT, K_ANS, K_0, K_PERIOD, K_EQUAL, K_PLUS, K_RETURN, K_L, K_SEMICOLON,
    K_CONST, K_1, K_2, K_3, K_MINUS, K_MPLUS, K_I, K_O, K_INSERT, K_4, K_5, K_6, K_ASTER, K_RCM,
    K_P, K_BACKSPACE, K_PI, K_7, K_8, K_9, K_SLASH, K_RKAKKO, K_NPR, K_DEG, K_SQR, K_SQU, K_HAT,
    K_LKAKKO, K_RCP, K_MDF, K_2NDF, K_SIN, K_COS, K_LN, K_LOG, K_TAN, K_FE, K_CLS, K_BREAK,
    K_SHIFT, K_COUNT
};

class X07 : public Vm {
public:
    X07() { memset(mem_, 0, sizeof mem_); reset(); }

    const char *id() const override { return "x07"; }
    int width() const override { return 120; }
    int height() const override { return 32; }
    int clockHz() const override { return 1440000; }
    int romBanks() const override { return 1; }
    uint32_t romHash() const override { return romHash_; }

    bool load(const uint8_t *rom, size_t size) override {
        if (!rom) return false;
        if (size != 0x5000 && size != 0x5001) return false; // 20 KB BASIC ROM (PockEmul dump has 1 trailing byte)
        memcpy(rom_, rom, 0x5000);
        romHash_ = 2166136261u;
        for (size_t i = 0; i < 0x5000; i++) romHash_ = (romHash_ ^ rom[i]) * 16777619u;
        reset();
        return true;
    }

    void reset() override {
        memset(mem_, 0, 0x10000);            // 0000-9FFF RAM
        memcpy(mem_ + 0xB000, rom_, 0x5000); // B000-FFFF BASIC ROM
        memset(ramVideo_, 0, sizeof ramVideo_);
        memset(ctl_, 0, sizeof ctl_);
        portR_ = PortFX{};
        portW_ = PortFX{};
        initUdk();
        scrollMinY_ = 0; scrollMaxY_ = 4;
        cursX_ = cursY_ = 0; locX_ = locY_ = 0;
        cursor_ = false; locateOn_ = false; affUdk_ = false;
        stick_ = 0; strig_ = 0xFF; strig1_ = 0xFF; breakFlag_ = false;
        keyEntry_ = true; lcdOn_ = true; poweredOff_ = false;
        clavier_.clear(); lastKey_ = 0; shiftHeld_ = false;
        cmdLen_ = 0; cmdCpt_ = 0; rspPos_ = 0; rspLen_ = 0; it6834_ = 0; nb_ = 0;
        memset(cmdBuf_, 0, sizeof cmdBuf_);
        memset(rsp_, 0, sizeof rsp_);
        modeK7_ = modeBuz_ = modeSerie_ = false;
        intNsc800BB_ = 0;

        memset(&cpu_, 0, sizeof cpu_);
        z80_init(&cpu_);
        cpu_.userdata = this;
        cpu_.read_byte = cbRead;
        cpu_.write_byte = cbWrite;
        cpu_.port_in = cbIn;
        cpu_.port_out = cbOut;
        cpu_.pc = 0xC3C3;    // X-07 cold boot entry inside the BASIC ROM
        cpu_.sp = 0xFFFF;
        cpu_.a = 0xFF;
        cpu_.iff1 = 0; cpu_.iff2 = 0; cpu_.halted = 0;
        cpu_.iff_delay = 0;
        cpu_.cyc = 0;
        // 64 KB flat map: 0000-7FFF RAM, 8000-BFFF RAM/VRAM window, C000-FFFF ROM (read-only)
        z80_page[0] = mem_;          z80_wpage[0] = mem_;
        z80_page[1] = mem_ + 0x4000; z80_wpage[1] = mem_ + 0x4000;
        z80_page[2] = mem_ + 0x8000; z80_wpage[2] = mem_ + 0x8000;
        z80_page[3] = mem_ + 0xC000; z80_wpage[3] = nullptr;
        lastCyc_ = 0;
        totalCyc_ = 0;
        blinkOn_ = true;
    }

    void run(uint32_t cycles) override {
        uint32_t budget = cycles;
        // Guard against instructions that consume 0 cycles: iterate by cycle budget.
        while (budget > 0) {
            if (poweredOff_) break;
            slice();
            uint32_t now = (uint32_t)cpu_.cyc;
            uint32_t used = now - (uint32_t)lastCyc_;
            lastCyc_ = cpu_.cyc;
            if (used > budget) used = budget;
            budget -= used;
            totalCyc_ += used;
            if (used == 0 && cpu_.halted) { cpu_.cyc += 4; budget = budget > 4 ? budget - 4 : 0; }

        }
        blinkOn_ = ((totalCyc_ / 720000) & 1) == 0; // 500 ms @ 1.44 MHz

    }

    void key(int gk, bool down) override {
        if (down) keyDown(gk); else keyUp(gk);
    }

    void releaseKeys() override {
        shiftHeld_ = false;
        stick_ = 0;
        strig1_ = 0xFF;
        strig_ = 0xFF;
    }

    void pixels(uint8_t *out) const override {
        memset(out, 0, (size_t)MAX_X * MAX_Y);
        if (!lcdOn_) return;
        for (int x = 0; x < MAX_X; x++) {
            for (int y = 0; y < MAX_Y; y++) {
                int v = ramVideo_[x][y] != 0;
                if (cursor_ && blinkOn_ && (x / 6) == cursX_ && (y / 8) == cursY_) v ^= 1;
                out[y * MAX_X + x] = (uint8_t)v;
            }
        }
    }

private:
    // ---------------- state ----------------
    z80 cpu_{};
    uint64_t lastCyc_ = 0;
    uint64_t totalCyc_ = 0;
    bool blinkOn_ = true;

    uint8_t mem_[0x10000];
    uint8_t rom_[0x5000];
    uint32_t romHash_ = 0;

    uint8_t ramVideo_[MAX_X][MAX_Y];
    uint8_t ctl_[0x2200];       // CT6834 internal RAM (0xC000-0xE1FF)

    PortFX portR_{}, portW_{};
    uint8_t cmdBuf_[0x208];
    int cmdLen_ = 0, cmdCpt_ = 0;
    uint8_t rsp_[256];
    int rspPos_ = 0, rspLen_ = 0;
    int it6834_ = 0;
    uint8_t nb_ = 0;
    uint8_t intNsc800BB_ = 0;
    bool modeK7_ = false, modeBuz_ = false, modeSerie_ = false;

    int scrollMinY_ = 0, scrollMaxY_ = 4;
    int cursX_ = 0, cursY_ = 0, locX_ = 0, locY_ = 0;
    bool cursor_ = false, locateOn_ = false, affUdk_ = false;
    uint8_t stick_ = 0, strig_ = 0xFF, strig1_ = 0xFF;
    bool breakFlag_ = false, keyEntry_ = true, lcdOn_ = false, poweredOff_ = false;
    std::vector<uint8_t> clavier_;
    uint8_t lastKey_ = 0;
    bool shiftHeld_ = false;

    // ---------------- z80 callbacks ----------------
    static uint8_t cbRead(void *u, uint16_t a) { return static_cast<X07 *>(u)->mem_[a]; }
    static void cbWrite(void *u, uint16_t a, uint8_t v) {
        X07 *x = static_cast<X07 *>(u);
        if (a <= 0x9FFF) x->mem_[a] = v;   // RAM only; B000-FFFF is ROM
    }
    static uint8_t cbIn(z80 *z, uint8_t port) { return static_cast<X07 *>(z->userdata)->portIn(port); }
    static void cbOut(z80 *z, uint8_t port, uint8_t v) { static_cast<X07 *>(z->userdata)->portOut(port, v); }

    // ---------------- interrupt (NSC800 style RST vector = CALL addr) ----------------
    void irqVec(uint16_t vec) {
        if (cpu_.sp < 2) return;
        cpu_.iff1 = 0; cpu_.iff2 = 0; cpu_.halted = 0;
        cpu_.sp -= 2;
        mem_[cpu_.sp] = (uint8_t)(cpu_.pc & 0xFF);
        mem_[cpu_.sp + 1] = (uint8_t)(cpu_.pc >> 8);
        cpu_.pc = vec;
        cpu_.cyc += 19;
    }

    void slice() {
        if (cpu_.iff1 && cpu_.iff_delay == 0) {
            if (lastKey_ > 0) {
                portR_.F1 = lastKey_;
                lastKey_ = 0;
                portR_.F0 = 0x00;
                portR_.F2 |= 0x01;
                it6834_ = 0;
                irqVec(0x3C);
                return;
            }
            if (breakFlag_) {
                portR_.F0 = 0x80;
                portR_.F1 = 0x05;
                portR_.F2 |= 0x01;
                it6834_ = 0;
                breakFlag_ = false;
                irqVec(0x3C);
                return;
            }
            if (it6834_) {
                if (it6834_ == 1) {
                    // LEC_T6834
                    portR_.F0 = 0x40;
                    portR_.F1 = rsp_[rspPos_];
                    portR_.F2 |= 0x01;
                    it6834_ = 0;
                    irqVec(0x3C);
                    return;
                } else if (it6834_ == 2) {
                    portR_.F0 = 0x80;
                    portR_.F1 = nb_;
                    portR_.F2 |= 0x01;
                    nb_++;
                    if (nb_ == 4 || nb_ == 7) nb_++;
                    it6834_ = 0;
                    irqVec(0x3C);
                    return;
                }
            }
        }
        // plain instruction step
        if (cpu_.halted) { cpu_.cyc += 4; return; }
        z80_exec_one(&cpu_);
        z80_take_interrupts(&cpu_); // tick the EI delay (no pending INT is generated via z80_gen_int here)
    }

    // ---------------- I/O ports ----------------
    uint8_t portIn(uint8_t port) {
        switch (port) {
        case 0xF0: return portR_.F0;
        case 0xF1: return portR_.F1;
        case 0xF2:
            if (portW_.F5 & 0x04) portR_.F2 |= 0x02; else portR_.F2 &= 0xFD;
            return portR_.F2 | 0x82;
        case 0xF3: return portR_.F3;
        case 0xF4: return portR_.F4;
        case 0xF5: return portR_.F5;
        case 0xF6: {
            uint8_t v = portR_.F6;
            if (modeK7_) v |= 0x05;
            if (modeSerie_ && (portW_.F6 & 0x01)) v |= 0x05;
            return v;
        }
        case 0xF7: return portR_.F7;
        default: return 0xFF;
        }
    }

    void portOut(uint8_t port, uint8_t val) {
        switch (port) {
        case 0xBB: intNsc800BB_ = val; break;
        case 0xF0: portW_.F0 = val; break;
        case 0xF1: portW_.F1 = val; break;
        case 0xF2: portW_.F2 = val; manageSound(); break;
        case 0xF3: portW_.F3 = val; manageSound(); break;
        case 0xF4:
            portW_.F4 = val; portR_.F4 = val;
            modeK7_ = ((val & 0x0D) == 0x09);
            modeBuz_ = ((val & 0x0E) == 0x0E);
            modeSerie_ = ((val & 0x0D) == 0x04);
            if (portW_.F5 & 0x04) { /* K7 / serial receive not emulated */ }
            break;
        case 0xF5:
            portW_.F5 = val;
            if (val & 0x01) receiveAck();
            if (val & 0x02) sendTo6834(portW_.F1);
            break;
        case 0xF6: portW_.F6 = val; break;
        case 0xF7: portW_.F7 = val; break;
        default: break;
        }
    }

    void manageSound() {
        // Buzzer: access to F2/F3 sets the divisor; audio output is not produced in this port.
        (void)(((portW_.F3 & 0x0F) << 8) | portW_.F2);
    }

    // ---------------- CT6834 command channel ----------------
    void receiveAck() {
        rspPos_++;
        if (rspPos_ < rspLen_) it6834_ = 1;
        portR_.F2 &= 0xFE;
    }

    void sendTo6834(uint8_t val) {
        if (!cmdCpt_) {
            if (locateOn_ && (val & 0x7F) != 0x24 && val >= 0x20 && val < 0x80) {
                cursX_++;
                affCar((uint8_t)cursX_, (uint8_t)cursY_, val);
                return;
            }
            locateOn_ = false;
            uint8_t c = val & 0x7F;
            if (c < 0x47) {
                cmdBuf_[cmdCpt_++] = c;
                cmdLen_ = CMD_T6834[c].send;
                rspLen_ = CMD_T6834[c].rsp;
            }
        } else {
            cmdBuf_[cmdCpt_++] = val;
            if ((cmdLen_ & 0x80) && cmdCpt_ > (cmdLen_ & 0x7F) && val == 0)
                cmdLen_ = cmdCpt_;
            if (cmdCpt_ == 2) {
                if (cmdBuf_[0] == 0x0C && cmdBuf_[1] == 0xB0) {
                    clrScr();
                    cmdBuf_[0] = cmdBuf_[1] & 0x7F;
                    cmdLen_ = CMD_T6834[cmdBuf_[0]].send;
                    rspLen_ = CMD_T6834[cmdBuf_[0]].rsp;
                    cmdCpt_--;
                } else if (cmdBuf_[0] == 0x07 && cmdBuf_[1] > 4) {
                    cmdBuf_[0] = cmdBuf_[1] & 0x7F;
                    if (cmdBuf_[0] < 0x47) {
                        cmdLen_ = CMD_T6834[cmdBuf_[0]].send;
                        rspLen_ = CMD_T6834[cmdBuf_[0]].rsp;
                    }
                    cmdCpt_--;
                }
            }
        }
        if (cmdCpt_ && cmdCpt_ == cmdLen_) {
            memset(rsp_, 0, sizeof rsp_);
            rspPos_ = 0;
            rspLen_ = initReponse(cmdBuf_[0]);
            if (rspLen_) it6834_ = 1;
            cmdCpt_ = 0;
        }
    }

    // ---------------- graphics ----------------
    void setPix(int x, int y, int v) {
        if (x >= 0 && x < MAX_X && y >= 0 && y < MAX_Y) ramVideo_[x][y] = (uint8_t)(v ? 1 : 0);
    }
    void affCar(int x, int y, uint8_t car) {
        int ox = x * NB_POINT_CAR_X, oy = y * NB_POINT_CAR_Y;
        for (int py = 0; py < 8; py++) {
            uint8_t mask = 0x80;
            for (int px = 0; px < 6; px++) {
                setPix(ox + px, oy + py, (X07_CarDef[car][py] & mask) ? 1 : 0);
                mask >>= 1;
            }
        }
    }
    void clrScr() { memset(ramVideo_, 0, sizeof ramVideo_); }
    void lineClear(int line) {
        int y0 = line * 8;
        for (int x = 0; x < MAX_X; x++)
            for (int y = y0; y < y0 + 8 && y < MAX_Y; y++)
                ramVideo_[x][y] = 0;
    }
    void scrollVideo() {
        for (int x = 0; x < MAX_X; x++)
            for (int y = scrollMinY_ * 8; y < scrollMaxY_ * 8; y++) {
                if (y < (scrollMaxY_ - 1) * 8) setPix(x, y, y + 8 < MAX_Y ? ramVideo_[x][y + 8] : 0);
                else setPix(x, y, 0);
            }
    }
    void line(int x1, int y1, int x2, int y2) { // Bresenham
        int dx = x2 - x1, dy = y2 - y1;
        int sx = dx >= 0 ? 1 : -1, sy = dy >= 0 ? 1 : -1;
        if (dx < 0) dx = -dx;
        if (dy < 0) dy = -dy;
        if (dx >= dy) {
            int err = dx / 2;
            for (;;) {
                setPix(x1, y1, 1);
                if (x1 == x2) break;
                err -= dy; if (err < 0) { y1 += sy; err += dx; }
                x1 += sx;
            }
        } else {
            int err = dy / 2;
            for (;;) {
                setPix(x1, y1, 1);
                if (y1 == y2) break;
                err -= dx; if (err < 0) { x1 += sx; err += dy; }
                y1 += sy;
            }
        }
    }
    void circle(int cx, int cy, int r) { // midpoint circle (8 octants)
        int x = 0, y = r, d = 1 - r;
        while (x <= y) {
            setPix(cx + x, cy + y, 1); setPix(cx - x, cy + y, 1);
            setPix(cx + x, cy - y, 1); setPix(cx - x, cy - y, 1);
            setPix(cx + y, cy + x, 1); setPix(cx - y, cy + x, 1);
            setPix(cx + y, cy - x, 1); setPix(cx - y, cy - x, 1);
            if (d < 0) { d += 2 * x + 3; } else { d += 2 * (x - y) + 5; y--; }
            x++;
        }
    }
    void initUdk() {
        memcpy(ctl_ + 0x800 + UDK_OFS[0], "tim?TIME$\r", 11);
        memcpy(ctl_ + 0x800 + UDK_OFS[1], "cldCLOAD", 9);
        memcpy(ctl_ + 0x800 + UDK_OFS[2], "locLOCATE", 10);
        memcpy(ctl_ + 0x800 + UDK_OFS[3], "lstLIST", 8);
        memcpy(ctl_ + 0x800 + UDK_OFS[4], "runRUN\r", 7);
        memcpy(ctl_ + 0x800 + UDK_OFS[5], "nul", 4);
        memcpy(ctl_ + 0x800 + UDK_OFS[6], "dat?DATE$\r", 11);
        memcpy(ctl_ + 0x800 + UDK_OFS[7], "csaCSAVE", 9);
        memcpy(ctl_ + 0x800 + UDK_OFS[8], "prtPRINT", 9);
        memcpy(ctl_ + 0x800 + UDK_OFS[9], "slpSLEEP", 9);
        memcpy(ctl_ + 0x800 + UDK_OFS[10], "cntCONT\r", 9);
        memcpy(ctl_ + 0x800 + UDK_OFS[11], "nul", 4);
    }
    void affUdkOn() {
        int x = 0;
        for (int i = 0; i < 5; i++) {
            affCar(x++, 3, 131);
            for (int j = 0; j < 3; j++) affCar(x++, 3, ctl_[0x800 + UDK_OFS[i] + j]);
        }
    }

    // ---------------- keyboard matrix ----------------
    bool clHas(uint8_t c) const {
        uint8_t up = (c >= 'a' && c <= 'z') ? (uint8_t)(c - 32) : c;
        for (uint8_t k : clavier_) if (k == c || k == up) return true;
        return false;
    }
    uint8_t getKey(uint16_t strobe) {
        uint8_t data = 0;
        if (strobe & 0x01) {
            if (clHas('a')) data |= 0x3F;   // PockEmul placeholder keys (phonetic layer not emulated)
            if (clHas(' ')) data |= 0x40;
        }
        if (strobe & 0x02) {
            static const char r[7] = {'z','x','c','v','b','n','m'};
            for (int i = 0; i < 7; i++) if (clHas((uint8_t)r[i])) data |= (uint8_t)(1 << i);
            if (clHas('a')) data |= 0x80;
        }
        if (strobe & 0x04) {
            static const char r[8] = {'a','s','d','f','g','h','j','k'};
            for (int i = 0; i < 8; i++) if (clHas((uint8_t)r[i])) data |= (uint8_t)(1 << i);
        }
        if (strobe & 0x08) {
            static const char r[8] = {'q','w','e','r','t','y','u','i'};
            for (int i = 0; i < 8; i++) if (clHas((uint8_t)r[i])) data |= (uint8_t)(1 << i);
        }
        if (strobe & 0x10) {
            static const char r[8] = {'!','"','#','$','%','&',0,'('};
            for (int i = 0; i < 8; i++) if (r[i] && clHas((uint8_t)r[i])) data |= (uint8_t)(1 << i);
        }
        if (strobe & 0x20) {
            // F1..F6 arrive as UDK text in Clavier, so the raw matrix row stays empty.
        }
        if (strobe & 0x40) {
            if (clHas('.')) data |= 0x01;
            if (clHas('/')) data |= 0x02;
            if (clHas('?')) data |= 0x04;
            if (clhasKey(0x0D)) data |= 0x08;
            if (clHas('a')) data |= 0xF0;
        }
        return data;
    }

    // ---------------- CT6834 command responses ----------------
    int initReponse(uint8_t ordre) {
        int lng = CMD_T6834[ordre].rsp;
        switch (ordre & 0x7F) {
        case 0x00: break;
        case 0x01: {
            time_t t = time(nullptr);
            struct tm tmv;
            localtime_r(&t, &tmv);
            int year = tmv.tm_year + 1900;
            rsp_[0] = (uint8_t)(((year - 100) >> 8) & 0xFF);
            rsp_[1] = (uint8_t)(year & 0xFF);
            rsp_[2] = (uint8_t)(tmv.tm_mon + 1);
            rsp_[3] = (uint8_t)tmv.tm_mday;
            int dow = tmv.tm_wday == 0 ? 7 : tmv.tm_wday; // Qt dayOfWeek Mon=1..Sun=7
            rsp_[4] = (uint8_t)(~(((1 << (7 - dow)) - 1) & 0xFF));
            rsp_[5] = (uint8_t)tmv.tm_hour;
            rsp_[6] = (uint8_t)tmv.tm_min;
            rsp_[7] = (uint8_t)tmv.tm_sec;
            break;
        }
        case 0x02: {
            static const uint8_t map[16] = {0x30,0x31,0x33,0x32,0x35,0x34,0x34,0x33,0x37,0x38,0x39,0x39,0x36,0x39,0x34,0x30};
            rsp_[0] = stick_ < 16 ? map[stick_] : 0x30;
            break;
        }
        case 0x03: rsp_[0] = strig_; clavier_.clear(); break;
        case 0x04: rsp_[0] = strig1_; clavier_.clear(); break;
        case 0x05: { // RamRead
            uint16_t addr = (uint16_t)(cmdBuf_[1] + (cmdBuf_[2] << 8)) | 0xC000;
            if (addr == 0xC00E) rsp_[0] = 0x0A;
            else if (addr == 0xD000) rsp_[0] = 0x30;
            else rsp_[0] = ctl_[(addr - 0xC000) & 0x1FFF];
            break;
        }
        case 0x06: // RamWrite
            ctl_[(cmdBuf_[2] + (cmdBuf_[3] << 8)) & 0x1FFF] = cmdBuf_[1];
            break;
        case 0x07: scrollMinY_ = cmdBuf_[1]; scrollMaxY_ = cmdBuf_[2] + 1; break;
        case 0x08: scrollVideo(); break;
        case 0x09: lineClear(cmdBuf_[1]); break;
        case 0x0A: case 0x0B: case 0x0C: break;
        case 0x0D: case 0x0E: case 0x0F: {
            int sy = cmdBuf_[1];
            for (int i = 0; i < 120; i++) rsp_[i] = sy < 32 ? ramVideo_[i][sy] : 0;
            break;
        }
        case 0x10: {
            int sx = cmdBuf_[1], sy = cmdBuf_[2];
            rsp_[0] = (sx < MAX_X && sy < MAX_Y) ? (ramVideo_[sx][sy] ? 0x00 : 0xFF) : 0;
            break;
        }
        case 0x11: setPix(cmdBuf_[1], cmdBuf_[2], 1); break;
        case 0x12: setPix(cmdBuf_[1], cmdBuf_[2], 0); break;
        case 0x13: if (cmdBuf_[1] < MAX_X && cmdBuf_[2] < MAX_Y) setPix(cmdBuf_[1], cmdBuf_[2], !ramVideo_[cmdBuf_[1]][cmdBuf_[2]]); break;
        case 0x14: line(cmdBuf_[1], cmdBuf_[2], cmdBuf_[3], cmdBuf_[4]); break;
        case 0x15: circle(cmdBuf_[1], cmdBuf_[2], cmdBuf_[3]); break;
        case 0x16: {
            unsigned fk = cmdBuf_[1];
            if (fk < 12) for (int i = 0; i < UDK_SIZE[fk]; i++) ctl_[0x800 + UDK_OFS[fk] + i] = cmdBuf_[2 + i];
            break;
        }
        case 0x17: {
            unsigned fk = cmdBuf_[1];
            if (fk < 12) {
                for (int i = 0; i < 42; i++) {
                    uint8_t c = ctl_[0x800 + UDK_OFS[fk] + i];
                    rsp_[i] = c;
                    if (!c) return i + 1;
                }
            }
            return 43;
        }
        case 0x18: case 0x19: break;
        case 0x1A: for (int i = 0; i < 8; i++) X07_CarDef[cmdBuf_[1]][i] = cmdBuf_[2 + i]; break;
        case 0x1B: for (int i = 0; i < 8; i++) rsp_[i] = X07_CarDef[cmdBuf_[1]][i]; break;
        case 0x1D: case 0x1E:
            for (int i = 0; i < 0x100 && cmdBuf_[i + 1]; i++) ctl_[0xE00 + i] = cmdBuf_[12 + i];
            break;
        case 0x1F: case 0x20: break;
        case 0x21:
            for (int i = 0; i < 0x200; i++) { uint8_t c = ctl_[0xE00 + i]; rsp_[i] = c; if (!c) return i + 1; }
            return 0x201;
        case 0x22: rsp_[0] = ctl_[0x0006]; break;
        case 0x23:
            turnOff();
            break;
        case 0x24: {
            uint8_t lx = cmdBuf_[1], ly = cmdBuf_[2], car = cmdBuf_[3];
            locateOn_ = !((locX_ == lx) && (locY_ == ly));
            locX_ = cursX_ = lx; locY_ = cursY_ = ly;
            if (car) affCar(lx, ly, car);
            break;
        }
        case 0x25: cursor_ = true; break;
        case 0x26: cursor_ = false; break;
        case 0x27: {
            uint16_t matrix = (uint16_t)(cmdBuf_[1] | (cmdBuf_[2] << 8));
            rsp_[0] = getKey(matrix);
            break;
        }
        case 0x28:
            if (clHas(cmdBuf_[1])) { rsp_[0] = 0; clavier_.clear(); }
            else rsp_[0] = 0xFF;
            break;
        case 0x29: case 0x2A: break;
        case 0x2B: lcdOn_ = false; break;
        case 0x2C: lcdOn_ = true; break;
        case 0x2D: clavier_.clear(); break;
        case 0x2E: clrScr(); break;
        case 0x2F: break;
        case 0x30: affUdk_ = true; affUdkOn(); break;
        case 0x31: affUdk_ = false; lineClear(3); break;
        case 0x37: rsp_[0] = 0; break;
        case 0x3B: keyEntry_ = true; break;
        case 0x3C: keyEntry_ = false; break;
        case 0x3F:
            ctl_[0x0006] |= 0x41;
            turnOff();
            break;
        case 0x40: initUdk(); break;
        case 0x41: break;
        case 0x42: memset(rsp_, 0, 8); break;
        case 0x43: case 0x44: rsp_[0] = 0; rsp_[1] = 0; break;
        case 0x45: case 0x46: rsp_[0] = 0; break;
        default: break;
        }
        return lng;
    }

    bool clhasKey(uint8_t c) const { return clHas(c); }

    void turnOff() {
        ctl_[0x0006] &= 0xBF;
        ctl_[0x0006] |= 0x01;
        lcdOn_ = false;
        poweredOff_ = true;
    }

    void wake() {
        poweredOff_ = false;
        lcdOn_ = true;
        cpu_.pc = 0xC3C3;
        cpu_.sp = 0xFFFF;
        cpu_.iff1 = cpu_.iff2 = 0; cpu_.halted = 0;
        cpu_.iff_delay = 0;
        cpu_.interrupt_mode = 0;
        cpu_.i = 0; cpu_.r = 0;
        cpu_.ix = 0; cpu_.iy = 0;
        cmdCpt_ = 0; it6834_ = 0; rspPos_ = 0;
        clavier_.clear(); lastKey_ = 0;
    }

// ---------------- keyboard translation (GK_* -> X-07 ASCII codes) ----------------
    void pushKey(uint8_t k) {
        clavier_.push_back(k);
        lastKey_ = k;
    }
    void addFKey(int fk) {
        if (fk < 0 || fk >= 12) return;
        for (int i = 3; i < UDK_SIZE[fk] && ctl_[0x800 + UDK_OFS[fk] + i]; i++)
            pushKey(ctl_[0x800 + UDK_OFS[fk] + i]);
    }

    void keyDown(int gk) {
        if (poweredOff_) wake();
        if (gk == K_SHIFT) { shiftHeld_ = true; return; }

        strig_ = 0x00;
        switch (gk) {
        case K_SIN: addFKey(shiftHeld_ ? 6 : 0); return;
        case K_COS: addFKey(shiftHeld_ ? 7 : 1); return;
        case K_TAN: addFKey(shiftHeld_ ? 8 : 2); return;
        case K_LN:  addFKey(shiftHeld_ ? 9 : 3); return;
        case K_LOG: addFKey(shiftHeld_ ? 10 : 4); return;
        case K_SQR: strig_ = 0x00; addFKey(shiftHeld_ ? 11 : 5); return;
        case K_UP:    stick_ |= 0x01; pushKey(0x1E); return;
        case K_RIGHT: stick_ |= 0x02; pushKey(0x1C); return;
        case K_DOWN:  stick_ |= 0x04; pushKey(0x1F); return;
        case K_LEFT:  stick_ |= 0x08; pushKey(0x1D); return;
        case K_RETURN: pushKey(0x0D); return;
        case K_SPACE: strig1_ = 0x00; pushKey(0x20); return;
        case K_BACKSPACE: case K_BREAK: case K_CLS: breakFlag_ = true; return;
        case K_OFF: turnOff(); return;
        default: break;
        }
        int v = gkToChar(gk, shiftHeld_);
        if (v > 0) pushKey((uint8_t)v);
    }

    void keyUp(int gk) {
        switch (gk) {
        case K_UP: stick_ &= ~0x01; break;
        case K_RIGHT: stick_ &= ~0x02; break;
        case K_DOWN: stick_ &= ~0x04; break;
        case K_LEFT: stick_ &= ~0x08; break;
        case K_SPACE: strig1_ = 0xFF; break;
        case K_SQR: strig_ = 0xFF; break;
        case K_SHIFT: shiftHeld_ = false; break;
        default: break;
        }
    }

    static int gkToChar(int gk, bool shift) {
        switch (gk) {
        case K_Q: return shift ? 'q' : 'Q'; case K_W: return shift ? 'w' : 'W';
        case K_E: return shift ? 'e' : 'E'; case K_R: return shift ? 'r' : 'R';
        case K_T: return shift ? 't' : 'T'; case K_Y: return shift ? 'y' : 'Y';
        case K_U: return shift ? 'u' : 'U'; case K_I: return shift ? 'i' : 'I';
        case K_O: return shift ? 'o' : 'O'; case K_P: return shift ? 'p' : 'P';
        case K_A: return shift ? 'a' : 'A'; case K_S: return shift ? 's' : 'S';
        case K_D: return shift ? 'd' : 'D'; case K_F: return shift ? 'f' : 'F';
        case K_G: return shift ? 'g' : 'G'; case K_H: return shift ? 'h' : 'H';
        case K_J: return shift ? 'j' : 'J'; case K_K: return shift ? 'k' : 'K';
        case K_L: return shift ? 'l' : 'L'; case K_Z: return shift ? 'z' : 'Z';
        case K_X: return shift ? 'x' : 'X'; case K_C: return shift ? 'c' : 'C';
        case K_V: return shift ? 'v' : 'V'; case K_B: return shift ? 'b' : 'B';
        case K_N: return shift ? 'n' : 'N'; case K_M: return shift ? 'm' : 'M';
        case K_0: return shift ? '=' : '0';
        case K_1: return shift ? '!' : '1'; case K_2: return shift ? '"' : '2';
        case K_3: return shift ? '#' : '3'; case K_4: return shift ? '$' : '4';
        case K_5: return shift ? '%' : '5'; case K_6: return shift ? '&' : '6';
        case K_7: return shift ? 0x27 : '7'; case K_8: return shift ? '(' : '8';
        case K_9: return shift ? ')' : '9';
        case K_COMMA: return shift ? '?' : ',';
        case K_PERIOD: return '.';
        case K_SLASH: return '/';
        case K_SEMICOLON: return shift ? ':' : ';';
        case K_MINUS: return '-';
        case K_PLUS: return '+';
        case K_ASTER: return '*';
        case K_EQUAL: return '=';
        case K_LKAKKO: return '(';
        case K_RKAKKO: return ')';
        case K_HAT: return '^';
        default: return -1;
        }
    }
};

} // namespace

namespace pz {
Vm *createX07Vm() { return new X07(); }
}