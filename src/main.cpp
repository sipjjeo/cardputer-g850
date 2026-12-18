// PC-G850 emulator for M5Stack Cardputer-ADV (ESP32-S3FN8, 240x135 ST7789V2, 56-key TCA8418)
// Core: g850::Machine from litchi-gh/pc-g850_emulator_pockecom (src/native), patched for MCU:
//   - ROM stays in flash XIP (g850rom partition) -> init_mapped(), no 352KB RAM copy
//   - LCD duty/scan sampling buffers disabled (G850_MCU) -> saves ~41KB RAM and a lot of CPU
//   - audio ring reduced to 4096 bytes
// LCD is drawn 1:1 (144x48) at (48,43) on the 240x135 host UI.

#include <Arduino.h>
#include <M5Cardputer.h>
#include <SD.h>
#include <SPI.h>
#include <Preferences.h>
#include <esp_partition.h>
#include <esp_timer.h>
#include <esp_system.h>
#include <cstdio>
#include <cstring>

#include "core/g850.h"
#include "font5x7.h"

// ---------------- screen / colors ----------------
static constexpr int SCR_W = 240;
static constexpr int SCR_H = 135;
static constexpr int LCD_X = 48;
static constexpr int LCD_Y = 43;
static constexpr int LCD_W = 144;
static constexpr int LCD_H = 48;

static constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
    return uint16_t(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

// ---------------- themes (switchable at runtime) ----------------
struct ThemePalette {
    const char *name;
    uint16_t bg, glass, ink, accent, dim, border, card, bar, line, text, off;
};
static const ThemePalette THEMES[] = {
    {"PHOSPHOR", rgb(12, 16, 13), rgb(188, 208, 176), rgb(38, 46, 40), rgb(230, 185, 92),
     rgb(75, 85, 78), rgb(52, 73, 59), rgb(19, 27, 22), rgb(19, 26, 22), rgb(36, 51, 41),
     rgb(174, 191, 171), rgb(24, 34, 27)},
    {"AMBER", rgb(14, 10, 5), rgb(236, 196, 120), rgb(46, 33, 16), rgb(255, 176, 64),
     rgb(120, 92, 52), rgb(86, 64, 34), rgb(26, 19, 10), rgb(24, 17, 9), rgb(52, 38, 20),
     rgb(222, 186, 130), rgb(30, 23, 12)},
    {"ICE", rgb(6, 11, 16), rgb(190, 220, 236), rgb(24, 38, 50), rgb(90, 200, 255),
     rgb(58, 84, 102), rgb(36, 62, 82), rgb(10, 20, 28), rgb(9, 18, 26), rgb(22, 42, 58),
     rgb(168, 204, 226), rgb(12, 24, 34)},
    {"VIOLET", rgb(11, 7, 18), rgb(222, 202, 244), rgb(40, 28, 58), rgb(196, 120, 255),
     rgb(86, 66, 112), rgb(62, 44, 90), rgb(20, 14, 32), rgb(18, 12, 30), rgb(40, 28, 60),
     rgb(200, 178, 232), rgb(24, 16, 38)},
    {"CRIMSON", rgb(15, 7, 8), rgb(244, 206, 206), rgb(50, 24, 26), rgb(255, 90, 96),
     rgb(110, 70, 74), rgb(80, 44, 48), rgb(28, 12, 14), rgb(25, 11, 13), rgb(54, 28, 30),
     rgb(226, 174, 176), rgb(34, 16, 18)},
    {"MONO", rgb(10, 10, 10), rgb(224, 224, 220), rgb(30, 30, 30), rgb(255, 255, 255),
     rgb(110, 110, 110), rgb(70, 70, 70), rgb(22, 22, 22), rgb(20, 20, 20), rgb(46, 46, 46),
     rgb(184, 184, 184), rgb(28, 28, 28)},
};
static const int THEME_COUNT = (int)(sizeof(THEMES) / sizeof(THEMES[0]));
static uint8_t g_themeIdx = 0;
static const ThemePalette *g_th = &THEMES[0];
#define C_BG     (g_th->bg)
#define C_GLASS  (g_th->glass)
#define C_INK    (g_th->ink)
#define C_AMBER  (g_th->accent)
#define C_DIM    (g_th->dim)
#define C_BORDER (g_th->border)
#define C_CARD   (g_th->card)
#define C_BAR    (g_th->bar)
#define C_LINE   (g_th->line)
#define C_TEXT   (g_th->text)
#define C_OFF    (g_th->off)

static void saveTheme() {
    Preferences p;
    p.begin("g850", false);
    p.putUChar("theme", g_themeIdx);
    p.end();
}

static void applyTheme(int idx) {
    idx %= THEME_COUNT;
    if (idx < 0) idx += THEME_COUNT;
    g_themeIdx = (uint8_t)idx;
    g_th = &THEMES[g_themeIdx];
}

static void cycleTheme() {
    applyTheme((int)g_themeIdx + 1);
    saveTheme();
}

// ---------------- globals ----------------
static M5Canvas *g_canvas = nullptr;
static g850::Machine g_machine;
static bool g_hasMachine = false;
static uint8_t g_pxBuf[LCD_W * LCD_H];
static uint8_t g_testRom[0x4000]; // only used by serial 'b' benchmark when no real ROM is loaded
static const uint8_t *g_romPtr = nullptr;
static size_t g_romSize = 0;
static esp_partition_mmap_handle_t g_mmapHandle = 0;
static char g_romName[40] = "";

static bool g_sdOk = false;
static char g_sdRomName[32] = "";
static char g_sdRomPath[48] = "";

// menu
static bool g_menuOpen = false;
static int g_menuIndex = 0;   // 0..5 cards
static int g_menuDetail = -1; // -1 root, 0..5 detail
static char g_actionMsg[24] = "";

// speed / battery
static float g_speedEma = 0.0f;
static uint32_t g_lastRenderUs = 0;
static uint32_t g_lastStatusPrint = 0;

// SIO bridge (EXT header: G13 UART TX, G15 UART RX)
static bool g_sioLink = false;
static uint32_t g_sioBaud = 1200;
static uint8_t g_sioRing[512];
static uint16_t g_sioHead = 0, g_sioTail = 0;
static uint32_t g_sioNextTxUs = 0;
static uint32_t g_sioRxBytes = 0, g_sioTxBytes = 0;

// keyboard edge state
static bool g_prevMat[4][14] = {};
static bool g_prevComboMenu = false;
static bool g_prevViewCombo = false;
static bool g_prevThemeCombo = false;
static uint8_t g_viewMode = 0; // 0 = host UI (LCD 1:1), 1 = FULL 1:1 (default since fw0.13), 2 = fit-width (x1.667)

// buzzer (G850 BEEP pin -> M5.Speaker tone)
static bool g_soundOn = false;
static float g_soundFreq = 0;
static uint32_t g_soundLastMs = 0;
static uint8_t g_audLast = 0;
static uint32_t g_audEdges = 0, g_audSamples = 0;

static const char *MENU_CARDS[6] = {"1 FILES", "2 ROM", "3 SIO", "4 MON", "5 AUDIO", "6 SYS"};
static const char *MENU_TITLES[6] = {"FILES", "ROM", "SIO", "MON", "AUDIO", "SYSTEM"};

// ---------------- font / drawing helpers ----------------
static void drawChar(M5Canvas &g, char ch, int x, int y, uint16_t col, int scale) {
    uint8_t c = uint8_t(ch);
    if (c < 0x20 || c > 0x7E) c = '?';
    if (c >= 'a' && c <= 'z') c -= 0x20; // uppercase only 5x7 font (same as HTML preview)
    const uint8_t *cols = FONT5X7[c - 0x20];
    for (int r = 0; r < 7; r++) {
        int run = -1;
        for (int cx = 0; cx <= 5; cx++) {
            bool on = (cx < 5) && ((cols[cx] >> r) & 1);
            if (on && run < 0) run = cx;
            if (!on && run >= 0) {
                g.fillRect(x + run * scale, y + r * scale, (cx - run) * scale, scale, col);
                run = -1;
            }
        }
    }
}

static void drawText(M5Canvas &g, const char *s, int x, int y, uint16_t col, int scale = 1) {
    for (int i = 0; s[i]; i++) {
        if (s[i] != ' ') drawChar(g, s[i], x + i * 6 * scale, y, col, scale);
    }
}

static void drawSym(M5Canvas &g, const char *name, int x, int y, bool on, bool boxed) {
    if (boxed && on) {
        int len = (int)strlen(name);
        int bw = len * 6 + 1;
        g.fillRect(x - 1, y - 1, bw, 9, C_GLASS);
        drawText(g, name, x, y, C_BG, 1);
    } else {
        drawText(g, name, x, y, on ? C_GLASS : C_DIM, 1);
    }
}

static int batteryMv() {
    int mv = (int)M5.Power.getBatteryVoltage();
    if (mv < 0) mv = 0;
    if (mv > 5000) mv = 5000;
    return mv;
}

// ---------------- ROM storage (flash partition XIP + SD import) ----------------
static bool validRomSize(size_t sz) {
    // 16KB banks, up to 352KB (22 banks, PC-G850V/VS); g850rom partition is 384KB
    if (sz < 0x4000 || sz > 0x60000) return false;
    return (sz % 0x4000 == 0) || (sz % 0x4000 == 64);
}

static const esp_partition_t *romPartition() {
    return esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, "g850rom");
}

