// pc1211.cpp - SHARP PC-1211 ("Tiny Basic") machine for zero-pockemul.
//
// Qt-free port of PockEmul:
//   src/machine/sharp/pc1211.cpp   (Cpc1211: keyboard editor, display buffers)
//   src/lcd/Lcdc_pc1211.cpp        (144x7 dot LCD, 5x7 glyph font, cursor)
//   tinybasic/tinybasic.cpp        (CTinyBasic -> pc1211_tb.cpp)
//
// The PC-1211 in PockEmul is not a cycle-accurate SC61860 CPU: its BASIC runs
// on the host-side Tiny Basic interpreter (no CPU ROM dump needed; only the
// char-1211.rom character ROM file is required by the ROM slot).
#include "vm.h"
#include "pc1211_tb.h"
#include "pc1211_font.h"
#include "g850.h"

#include <cstring>
#include <cstdio>

namespace pz {
namespace {

// PockEmul Keyb.h scancodes consumed by Cpc1211 / CTinyBasic.
enum {
    K_BRK = 0x03, K_DA = 0x04, K_UA = 0x05,
    K_MOD = 0x08, K_INS = 0x09, K_DEL = 0x0a, K_CLR = 0x0c, K_RET = 0x0d,
    K_SHT = 0x11, K_POW_ON = 0xc7, K_SQR = 0xe3
};

const int kLcdW = 144;
const int kLcdH = 7;

// PockEmul resources/pc1211/char-1211.rom is 15340 bytes.
const size_t kCharRomSize = 15340;

} // namespace

class Pc1211Vm : public Vm, public Pc1211Core {
public:
    Pc1211Vm() : basic(this) {}

    const char *id() const override { return "pc1211"; }

    bool load(const uint8_t *rom, size_t size) override {
        if (!rom || size != kCharRomSize) return false;
        romHash_ = 2166136261u;
        for (size_t i = 0; i < size; i++) romHash_ = (romHash_ ^ rom[i]) * 16777619u;
        reset();
        return true;
    }

    void reset() override {
        timer.state = 0;
        lastKey = 0;
        shiftFlag = false;
        lastBreakPress = 0;
        inputBuffer.clear();
        cursorPos = 0;
        blinkState = 0;
        basic.commandBuffer.clear();
        basic.backupCommandBuffer.clear();
        basic.outputBuffer.clear();
        basic.inputBuffer.clear();
        basic.usingFormat.clear();
        basic.angleMode = TinyBasic::DEGREE;
        basic.runMode = TinyBasic::RUN;
        basic.init();
    }

    void run(uint32_t cycles) override {
        uint32_t budget = cycles;
        while (budget > 0) {
            uint64_t before = timer.state;
            machineRun();
            uint64_t used = timer.state - before;
            if (used == 0) used = 10;
            budget = (used >= budget) ? 0 : budget - (uint32_t)used;
        }
    }

    void key(int gk, bool down) override {
        if (!down) return;
        int k = mapKey(gk);
        if (k) lastKey = (uint8_t)k;
    }
    void releaseKeys() override { lastKey = 0; }

    void pixels(uint8_t *out) const override {
        memset(out, 0, (size_t)kLcdW * kLcdH);
        TinyBasic *p = const_cast<TinyBasic *>(&basic);
        int _curPos = -1;
        QByteArray line(kLcdW / 6, 0);
        const QByteArray *buf = p->inputMode ? &inputBuffer : &p->outputBuffer;
        if (!buf->isEmpty() && buf->at(0) != '\n') {
            int _CRpos = buf->indexOf('\n');
            line.prepend(buf->mid(0, _CRpos));
            int offset = 0;
            for (int i = 0; i < line.size(); i++) {
                unsigned char c = (unsigned char)line.at(i);
                if (i == (cursorPos + offset)) {
                    if (i == (_CRpos + offset)) line.insert(i, (char)0xFE);
                    else line.insert(i, (char)0xff);
                    _curPos = i;
                    continue;
                }
                if (c >= 0x80) {
                    QByteArray ba = p->keywordsMap[c] + " ";
                    line.replace(c, ba);
                    offset += ba.size() - 1;
                    i += ba.size() - 1;
                }
            }
        }
        if (p->inputMode && line.count((char)0) == line.count()) {
            if (p->processingInput) line.prepend("?");
            else line.prepend(">");
        }
        int pos = 0;
        int _start = (p->inputMode && (_curPos > 23)) ? _curPos - 23 : 0;
        for (int i = _start; i < line.size(); i++) {
            uint8_t c = (uint8_t)(unsigned char)line.at(i);
            if (i == _curPos) continue;
            drawChar(out, c, pos);
            pos++;
        }
        if (p->inputMode) {
            if (line.at(_curPos + 1) != 0x00) {
                if (timer.msElapsed(blinkState) > 500) drawChar(out, 0xff, _curPos - _start);
                if (timer.msElapsed(blinkState) > 1000) blinkState = timer.state;
            } else {
                drawChar(out, 0xfe, _curPos - _start);
            }
        }
    }