static const char *baseName(const char *path) {
    const char *p = strrchr(path, '/');
    return p ? p + 1 : path;
}

static bool flashRomFromSd(const char *path) {
    const esp_partition_t *part = romPartition();
    if (!part) return false;
    File f = SD.open(path, FILE_READ);
    if (!f) return false;
    size_t sz = f.size();
    if (!validRomSize(sz) || sz > part->size) { f.close(); return false; }
    Serial.printf("[ROM] flashing %s (%u bytes) to g850rom @0x%x\n", path, (unsigned)sz, (unsigned)part->address);
    if (esp_partition_erase_range(part, 0, part->size) != ESP_OK) { f.close(); return false; }
    uint8_t *buf = (uint8_t *)malloc(4096);
    if (!buf) { f.close(); return false; }
    size_t off = 0;
    bool ok = true;
    while (off < sz) {
        size_t want = sz - off;
        if (want > 4096) want = 4096;
        int n = f.read(buf, want);
        if (n <= 0) { ok = false; break; }
        if (esp_partition_write(part, off, buf, n) != ESP_OK) { ok = false; break; }
        off += (size_t)n;
    }
    free(buf);
    f.close();
    if (!ok || off != sz) return false;
    Preferences prefs;
    prefs.begin("g850", false);
    prefs.putUInt("romsz", (uint32_t)sz);
    prefs.putString("romname", baseName(path));
    prefs.end();
    return true;
}

static bool mapStoredRom() {
    Preferences prefs;
    prefs.begin("g850", true);
    uint32_t sz = prefs.getUInt("romsz", 0);
    String nm = prefs.getString("romname", "");
    prefs.end();
    if (!validRomSize(sz)) return false;
    const esp_partition_t *part = romPartition();
    if (!part || sz > part->size) return false;
    const void *ptr = nullptr;
    if (esp_partition_mmap(part, 0, part->size, ESP_PARTITION_MMAP_DATA, &ptr, &g_mmapHandle) != ESP_OK || !ptr) return false;
    g_romPtr = (const uint8_t *)ptr;
    g_romSize = sz;
    if (!g_machine.init_mapped(g850::Kind::G850, g_romPtr, g_romSize)) return false;
    g_machine.boot();
    strncpy(g_romName, nm.c_str(), sizeof(g_romName) - 1);
    g_romName[sizeof(g_romName) - 1] = 0;
    g_hasMachine = true;
    Serial.printf("[ROM] mapped %s size=%u banks=%d hash=%08X\n", g_romName, (unsigned)g_romSize, g_machine.rom_banks(), (unsigned)g_machine.rom_hash());
    return true;
}

static bool endsWithRom(const char *name) {
    size_t n = strlen(name);
    if (n < 4) return false;
    const char *e = name + n - 4;
    return (strcasecmp(e, ".rom") == 0);
}

static void scanSdRom() {
    g_sdRomName[0] = 0;
    g_sdRomPath[0] = 0;
    if (!g_sdOk) return;
    static const char *cands[] = {
        "/G850.ROM", "/g850.rom", "/PC-G850.ROM", "/PC-G850S.ROM", "/PC-G850V.ROM", "/PC-G850VS.ROM",
        "/G850/G850.ROM", "/G850/PC-G850.ROM", "/G850/PC-G850S.ROM", "/G850/PC-G850V.ROM", "/G850/PC-G850VS.ROM"};
    for (size_t i = 0; i < sizeof(cands) / sizeof(cands[0]); i++) {
        File f = SD.open(cands[i], FILE_READ);
        if (f) {
            size_t sz = f.size();
            f.close();
            if (validRomSize(sz)) {
                strncpy(g_sdRomPath, cands[i], sizeof(g_sdRomPath) - 1);
                strncpy(g_sdRomName, baseName(cands[i]), sizeof(g_sdRomName) - 1);
                return;
            }
        }
    }
    // fallback: scan root directory for *.rom
    File dir = SD.open("/");
    if (!dir) return;
    File ent;
    while ((ent = dir.openNextFile())) {
        if (!ent.isDirectory()) {
            const char *nm = ent.name();
            size_t sz = ent.size();
            if (endsWithRom(nm) && validRomSize(sz)) {
                snprintf(g_sdRomPath, sizeof(g_sdRomPath), "/%s", nm);
                snprintf(g_sdRomName, sizeof(g_sdRomName), "%s", nm);
                ent.close();
                dir.close();
                return;
            }
        }
        ent.close();
    }
    dir.close();
}

// ---------------- SIO bridge ----------------
static void sioSetLink(bool on) {
    if (on) {
        if (!g_hasMachine) { snprintf(g_actionMsg, sizeof(g_actionMsg), "NO ROM"); return; }
        Serial1.begin(g_sioBaud, SERIAL_8N1, 15, 13); // RX=G15 (EXT pin14), TX=G13 (EXT pin12)
        g_machine.sio().connect(true);
        g_sioHead = g_sioTail = 0;
        g_sioNextTxUs = 0;
        g_sioLink = true;
        Serial.printf("[SIO] link ON, UART1 %u 8N1, TX=G13 RX=G15\n", (unsigned)g_sioBaud);
    } else {
        if (g_hasMachine) g_machine.sio().connect(false);
        Serial1.end();
        g_sioHead = g_sioTail = 0;
        g_sioLink = false;
        Serial.println("[SIO] link OFF");
    }
}

static void sioPump() {
    if (!g_sioLink || !g_hasMachine) return;
    uint8_t buf[64];
    int n = g_machine.sio().receive(buf, sizeof(buf));
    for (int i = 0; i < n; i++) {
        uint16_t next = (uint16_t)((g_sioHead + 1) % sizeof(g_sioRing));
        if (next != g_sioTail) {
            g_sioRing[g_sioHead] = buf[i];
            g_sioHead = next;
            g_sioTxBytes++;
        }
    }
    // real G850 -> emulated G850
    while (Serial1.available() > 0) {
        if (g_machine.sio().input.size() >= 2048) break;
        int b = Serial1.read();
        if (b < 0) break;
        uint8_t v = (uint8_t)b;
        if (g_machine.sio().send(&v, 1) > 0) g_sioRxBytes++;
    }
    // emulated G850 -> real G850, paced at line speed + 150ms after LF
    uint32_t now = micros();
    if (g_sioHead != g_sioTail && (int32_t)(now - g_sioNextTxUs) >= 0) {
        uint8_t b = g_sioRing[g_sioTail];
        g_sioTail = (uint16_t)((g_sioTail + 1) % sizeof(g_sioRing));
        Serial1.write(b);
        uint32_t byteUs = (10UL * 1000000UL) / g_sioBaud;
        g_sioNextTxUs = now + byteUs + (b == '\n' ? 150000UL : 0UL);
    }
}

// ---------------- keyboard mapping ----------------
// base layer [y][x] -> Machine::GK_* (0 = none)
static const uint8_t KEY_BASE[4][14] = {
    {g850::Machine::GK_BREAK, g850::Machine::GK_1, g850::Machine::GK_2, g850::Machine::GK_3, g850::Machine::GK_4, g850::Machine::GK_5,
     g850::Machine::GK_6, g850::Machine::GK_7, g850::Machine::GK_8, g850::Machine::GK_9, g850::Machine::GK_0,
     g850::Machine::GK_MINUS, g850::Machine::GK_EQUAL, g850::Machine::GK_BACKSPACE},
    {g850::Machine::GK_TAB, g850::Machine::GK_Q, g850::Machine::GK_W, g850::Machine::GK_E, g850::Machine::GK_R,
     g850::Machine::GK_T, g850::Machine::GK_Y, g850::Machine::GK_U, g850::Machine::GK_I, g850::Machine::GK_O,
     g850::Machine::GK_P, g850::Machine::GK_LKAKKO, g850::Machine::GK_RKAKKO, 0},
    {0 /*Fn*/, g850::Machine::GK_SHIFT, g850::Machine::GK_A, g850::Machine::GK_S, g850::Machine::GK_D,
     g850::Machine::GK_F, g850::Machine::GK_G, g850::Machine::GK_H, g850::Machine::GK_J, g850::Machine::GK_K,
     g850::Machine::GK_L, g850::Machine::GK_SEMICOLON, 0, g850::Machine::GK_RETURN},
    {g850::Machine::GK_2NDF, g850::Machine::GK_CONST, g850::Machine::GK_MDF, g850::Machine::GK_Z, g850::Machine::GK_X,
     g850::Machine::GK_C, g850::Machine::GK_V, g850::Machine::GK_B, g850::Machine::GK_N, g850::Machine::GK_M,
     g850::Machine::GK_COMMA, g850::Machine::GK_PERIOD, g850::Machine::GK_SLASH, g850::Machine::GK_SPACE},
};

static int mapFnKey(uint8_t y, uint8_t x) {
    // Complete G850 key set reachable through the Fn layer.
    // Digits: scientific / math keys; Q..P: mode & system keys; arrows on the 4 arrow-printed keys.
    switch (y * 14 + x) {
        case 0 * 14 + 0:  return g850::Machine::GK_OFF;    // Fn+ESC = OFF (G850 power off key)
        case 0 * 14 + 1:  return g850::Machine::GK_SIN;    // Fn+1
        case 0 * 14 + 2:  return g850::Machine::GK_COS;    // Fn+2
        case 0 * 14 + 3:  return g850::Machine::GK_TAN;    // Fn+3
        case 0 * 14 + 4:  return g850::Machine::GK_LN;     // Fn+4
        case 0 * 14 + 5:  return g850::Machine::GK_LOG;    // Fn+5
        case 0 * 14 + 6:  return g850::Machine::GK_SQR;    // Fn+6
        case 0 * 14 + 7:  return g850::Machine::GK_SQU;    // Fn+7
        case 0 * 14 + 8:  return g850::Machine::GK_HAT;    // Fn+8
        case 0 * 14 + 9:  return g850::Machine::GK_FE;     // Fn+9
        case 0 * 14 + 10: return g850::Machine::GK_RCP;    // Fn+0
        case 0 * 14 + 11: return g850::Machine::GK_DEG;    // Fn+-
        case 0 * 14 + 12: return g850::Machine::GK_PLUS;   // Fn+=
        case 0 * 14 + 13: return g850::Machine::GK_INSERT; // Fn+Backspace
        case 1 * 14 + 1:  return g850::Machine::GK_BASIC;  // Fn+Q
        case 1 * 14 + 2:  return g850::Machine::GK_TEXT;   // Fn+W
        case 1 * 14 + 3:  return g850::Machine::GK_CLS;    // Fn+E
        case 1 * 14 + 4:  return g850::Machine::GK_2NDF;   // Fn+R
        case 1 * 14 + 5:  return g850::Machine::GK_ANS;    // Fn+T
        case 1 * 14 + 6:  return g850::Machine::GK_CONST;  // Fn+Y
        case 1 * 14 + 7:  return g850::Machine::GK_MDF;    // Fn+U
        case 1 * 14 + 8:  return g850::Machine::GK_CAPS;   // Fn+I
        case 1 * 14 + 9:  return g850::Machine::GK_KANA;   // Fn+O
        case 1 * 14 + 10: return g850::Machine::GK_PI;     // Fn+P
        case 1 * 14 + 11: return g850::Machine::GK_RCM;    // Fn+[
        case 1 * 14 + 12: return g850::Machine::GK_MPLUS;  // Fn+]
        case 1 * 14 + 13: return g850::Machine::GK_ASTER;  // Fn+\
        case 2 * 14 + 11: return g850::Machine::GK_UP;     // Fn+;
        case 2 * 14 + 12: return g850::Machine::GK_NPR;    // Fn+'
        case 3 * 14 + 10: return g850::Machine::GK_LEFT;   // Fn+,
        case 3 * 14 + 11: return g850::Machine::GK_DOWN;   // Fn+.
        case 3 * 14 + 12: return g850::Machine::GK_RIGHT;  // Fn+/
        default: return 0;
    }
}

// The GK_* actually sent when a physical cell went down (so release always matches press)
static uint8_t g_cellKey[4][14] = {};

static int mapG850Key(uint8_t y, uint8_t x, bool fn) {
    if (y > 3 || x > 13) return 0;
    if (y == 2 && x == 1) return g850::Machine::GK_SHIFT; // Shift always
    if (y == 2 && x == 0) return 0;                       // Fn itself
    if (fn) return mapFnKey(y, x);
    return KEY_BASE[y][x];
}

static void releaseInputLatch() {
    memset(g_cellKey, 0, sizeof(g_cellKey));
}

// ---------------- menu detail content ----------------
static void buildDetail(int idx, char lines[4][24]) {
    for (int i = 0; i < 4; i++) lines[i][0] = 0;
    if (idx == 0) { // FILES
        snprintf(lines[0], 24, "SD: %s", g_sdOk ? "OK" : "NONE");
        if (g_sdRomName[0]) snprintf(lines[1], 24, "%.18s", g_sdRomName);
        else snprintf(lines[1], 24, "NO .ROM FILE");
        snprintf(lines[2], 24, "%s", g_hasMachine ? "ROM READY" : "NO ROM");
        snprintf(lines[3], 24, "ENTER:LOAD ROM");
    } else if (idx == 1) { // ROM
        if (g_hasMachine) {
            snprintf(lines[0], 24, "PC-G850 %.16s", g_romName);
            snprintf(lines[1], 24, "SIZE %uKB", (unsigned)(g_romSize / 1024));
            snprintf(lines[2], 24, "BANKS %d XIP", g_machine.rom_banks());
            snprintf(lines[3], 24, "HASH %08X", (unsigned)g_machine.rom_hash());
        } else {
            snprintf(lines[0], 24, "NO ROM");
            snprintf(lines[1], 24, "FLASH PART EMPTY");
            snprintf(lines[2], 24, "PUT .ROM ON SD");
            snprintf(lines[3], 24, "FN+ENT:MENU");
        }
    } else if (idx == 2) { // SIO
        snprintf(lines[0], 24, "%s", g_sioLink ? "LINK ON 1200" : "LINK OFF");
        snprintf(lines[1], 24, "TX:G13 RX:G15");
        snprintf(lines[2], 24, "1200 8N1 NOFLOW");
        snprintf(lines[3], 24, "RX%lu TX%lu E%lu", (unsigned long)g_sioRxBytes, (unsigned long)g_sioTxBytes, (unsigned long)(g_hasMachine ? g_machine.sio().framing_errors : 0));
    } else if (idx == 3) { // MON
        if (g_hasMachine) {
            snprintf(lines[0], 24, "PC:%04X SP:%04X", (unsigned)g_machine.reg(8) & 0xFFFF, (unsigned)g_machine.reg(7) & 0xFFFF);
            snprintf(lines[1], 24, "AF:%04X HL:%04X", (unsigned)((g_machine.reg(0) << 8) | g_machine.reg(1)) & 0xFFFF, (unsigned)g_machine.reg(4) & 0xFFFF);
            snprintf(lines[2], 24, "BC:%04X DE:%04X", (unsigned)g_machine.reg(2) & 0xFFFF, (unsigned)g_machine.reg(3) & 0xFFFF);
            snprintf(lines[3], 24, "BANK:%02X CYC:%lu", (unsigned)g_machine.reg(18) & 0xFF, (unsigned long)(g_machine.cycles() >> 16));
        } else {
            snprintf(lines[0], 24, "NO ROM");
            snprintf(lines[1], 24, "MONITOR IDLE");
        }
    } else if (idx == 4) { // AUDIO / status
        int mv = batteryMv();
        snprintf(lines[0], 24, "SPEED %.2fX", g_speedEma);
        snprintf(lines[1], 24, "HEAP %uKB", (unsigned)(ESP.getFreeHeap() / 1024));
        snprintf(lines[2], 24, "BAT %d.%02dV", mv / 1000, (mv % 1000) / 10);
        snprintf(lines[3], 24, "BEEP: ON");
    } else { // SYS
        snprintf(lines[0], 24, "FW 0.16 ADV");
        snprintf(lines[1], 24, "ENTER:RESET EMU");
        snprintf(lines[2], 24, "SD:%s", g_sdOk ? (g_sdRomName[0] ? g_sdRomName : "NO ROM") : "NONE");
        snprintf(lines[3], 24, "%s", g_hasMachine ? "ROM READY" : "ROM MISSING");
    }
}