    int width() const override { return kLcdW; }
    int height() const override { return kLcdH; }
    int clockHz() const override { return 192000; } // PockEmul setfrequency(576000/3)
    int romBanks() const override { return 1; }
    uint32_t romHash() const override { return romHash_; }

    // ---- Cpc1211 host hooks ----
    void fillSoundBuffer(int) override {}
    void print(unsigned char) override {}
    void ClearInputBuffer() override { inputBuffer.clear(); cursorPos = 0; }

private:
    TinyBasic basic;
    QByteArray inputBuffer;
    int cursorPos = 0;
    bool shiftFlag = false;
    uint8_t lastKey = 0;
    uint64_t lastBreakPress = 0;
    mutable uint64_t blinkState = 0;
    uint32_t romHash_ = 0;

    bool printerConnected() const { return false; }

    void drawChar(uint8_t *out, uint8_t c, int x) const {
        if (x < 0 || x >= kLcdW / 6) return;
        for (int ind = 0; ind < 5; ind++) {
            uint8_t data = kPc1211Font[(size_t)c * 5 + ind];
            int off = x * 6 + 4 - ind;
            for (int b = 0; b < kLcdH; b++) {
                if ((data >> b) & 1) out[b * kLcdW + off] = 1;
            }
        }
    }

    // ---- Cpc1211::Editor ----
    void Editor() {
        TinyBasic *pBASIC = &basic;
        if (lastKey == K_SQR) lastKey = 0x18;
        if (lastKey > 0) shiftFlag = false;

        switch (lastKey) {
        case 0:
        case K_POW_ON:
            lastKey = 0;
            break;
        case K_MOD:
            pBASIC->switchMode();
            lastKey = 0;
            return;
        case K_CLR:
            inputBuffer.clear();
            cursorPos = 0;
            lastKey = 0;
            break;
        case K_DA:
            if (pBASIC->runMode == TinyBasic::PRO) {
                inputBuffer.clear();
                cursorPos = 0;
                if (!pBASIC->inLIST) pBASIC->linenum = 0;
                pBASIC->nextStep = TinyBasic::LIST_NEXT;
                pBASIC->inputMode = false;
                pBASIC->outputBuffer.clear();
            }
            lastKey = 0;
            break;
        case K_UA:
            if (pBASIC->runMode == TinyBasic::PRO) {
                inputBuffer.clear();
                cursorPos = 0;
                if (!pBASIC->inLIST) pBASIC->linenum = 999;
                pBASIC->nextStep = TinyBasic::LIST_PREV;
                pBASIC->inputMode = false;
                pBASIC->outputBuffer.clear();
            }
            lastKey = 0;
            break;
        case K_LA:
            cursorPos--;
            if (cursorPos < 0) cursorPos = 0;
            lastKey = 0;
            break;
        case K_RA:
            if (cursorPos < inputBuffer.size()) cursorPos++;
            lastKey = 0;
            break;
        case K_BRK:
            pBASIC->breakFlag = true;
            break;
        case K_RET: {
            pBASIC->commandBuffer.clear();
            // remove all insert chars (0x10)
            int i = 0;
            while (i < inputBuffer.size()) {
                if (inputBuffer.at(i) == 0x10) inputBuffer.remove(i, 1);
                else i++;
            }
            pBASIC->commandBuffer.append(inputBuffer).append("\n");
            pBASIC->inputMode = false;
            lastKey = 0;
            break;
        }
        case K_DEL:
            if (cursorPos < inputBuffer.size()) inputBuffer.remove(cursorPos, 1);
            lastKey = 0;
            break;
        case K_INS:
            if (cursorPos < inputBuffer.size()) {
                inputBuffer.insert(cursorPos, (char)0x10);
                lastKey = 0;
                break;
            }
            // fall through to default (same as PockEmul)
        default:
            if (cursorPos == inputBuffer.size()) {
                inputBuffer.append((char)lastKey);
            } else {
                inputBuffer[cursorPos] = (char)lastKey;
            }
            cursorPos++;
            lastKey = 0;
        }
    }