// ---------------- menu actions ----------------
static void closeMenu() {
    g_menuOpen = false;
    g_menuDetail = -1;
    g_actionMsg[0] = 0;
    if (g_hasMachine) g_machine.release_keys();
    releaseInputLatch();
}

static void openMenu() {
    if (g_hasMachine) g_machine.release_keys();
    releaseInputLatch();
    g_menuOpen = true;
    g_menuDetail = -1;
    g_actionMsg[0] = 0;
    if (g_soundOn) { M5.Speaker.stop(); g_soundOn = false; }
}

static void performDetailAction() {
    g_actionMsg[0] = 0;
    if (g_menuDetail == 0) { // FILES: load ROM from SD
        if (!g_sdOk) { snprintf(g_actionMsg, sizeof(g_actionMsg), "NO SD CARD"); return; }
        scanSdRom();
        if (!g_sdRomPath[0]) { snprintf(g_actionMsg, sizeof(g_actionMsg), "NO .ROM ON SD"); return; }
        snprintf(g_actionMsg, sizeof(g_actionMsg), "FLASHING...");
        // draw once so user sees status before the erase blocks
        g_canvas->fillSprite(C_BG);
        drawText(*g_canvas, "FLASHING ROM...", 40, 56, C_AMBER, 2);
        drawText(*g_canvas, g_sdRomName, 40, 80, C_GLASS, 2);
        g_canvas->pushSprite(0, 0);
        if (flashRomFromSd(g_sdRomPath)) {
            Serial.println("[ROM] flash OK, restarting");
            delay(200);
            ESP.restart();
        } else {
            snprintf(g_actionMsg, sizeof(g_actionMsg), "FLASH FAILED");
        }
    } else if (g_menuDetail == 2) { // SIO link toggle
        sioSetLink(!g_sioLink);
    } else if (g_menuDetail == 5) { // SYS: reset emulator
        if (g_hasMachine) {
            g_machine.release_keys();
            g_machine.boot();
            snprintf(g_actionMsg, sizeof(g_actionMsg), "EMU RESET");
        } else {
            snprintf(g_actionMsg, sizeof(g_actionMsg), "NO ROM");
        }
    }
}

// ---------------- rendering ----------------
static void saveViewMode() {
    Preferences p;
    p.begin("g850", false);
    p.putUChar("view", g_viewMode);
    p.end();
}

static void drawActiveSymbolsLine(M5Canvas &g, uint32_t sym, int y) {
    static const char *names[17] = {"RUN", "PRO", "TEXT", "CASL", "STAT", "2ndF", "CAPS", "KANA",
                                    "SML", "M", "DE", "G", "RAD", "CONST", "PRINT", "BUSY", "BATT"};
    char line[41];
    int n = 0;
    line[0] = 0;
    for (int i = 0; i < 17; i++) {
        if (!((sym >> i) & 1)) continue;
        int l = (int)strlen(names[i]);
        if (n + l + 1 > 39) break;
        memcpy(line + n, names[i], l);
        n += l;
        line[n++] = ' ';
        line[n] = 0;
    }
    if (n) drawText(g, line, 4, y, C_GLASS, 1);
}

static void drawLcdPixels1to1(M5Canvas &g, const uint8_t *px, int ox, int oy) {
    for (int y = 0; y < LCD_H; y++) {
        const uint8_t *row = px + y * LCD_W;
        int x = 0;
        while (x < LCD_W) {
            if (!row[x]) { x++; continue; }
            int s = x;
            while (x < LCD_W && row[x]) x++;
            g.fillRect(ox + s, oy + y, x - s, 1, C_INK);
        }
    }
}

// ---------------- HUD (top / bottom bands around the 1:1 G850 glass) ----------------
// "ERROR" glyphs of the G850 6x8 font (first 30 px of a text row). Used to detect the
// ROM's error state: on the real machine the prompt ignores every key (incl. Enter)
// until CLS is pressed — mapped to Fn+E on the Cardputer. Enter is used as a shortcut.
static const char *ERR_GLYPH[7] = {
    "##### ####  ####   ###  ####  ",
    "#     #   # #   # #   # #   # ",
    "#     #   # #   # #   # #   # ",
    "####  ####  ####  #   # ####  ",
    "#     # #   # #   #   # # #   ",
    "#     #  #  #  #  #   # #  #  ",
    "##### #   # #   #  ###  #   # ",
};

static bool bufHasError() {
    for (int line = 0; line < 6; line++) {
        int y0 = line * 8;
        bool ok = true;
        for (int r = 0; r < 7 && ok; r++) {
            for (int c = 0; c < 30; c++) {
                bool on = ERR_GLYPH[r][c] == '#';
                if ((g_pxBuf[(y0 + r) * LCD_W + c] != 0) != on) { ok = false; break; }
            }
        }
        if (ok) return true;
    }
    return false;
}

static bool screenHasError() {
    if (!g_hasMachine || g_menuOpen) return false;
    g_machine.pixels(g_pxBuf);
    return bufHasError();
}

static bool g_errScreen = false;

static void tapG850Key(int code) {
    if (!g_hasMachine || !code) return;
    g_machine.key(code, true);
    for (int i = 0; i < 80; i++) { g_machine.run(8000); delay(1); }
    g_machine.key(code, false);
    for (int i = 0; i < 60; i++) { g_machine.run(8000); delay(1); }
}

static void drawHudTop(M5Canvas &g, uint32_t sym) {
    // header
    drawText(g, "SHARP PC-G850V", 4, 1, C_TEXT);
    drawText(g, g_th->name, (SCR_W - (int)strlen(g_th->name) * 6) / 2, 1, C_DIM);
    drawText(g, "FW 0.16", SCR_W - 4 - 7 * 6, 1, C_DIM);

    // mode: slim amber accent bar + large phosphor word (matches the LCD glass)
    const char *mode = "G850";
    bool live = g_hasMachine && !g_machine.off();
    uint16_t fg = C_GLASS;
    if (!g_hasMachine) { mode = "NO ROM"; fg = C_DIM; }
    else if (!live) { mode = "OFF"; fg = C_DIM; }
    else {
        static const char *mn[4] = {"RUN", "PRO", "TEXT", "CASL"};
        for (int i = 0; i < 4; i++)
            if ((sym >> i) & 1) { mode = mn[i]; break; }
    }
    int ml = (int)strlen(mode);
    g.fillRect(4, 10, 3, 21, live ? C_AMBER : C_LINE);
    drawText(g, mode, 12, 10, fg, 3);

    int rx = 12 + ml * 18 + 10;
    if (rx < 76) rx = 76;
    drawText(g, "SPEED", rx, 8, C_DIM);
    char spd[16];
    if (live) {
        if (g_speedEma < 10.0f) snprintf(spd, sizeof spd, "%.2fX", g_speedEma);
        else if (g_speedEma < 100.0f) snprintf(spd, sizeof spd, "%.1fX", g_speedEma);
        else snprintf(spd, sizeof spd, "%.0fX", g_speedEma);
    } else snprintf(spd, sizeof spd, "--");
    drawText(g, spd, rx, 16, live ? C_GLASS : C_DIM, 2);

    // slim speed meter: 1 segment = 0.25X
    int barX = rx + 66, barW = SCR_W - 6 - barX;
    int segs = (barW + 2) / 9;
    if (segs > 12) segs = 12;
    int lit = live ? (int)(g_speedEma * 4.0f + 0.5f) : 0;
    if (lit < 1 && live && g_speedEma > 0.02f) lit = 1;
    if (lit > segs) lit = segs;
    for (int i = 0; i < segs; i++)
        g.fillRect(barX + i * 9, 20, 7, 6, i < lit ? C_AMBER : C_LINE);

    // battery: voltage + 5-cell gauge
    char bat[24];
    int mv = batteryMv();
    snprintf(bat, sizeof bat, "BAT %d.%02dV", mv / 1000, (mv % 1000) / 10);
    drawText(g, bat, rx, 30, C_TEXT);
    int cells = (mv - 3000) * 5 / 1200;
    if (cells < 0) cells = 0;
    if (cells > 5) cells = 5;
    for (int i = 0; i < 5; i++)
        g.fillRect(SCR_W - 4 - 5 * 7 + i * 7, 30, 5, 7, i < cells ? C_AMBER : C_LINE);
}

static void drawHudBottom(M5Canvas &g, uint32_t sym) {
    static const char *names[17] = {"RUN", "PRO", "TEXT", "CASL", "STAT", "2ndF", "CAPS", "KANA",
                                    "SML", "M", "DE", "G", "RAD", "CONST", "PRINT", "BUSY", "BATT"};
    // separator with amber end ticks
    g.fillRect(0, 92, SCR_W, 1, C_LINE);
    g.fillRect(0, 92, 12, 1, C_AMBER);
    g.fillRect(SCR_W - 12, 92, 12, 1, C_AMBER);

    // G850 LCD symbols: active = bright phosphor + amber underline, inactive = dim (no boxes)
    static const int a0[2] = {0, 8}, a1[2] = {8, 17};
    static const int ty[2] = {96, 107};
    for (int r = 0; r < 2; r++) {
        int n = a1[r] - a0[r];
        int total = 0;
        for (int i = a0[r]; i < a1[r]; i++) total += (int)strlen(names[i]) * 6 - 1;
        int gap = (n > 1) ? (SCR_W - 8 - total) / (n - 1) : 0;
        if (gap < 4) gap = 4;
        int x = 4;
        for (int i = a0[r]; i < a1[r]; i++) {
            int w = (int)strlen(names[i]) * 6 - 1;
            bool on = (sym >> i) & 1;
            drawText(g, names[i], x, ty[r], on ? C_GLASS : C_DIM);
            if (on) g.fillRect(x, ty[r] + 8, w, 2, C_AMBER);
            x += w + gap;
        }
    }

    if (g_errScreen) {
        if ((millis() / 400) & 1) {
            const char *eh = "ERROR  >  PRESS ENTER TO CLEAR";
            drawText(g, eh, (SCR_W - (int)strlen(eh) * 6) / 2, 119, C_AMBER);
        }
    } else {
        drawText(g, "HOLD ESC: MENU", 4, 119, C_DIM);
        const char *vh = "FN+SPACE: VIEW";
        drawText(g, vh, SCR_W - 4 - (int)strlen(vh) * 6, 119, C_DIM);
    }

    // bottom status line: ROM + SIO
    char rl[48];
    if (g_hasMachine) snprintf(rl, sizeof rl, "ROM %.20s", g_romName[0] ? g_romName : "G850");
    else snprintf(rl, sizeof rl, "ROM NONE - PUT G850.ROM ON SD");
    drawText(g, rl, 4, 127, C_DIM);
    const char *sl = g_sioLink ? "SIO ON" : "SIO OFF";
    drawText(g, sl, SCR_W - 4 - (int)strlen(sl) * 6, 127, g_sioLink ? C_AMBER : C_DIM);
}

static void renderMain() {
    M5Canvas &g = *g_canvas;
    g.fillSprite(C_BG);

    uint32_t sym = 0;
    if (g_hasMachine) {
        g_machine.pixels(g_pxBuf);
        sym = g_machine.symbols();
    }
    g_errScreen = g_hasMachine && bufHasError();

    if (g_viewMode == 2) {
        // FIT: 144x48 -> 240x80 nearest-neighbour (x1.667, square pixels), fills screen width
        static constexpr int FY = (SCR_H - 80) / 2; // 27
        g.fillRect(0, FY, SCR_W, 80, C_GLASS);
        if (g_hasMachine) {
            const uint8_t *px = g_pxBuf;
            for (int dy = 0; dy < 80; dy++) {
                int sy = (dy * LCD_H) / 80;
                const uint8_t *row = px + sy * LCD_W;
                int x = 0;
                while (x < LCD_W) {
                    if (!row[x]) { x++; continue; }
                    int s = x;
                    while (x < LCD_W && row[x]) x++;
                    int ds = (s * 5 + 2) / 3;   // ceil(s * 240 / 144)
                    int de = (x * 5 + 2) / 3;
                    g.fillRect(ds, FY + dy, de - ds, 1, C_INK);
                }
            }
        } else {
            drawText(g, "NO G850 ROM", 60, 57, C_INK, 2);
        }
        drawActiveSymbolsLine(g, sym, 118);
        return;
    }

    if (g_viewMode == 1) {
        // FULL 1:1 (default): the G850 glass stays exactly 144x48 at (48,43); the black
        // bands above/below become a HUD showing live G850 status.
        // (144x2 = 288 > 240, so a strict 1:1 image can never fill the 240-wide panel.)
        drawHudTop(g, sym);
        drawHudBottom(g, sym);
        bool poweredOff = g_hasMachine && g_machine.off();
        g.fillRect(LCD_X - 1, LCD_Y - 1, LCD_W + 2, LCD_H + 2, C_BORDER);
        g.fillRect(LCD_X, LCD_Y, LCD_W, LCD_H, poweredOff ? C_OFF : C_GLASS);
        if (g_hasMachine) {
            drawLcdPixels1to1(g, g_pxBuf, LCD_X, LCD_Y);
        } else {
            drawText(g, "NO G850 ROM", LCD_X + 6, LCD_Y + 8, C_INK, 2);
        }
        return;
    }

    // default: host UI with 1:1 LCD at (48,43)
    int mv = batteryMv();
    char tmp[32];
    drawText(g, "PC-G850", 3, 6, C_DIM);
    drawText(g, "1:1", 3, 18, C_DIM);
    drawText(g, "144X48", 3, 27, C_DIM);
    drawText(g, "SPD", 3, 46, C_DIM);
    snprintf(tmp, sizeof(tmp), "%.2fX", g_speedEma);
    drawText(g, tmp, 3, 55, C_DIM);
    drawText(g, "BAT", 3, 74, C_DIM);
    snprintf(tmp, sizeof(tmp), "%d.%02dV", mv / 1000, (mv % 1000) / 10);
    drawText(g, tmp, 3, 83, C_DIM);
    drawText(g, "FN+SPC:VIEW", 50, 120, C_DIM);
    drawText(g, "FN+ENT:MENU", 130, 120, C_DIM);

    // 1:1 G850 LCD glass at (48,43), 144x48
    g.fillRect(LCD_X, LCD_Y, LCD_W, LCD_H, C_GLASS);
    if (g_hasMachine) {
        drawLcdPixels1to1(g, g_pxBuf, LCD_X, LCD_Y);
    } else {
        drawText(g, "NO G850 ROM", LCD_X + 6, LCD_Y + 8, C_INK, 2);
        drawText(g, "PUT G850.ROM ON SD", LCD_X + 8, LCD_Y + 26, C_INK, 1);
        drawText(g, "FN+ENTER: MENU", LCD_X + 20, LCD_Y + 36, C_INK, 1);
    }

    // 15 side symbols at x=195, y=5+8k
    static const struct { uint8_t idx; const char *name; bool boxed; } side[15] = {
        {0, "RUN", false}, {1, "PRO", false}, {2, "TEXT", false}, {3, "CASL", false},
        {4, "STAT", false}, {5, "2ndF", false}, {6, "CAPS", false}, {7, "KANA", false},
        {8, "SML", false}, {9, "M", true}, {10, "DE", false}, {11, "G", false},
        {12, "RAD", false}, {13, "CONST", false}, {14, "PRINT", false}};
    for (int k = 0; k < 15; k++) {
        drawSym(g, side[k].name, 195, 5 + 8 * k, (sym >> side[k].idx) & 1, side[k].boxed);
    }
    drawSym(g, "BUSY", 50, 96, (sym >> 15) & 1, false);
    drawSym(g, "BATT", 50, 106, (sym >> 16) & 1, true);

    // host modifier indicators (raw matrix state)
    bool fnDown = g_prevMat[2][0];
    bool shiftDown = g_prevMat[2][1];
    if (fnDown) drawText(g, "FN", 3, 116, C_AMBER);
    if (shiftDown) drawText(g, "SHIFT", 3, 104, C_AMBER);
}