    // ---- Cpc1211::run ----
    void machineRun() {
        TinyBasic *pBASIC = &basic;
        timer.state += 10;

        if (!printerConnected()) pBASIC->printMode = TinyBasic::DISPLAY;

        if (lastKey == K_BRK) {
            if (pBASIC->CheckRunnig()) {
                pBASIC->breakFlag = true;
            } else {
                if (lastBreakPress == 0) lastBreakPress = timer.state;
                if (timer.msElapsed(lastBreakPress) > 500 && timer.msElapsed(lastBreakPress) < 2000) {
                    // Second BREAK within 0.5-2 s: PRINT MODE ON only if a printer is connected.
                    if (printerConnected()) pBASIC->printMode = TinyBasic::PRINTER;
                } else {
                    pBASIC->printMode = TinyBasic::DISPLAY;
                }
            }
            lastKey = 0;
        }
        if (timer.msElapsed(lastBreakPress) > 2000) lastBreakPress = 0;

        if (pBASIC->pauseFlag) {
            if (timer.msElapsed(pBASIC->waitState) < 1300) return;
            pBASIC->pauseFlag = false;
            pBASIC->waitForRTN = false;
            inputBuffer.clear();
            cursorPos = 0;
            pBASIC->inputMode = false;
            pBASIC->outputBuffer.clear();
        }

        switch (lastKey) {
        case K_SHT:
            shiftFlag = !shiftFlag;
            lastKey = 0;
            break;
        }
        if (shiftFlag) {
            switch (lastKey) {
            case K_LA: lastKey = K_DEL; break;
            case K_RA: lastKey = K_INS; break;
            case K_UA: lastKey = 0x19; break;
            case K_SQR: lastKey = 0x5E; break;
            case '(': lastKey = '<'; break;
            case ')': lastKey = '>'; break;
            case 'Q': lastKey = '!'; break;
            case 'W': lastKey = '"'; break;
            case 'E': lastKey = '#'; break;
            case 'R': lastKey = '$'; break;
            case 'T': lastKey = '%'; break;
            case 'Y': lastKey = 0x5C; break;
            case 'U': lastKey = '?'; break;
            case 'I': lastKey = ':'; break;
            case 'O': lastKey = ','; break;
            case 'P': lastKey = ';'; break;
            case 'A': case 'S': case 'D': case 'F': case 'G': case 'H': case 'J': case 'K':
            case 'L': case '=': case 'Z': case 'X': case 'C': case 'V': case 'B': case 'N':
            case 'M': case ' ':
                if (pBASIC->CheckMode(TinyBasic::DEF)) {
                    inputBuffer.clear();
                    shiftFlag = false;
                    pBASIC->commandBuffer.clear();
                    pBASIC->commandBuffer.append("RUN\"").append((char)lastKey).append("\"\n");
                    pBASIC->inputMode = false;
                    lastKey = 0;
                    return;
                }
                break;
            }
        }

        if (pBASIC->waitForRTN) {
            switch (lastKey) {
            case 0:
            case K_SHT:
                return;
            case '+':
            case '-':
            case '/':
            case '*':
            case 0x5E:
                inputBuffer.clear();
                inputBuffer.append(pBASIC->outputBuffer.left(pBASIC->outputBuffer.indexOf('\n')).trimmed());
                cursorPos = inputBuffer.size();
                pBASIC->outputBuffer.clear();
                pBASIC->inputMode = true;
                break;
            case K_LA:
            case K_RA:
                if (pBASIC->inLIST) {
                    inputBuffer.clear();
                    inputBuffer.append(pBASIC->outputBuffer.left(pBASIC->outputBuffer.indexOf('\n')).trimmed());
                    pBASIC->outputBuffer.clear();
                    if (inputBuffer.indexOf(':') < 4) {
                        cursorPos = inputBuffer.indexOf(':');
                        inputBuffer[inputBuffer.indexOf(':')] = ' ';
                    }
                }
                pBASIC->inputMode = true;
                pBASIC->outputBuffer.clear();
                break;
            case K_DA:
            case K_UA:
                if (pBASIC->runMode == TinyBasic::PRO) {
                    pBASIC->inLIST = true;
                } else {
                    inputBuffer.clear();
                    cursorPos = 0;
                    pBASIC->inputMode = true;
                    pBASIC->outputBuffer.clear();
                }
                break;
            default:
                inputBuffer.clear();
                cursorPos = 0;
                pBASIC->inputMode = false;
                pBASIC->outputBuffer.clear();
                break;
            }
            pBASIC->waitForRTN = false;
        }

        if (pBASIC->inputMode) Editor();

        // CpcXXXX::run -> pCPU->step() -> CTinyBasic::loop() (always powered on).
        basic.step();
    }

    // ---- key mapping: g850::Machine::GK_* -> PC-1211 scancodes ----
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
        case G::GK_2NDF: return K_SHT;     // SHIFT (sticky shiftFlag)
        case G::GK_CLS: return K_CLR;      // CLS
        case G::GK_BASIC: return K_MOD;    // MODE (RUN -> PRO -> RESERVE -> DEF)
        case G::GK_UP: return K_UA;
        case G::GK_DOWN: return K_DA;
        case G::GK_LEFT: return K_LA;
        case G::GK_RIGHT: return K_RA;
        case G::GK_INSERT: return K_INS;
        case G::GK_BACKSPACE: return K_DEL;
        case G::GK_SQR: return K_SQR;
        default: return 0;
        }
    }
};

Vm *createPc1211Vm() { return new Pc1211Vm(); }

} // namespace pz