static void renderMenu() {
    M5Canvas &g = *g_canvas;
    g.fillSprite(C_BG);

    if (g_menuDetail < 0) {
        // root: 2x3 cards
        drawText(g, "G850 MENU", 8, 3, C_AMBER, 2);
        int mv = batteryMv();
        char tmp[24];
        snprintf(tmp, sizeof(tmp), "BAT %d.%02dV", mv / 1000, (mv % 1000) / 10);
        drawText(g, tmp, 164, 8, C_DIM);
        g.fillRect(0, 20, SCR_W, 1, C_AMBER);
        static const int xs[2] = {6, 122};
        static const int ys[3] = {27, 57, 87};
        for (int i = 0; i < 6; i++) {
            int x = xs[i % 2], y = ys[i / 2];
            bool sel = (i == g_menuIndex);
            if (sel) {
                g.fillRect(x, y, 112, 24, C_AMBER);
                drawText(g, MENU_CARDS[i], x + 7, y + 5, C_BG, 2);
            } else {
                g.fillRect(x, y, 112, 24, C_BORDER);
                g.fillRect(x + 1, y + 1, 110, 22, C_CARD);
                drawText(g, MENU_CARDS[i], x + 7, y + 5, C_GLASS, 2);
            }
        }
        g.fillRect(0, 117, SCR_W, 18, C_BAR);
        g.fillRect(0, 117, SCR_W, 1, C_LINE);
        drawText(g, "FN+;,./:MOVE ENT:OK ESC:EXIT T:THEME", 4, 123, C_DIM);
    } else {
        // detail page
        drawText(g, "<", 8, 8, C_AMBER);
        drawText(g, MENU_TITLES[g_menuDetail], 22, 3, C_AMBER, 2);
        g.fillRect(0, 20, SCR_W, 1, C_AMBER);
        char lines[4][24];
        buildDetail(g_menuDetail, lines);
        if (g_actionMsg[0] && (g_menuDetail == 0 || g_menuDetail == 2 || g_menuDetail == 5)) {
            snprintf(lines[3], 24, "%.18s", g_actionMsg);
        }
        for (int i = 0; i < 4; i++) {
            drawText(g, lines[i], 10, 28 + i * 18, i == 0 ? C_GLASS : C_TEXT, 2);
        }
        g.fillRect(0, 117, SCR_W, 18, C_BAR);
        g.fillRect(0, 117, SCR_W, 1, C_LINE);
        drawText(g, "ESC: BACK   ENTER: OK", 4, 123, C_DIM);
    }
}

static void render() {
    if (!g_canvas) return;
    if (g_menuOpen) renderMenu();
    else renderMain();
    g_canvas->pushSprite(0, 0);
}

// ---------------- input handling ----------------
static void readKeyMatrix(bool cur[4][14]) {
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 14; x++) cur[y][x] = false;
    auto &list = M5Cardputer.Keyboard.keyList();
    for (auto &p : list) {
        if (p.x >= 0 && p.x < 14 && p.y >= 0 && p.y < 4) cur[p.y][p.x] = true;
    }
}

static bool pressedEdge(bool cur[4][14], int y, int x) {
    return cur[y][x] && !g_prevMat[y][x];
}

static uint32_t g_escDownMs = 0;
static bool g_escLpFired = false;

static void handleInput() {
    bool cur[4][14];
    readKeyMatrix(cur);

    // ESC (0,0) held >= 900 ms: toggle the host menu from ANY state (escape hatch if the
    // G850 ROM is busy/ignoring keys). Short press keeps its G850 meaning (BRK/ON).
    bool escDown = cur[0][0];
    if (escDown && !g_prevMat[0][0]) { g_escDownMs = millis(); g_escLpFired = false; }
    if (escDown && !g_escLpFired && (uint32_t)(millis() - g_escDownMs) >= 900) {
        g_escLpFired = true;
        if (g_menuOpen) closeMenu(); else openMenu();
        memcpy(g_prevMat, cur, sizeof(cur));
        render();
        return;
    }
    if (!escDown) g_escLpFired = false;

    bool fn = cur[2][0];
    bool comboMenu = fn && cur[2][13];
    bool comboOpenEdge = comboMenu && !g_prevComboMenu;
    g_prevComboMenu = comboMenu;

    // Fn+Space: cycle display mode 1 (FULL 1:1, default) -> 0 (host UI) -> 2 (FIT width)
    bool viewCombo = fn && cur[3][13];
    bool viewEdge = viewCombo && !g_prevViewCombo;
    g_prevViewCombo = viewCombo;
    if (viewEdge) {
        g_viewMode = (g_viewMode == 1) ? 0 : (g_viewMode == 0 ? 2 : 1);
        saveViewMode();
        if (!g_menuOpen) render();
    }

    // Fn+Shift(Aa): cycle the colour theme (PHOSPHOR / AMBER / ICE / VIOLET / CRIMSON / MONO)
    bool themeEdge = fn && pressedEdge(cur, 2, 1);
    if (themeEdge) {
        cycleTheme();
        if (g_menuOpen) render();
    }

    if (!g_menuOpen) {
        if (g_hasMachine) {
            if (comboOpenEdge) {
                openMenu();
                memcpy(g_prevMat, cur, sizeof(cur));
                return;
            }
            for (int y = 0; y < 4; y++) {
                for (int x = 0; x < 14; x++) {
                    if (cur[y][x] == g_prevMat[y][x]) continue;
                    if (fn && y == 2 && x == 13) continue; // menu combo: do not feed Enter
                    if (fn && y == 3 && x == 13) continue; // view combo: do not feed Space
                    if (cur[y][x] && fn && y == 2 && x == 1) continue; // theme combo: do not feed Shift
                    if (cur[y][x]) {
                        if (y == 2 && x == 13 && !fn && screenHasError()) {
                            // The real G850 ignores every key on an ERROR line until CLS is pressed.
                            // Make Enter act as CLS so the prompt comes back instead of looking frozen.
                            g_cellKey[y][x] = 0;
                            tapG850Key(g850::Machine::GK_CLS);
                            continue;
                        }
                        int k = mapG850Key((uint8_t)y, (uint8_t)x, fn);
                        // remember the key actually sent, so release always matches the press
                        g_cellKey[y][x] = (uint8_t)k;
                        if (k) g_machine.key(k, true);
                    } else {
                        int k = g_cellKey[y][x];
                        g_cellKey[y][x] = 0;
                        if (k) g_machine.key(k, false);
                    }
                }
            }
        }
    } else {
        // menu navigation: the ADV key at (0,0) is labelled ESC -> plain press exits/backs
        bool escE   = pressedEdge(cur, 0, 0);
        bool enterE = pressedEdge(cur, 2, 13);
        bool upE    = pressedEdge(cur, 2, 11) && fn;
        bool downE  = pressedEdge(cur, 3, 11) && fn;
        bool leftE  = pressedEdge(cur, 3, 10) && fn;
        bool rightE = pressedEdge(cur, 3, 12) && fn;
        if (pressedEdge(cur, 1, 5)) { // T: cycle theme
            cycleTheme();
            render();
            memcpy(g_prevMat, cur, sizeof(cur));
            return;
        }

        if (g_menuDetail < 0) {
            if (escE) {
                closeMenu();
                memcpy(g_prevMat, cur, sizeof(cur));
                return;
            }
            if (enterE) {
                g_menuDetail = g_menuIndex;
                g_actionMsg[0] = 0;
            } else if (leftE) {
                if (g_menuIndex % 2 == 1) g_menuIndex -= 1;
            } else if (rightE) {
                if (g_menuIndex % 2 == 0) g_menuIndex += 1;
            } else if (upE) {
                int row = g_menuIndex / 2;
                row = (row + 2) % 3;
                g_menuIndex = row * 2 + (g_menuIndex % 2);
            } else if (downE) {
                int row = g_menuIndex / 2;
                row = (row + 1) % 3;
                g_menuIndex = row * 2 + (g_menuIndex % 2);
            }
        } else {
            if (escE) {
                g_menuDetail = -1;
                g_actionMsg[0] = 0;
            } else if (enterE) {
                performDetailAction();
            }
        }
    }

    memcpy(g_prevMat, cur, sizeof(cur));
}

// ---------------- buzzer ----------------
static void audioPump() {
    if (!g_hasMachine) return;
    uint8_t ab[64];
    int n = g_machine.audio(ab, sizeof(ab));
    for (int i = 0; i < n; i++) {
        if (ab[i] != g_audLast) { g_audEdges++; g_audLast = ab[i]; }
    }
    g_audSamples += (uint32_t)n;
    if (g_audSamples < 960) return; // 20 ms @ 48 kHz
    float freq = (float)g_audEdges * 24000.0f / (float)g_audSamples;
    uint32_t now = millis();
    if (freq >= 40.0f && freq <= 12000.0f) {
        if (!g_soundOn || fabsf(freq - g_soundFreq) > g_soundFreq * 0.06f) {
            M5.Speaker.tone(freq, 5000, -1, true);
            g_soundFreq = freq;
            g_soundOn = true;
        }
        g_soundLastMs = now;
    } else if (g_soundOn && (uint32_t)(now - g_soundLastMs) > 90) {
        M5.Speaker.stop();
        g_soundOn = false;
    }
    g_audEdges = 0;
    g_audSamples = 0;
}

// ---------------- serial bring-up / verification commands ----------------
// m = toggle host menu, d = cycle menu detail pages, s = 1-bit screen dump, b = dummy-ROM benchmark
static void dumpShot() {
    static const char hexd[] = "0123456789ABCDEF";
    Serial.print("SHOT ");
    for (int y = 0; y < SCR_H; y++) {
        uint8_t row[30] = {0};
        for (int x = 0; x < SCR_W; x++) {
            uint16_t c = g_canvas->readPixel(x, y);
            int r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;
            int bright = (r * 255 / 31) * 3 + (g * 255 / 63) * 6 + (b * 255 / 31);
            if (bright > 900) row[x >> 3] |= (0x80 >> (x & 7));
        }
        for (int i = 0; i < 30; i++) { Serial.write(hexd[row[i] >> 4]); Serial.write(hexd[row[i] & 15]); }
    }
    Serial.println();
}

// 4-bit palette dump of the 240x135 canvas (10 fixed UI colors) for a true-color preview.
static void dumpColorShot() {
    const uint16_t pal[11] = {g_th->bg, g_th->glass, g_th->ink, g_th->accent, g_th->dim,
                              g_th->border, g_th->card, g_th->bar, g_th->line, g_th->text, g_th->off};
    static const char hexd[] = "0123456789abcdef";
    Serial.print("SHOTC ");
    for (int y = 0; y < SCR_H; y++) {
        for (int x = 0; x < SCR_W; x += 2) {
            int i1 = 0, i2 = 0;
            uint16_t c1 = g_canvas->readPixel(x, y), c2 = g_canvas->readPixel(x + 1, y);
            for (int k = 0; k < 11; k++) { if (pal[k] == c1) i1 = k; if (pal[k] == c2) i2 = k; }
            Serial.write(hexd[i1]);
            Serial.write(hexd[i2]);
        }
    }
    Serial.println();
    Serial.println("ENDC");
}

static void runBench() {
    if (g_hasMachine) { Serial.println("[BENCH] real ROM loaded; skip (would overwrite machine state)"); return; }
    memset(g_testRom, 0, sizeof(g_testRom));
    const uint8_t code[] = {0x3E, 0x00, 0x3C, 0xC3, 0xAF, 0x93}; // LD A,0 ; LD A,(loop) INC A ; JP 0x93AF
    memcpy(g_testRom + 0x13AD, code, sizeof(code));
    if (!g_machine.init_mapped(g850::Kind::G850, g_testRom, sizeof(g_testRom))) { Serial.println("[BENCH] init_mapped failed"); return; }
    g_machine.boot();
    g_machine.run(100000); // warmup
    int64_t t0 = esp_timer_get_time();
    g_machine.run(1000000);
    int64_t dt = esp_timer_get_time() - t0;
    float ratio = dt > 0 ? 125000.0f / (float)dt : 0.0f; // 1M cycles @8MHz = 125 ms real time
    Serial.printf("[BENCH] cpu=%uMHz dummy ROM: 1M cycles in %lld us -> %.3f x realtime (tight ALU loop, upper bound)\n", (unsigned)getCpuFrequencyMhz(), (long long)dt, ratio);
    t0 = esp_timer_get_time();
    for (int i = 0; i < 100; i++) g_machine.pixels(g_pxBuf);
    dt = esp_timer_get_time() - t0;
    Serial.printf("[BENCH] pixels(): %lld us\n", (long long)(dt / 100));
    volatile uint32_t acc = 1;
    t0 = esp_timer_get_time();
    for (uint32_t i = 0; i < 1000000; i++) acc = acc * 1664525u + i;
    dt = esp_timer_get_time() - t0;
    Serial.printf("[BENCH] C loop 1M iters: %lld us (%.2f iter/us)\n", (long long)dt, dt > 0 ? 1000000.0 / (double)dt : 0.0);
    g_hasMachine = false;
}

// 'W' + uint32 LE length + raw ROM bytes -> /G850.ROM on microSD, then flash g850rom + restart
static void uploadRomToSd() {
    if (!g_sdOk) { Serial.println("[UP] no SD"); return; }
    uint8_t hdr[4];
    uint32_t got = 0, t0 = millis();
    while (got < 4) {
        while (Serial.available() && got < 4) hdr[got++] = (uint8_t)Serial.read();
        if (millis() - t0 > 5000) { Serial.println("[UP] header timeout"); return; }
        if (got < 4) delay(1);
    }
    uint32_t len = (uint32_t)hdr[0] | ((uint32_t)hdr[1] << 8) | ((uint32_t)hdr[2] << 16) | ((uint32_t)hdr[3] << 24);
    Serial.printf("[UP] start len=%lu\n", (unsigned long)len);
    if (!validRomSize(len)) { Serial.println("[UP] bad size"); return; }
    SD.remove("/G850.ROM");
    File f = SD.open("/G850.ROM", FILE_WRITE);
    if (!f) { Serial.println("[UP] open failed"); return; }
    Serial.println("[UP] ready");
    Serial.write(0x06); // READY ACK: host may start sending blocks
    static uint8_t buf[4096];
    uint32_t recvd = 0;
    bool ok = true;
    while (recvd < len) {
        uint32_t want = len - recvd;
        if (want > sizeof(buf)) want = sizeof(buf);
        uint32_t got = 0, idle = millis();
        while (got < want) {
            int av = Serial.available();
            if (av > 0) {
                if ((uint32_t)av > want - got) av = (int)(want - got);
                int r = Serial.readBytes(buf + got, av);
                if (r > 0) { got += (uint32_t)r; idle = millis(); }
            } else {
                if (millis() - idle > 3000) {
                    Serial.printf("[UP] timeout got=%lu want=%lu recvd=%lu\n", (unsigned long)got, (unsigned long)want, (unsigned long)recvd);
                    ok = false; break;
                }
                delay(1);
            }
        }
        if (!ok) break;
        size_t wr = f.write(buf, got);
        if (wr != (size_t)got) {
            Serial.printf("[UP] SD write err got=%lu wr=%lu free=%u\n", (unsigned long)got, (unsigned long)wr, (unsigned)SD.totalBytes());
            ok = false; break;
        }
        recvd += got;
        Serial.write(0x06); // per-block ACK for host flow control
        if ((recvd / 32768) != ((recvd - got) / 32768)) {
            Serial.printf("[UP] %lu/%lu\n", (unsigned long)recvd, (unsigned long)len);
        }
    }
    f.close();
    if (!ok || recvd != len) {
        Serial.printf("[UP] FAILED %lu/%lu\n", (unsigned long)recvd, (unsigned long)len);
        SD.remove("/G850.ROM");
        return;
    }
    Serial.printf("[UP] wrote %lu bytes to /G850.ROM\n", (unsigned long)recvd);
    scanSdRom();
    Serial.println("[UP] flashing g850rom partition...");
    if (flashRomFromSd("/G850.ROM")) {
        Serial.println("[UP] flash OK, restarting");
        delay(200);
        ESP.restart();
    } else {
        Serial.println("[UP] flash FAILED");
    }
}

static void serialCommands() {
    while (Serial.available() > 0) {
        int c = Serial.read();
        if (c == 'm') {
            if (g_menuOpen) closeMenu();
            else openMenu();
            render();
            Serial.printf("[CMD] menu=%d detail=%d\n", g_menuOpen ? 1 : 0, g_menuDetail);
        } else if (c == 'd') {
            if (g_menuOpen) {
                g_menuDetail = (g_menuDetail < 0) ? 0 : ((g_menuDetail + 1) % 6);
                g_actionMsg[0] = 0;
                render();
                Serial.printf("[CMD] detail=%d\n", g_menuDetail);
            }
        } else if (c == 's') {
            dumpShot();
        } else if (c == 'c') {
            dumpColorShot();
        } else if (c == 'k') { // debug: tap one G850 key code (next raw byte)
            uint32_t t0 = millis();
            while (!Serial.available() && millis() - t0 < 1500) delay(1);
            if (Serial.available()) {
                int code = Serial.read();
                if (g_hasMachine && !g_menuOpen && code > 0 && code < g850::Machine::GK_COUNT) {
                    if (code == g850::Machine::GK_RETURN && screenHasError()) tapG850Key(g850::Machine::GK_CLS);
                    else tapG850Key(code);
                    render();
                }
                Serial.printf("[CMD] key=%d\n", code);
            }
        } else if (c == 'b') {
            runBench();
        } else if (c == 'W') {
            uploadRomToSd();
        } else if (c == 'v') { // debug: cycle display mode 1 -> 0 -> 2
            g_viewMode = (g_viewMode == 1) ? 0 : (g_viewMode == 0 ? 2 : 1);
            saveViewMode();
            if (!g_menuOpen) render();
            Serial.printf("[CMD] view=%d\n", (int)g_viewMode);
        } else if (c == 't') { // debug: cycle colour theme
            cycleTheme();
            render();
            Serial.printf("[CMD] theme=%d %s\n", (int)g_themeIdx, g_th->name);
        } else if (c == 'e') { // debug: same path as ESC key in menu
            if (g_menuOpen) {
                if (g_menuDetail >= 0) g_menuDetail = -1;
                else closeMenu();
                render();
                Serial.printf("[CMD] esc -> menu=%d detail=%d\n", g_menuOpen ? 1 : 0, g_menuDetail);
            }
        }
    }
}

// ---------------- setup / loop ----------------
static void initSD() {
    SPI.begin(40, 39, 14, 12); // SCK, MISO, MOSI, CS (Cardputer-ADV microSD)
    g_sdOk = SD.begin(12, SPI, 10000000);
    Serial.printf("[SD] %s\n", g_sdOk ? "mounted" : "not found");
    if (g_sdOk) scanSdRom();
}

void setup() {
    auto cfg = M5.config();
    M5Cardputer.begin(cfg, true);
    Serial.begin(115200);
    Serial.setRxBufferSize(8192); // HWCDC default RX queue is only 256 bytes (would drop upload bursts)
    delay(150);
    if (M5.Display.width() != SCR_W || M5.Display.height() != SCR_H) M5.Display.setRotation(1);
    Serial.printf("\n[BOOT] Cardputer-ADV G850 emu fw0.16 board=%d display=%dx%d heap=%u rst=%d\n",
                  (int)M5.getBoard(), (int)M5.Display.width(), (int)M5.Display.height(), (unsigned)ESP.getFreeHeap(),
                  (int)esp_reset_reason());
    {
        Preferences vp;
        vp.begin("g850", true);
        g_viewMode = vp.getUChar("view", 1);
        uint8_t vv = vp.getUChar("viewver", 0);
        applyTheme((int)vp.getUChar("theme", 0));
        vp.end();
        if (vv < 2) { // fw0.13: one-time migration -> default view = FULL 1:1
            g_viewMode = 1;
            Preferences wp;
            wp.begin("g850", false);
            wp.putUChar("view", g_viewMode);
            wp.putUChar("viewver", 2);
            wp.end();
        }
        if (g_viewMode > 2) g_viewMode = 1;
    }

    g_canvas = new M5Canvas(&M5.Display);
    g_canvas->setColorDepth(16);
    void *buf = g_canvas->createSprite(SCR_W, SCR_H);
    if (!buf) {
        Serial.printf("[ERR] sprite alloc failed, heap=%u\n", (unsigned)ESP.getFreeHeap());
        while (true) delay(1000);
    }
    Serial.printf("[UI] sprite %dx%d ok, heap=%u\n", SCR_W, SCR_H, (unsigned)ESP.getFreeHeap());

    // ROM: try flash partition first, then SD import (one-shot flash + reboot)
    bool mapped = mapStoredRom();
    initSD();
    if (!mapped && g_sdRomPath[0]) {
        g_canvas->fillSprite(C_BG);
        drawText(*g_canvas, "FLASHING ROM...", 40, 56, C_AMBER, 2);
        drawText(*g_canvas, g_sdRomName, 40, 80, C_GLASS, 2);
        g_canvas->pushSprite(0, 0);
        if (flashRomFromSd(g_sdRomPath)) {
            Serial.println("[ROM] flash OK, restarting");
            delay(200);
            ESP.restart();
        } else {
            Serial.println("[ROM] flash failed");
        }
    }

    if (!g_hasMachine) {
        Serial.printf("[ROM] not loaded (repo has no ROM; put PC-G850*.ROM on SD)\n");
    }
    g_lastRenderUs = micros();
    g_lastStatusPrint = millis();
    render();
}

void loop() {
    M5Cardputer.update();
    serialCommands();
    handleInput();

    if (!g_menuOpen && g_hasMachine) {
        static uint32_t lastEmuUs = 0;
        uint32_t now = micros();
        uint32_t elapsed = now - lastEmuUs;
        lastEmuUs = now;
        if (elapsed > 5000) elapsed = 5000;
        int cyc = int(elapsed * 8); // 8 MHz -> 8 cycles per microsecond
        if (cyc > 0) {
            int64_t t0 = esp_timer_get_time();
            g_machine.run((uint32_t)cyc);
            int64_t dt = esp_timer_get_time() - t0;
            if (dt > 0) {
                float ratio = (float)cyc / (8.0f * (float)dt);
                g_speedEma = g_speedEma * 0.85f + ratio * 0.15f;
            }
        }
        sioPump();
        audioPump();
    }
    if (g_menuOpen) {
        static uint32_t lastMenuUs = 0;
        lastMenuUs = micros();
        (void)lastMenuUs;
    }

    uint32_t now2 = micros();
    if (now2 - g_lastRenderUs >= 50000) {
        g_lastRenderUs = now2;
        render();
    }

    uint32_t ms = millis();
    if (ms - g_lastStatusPrint >= 2000) {
        g_lastStatusPrint = ms;
        Serial.printf("[STAT] heap=%u speed=%.2fX sio=%d rx=%lu tx=%lu menu=%d\n",
                      (unsigned)ESP.getFreeHeap(), g_speedEma, g_sioLink ? 1 : 0,
                      (unsigned long)g_sioRxBytes, (unsigned long)g_sioTxBytes, g_menuOpen ? 1 : 0);
    }
    delay(1);
}