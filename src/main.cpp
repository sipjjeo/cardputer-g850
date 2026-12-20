// PC-G850 emulator for M5Stack Cardputer-ADV (ESP32-S3FN8, 240x135 ST7789V2, 56-key TCA8418)
// Core: g850::Machine from litchi-gh/pc-g850_emulator_pockecom (src/native), patched for MCU:
//   - ROM stays in flash XIP (g850rom partition) -> init_mapped(), no 352KB RAM copy
//   - LCD duty/scan sampling buffers disabled (G850_MCU) -> saves ~41KB RAM and a lot of CPU
//   - audio ring reduced to 4096 bytes
//
// fw 0.17: host UI re-aligned with PockEmul Zero v0.8.0
//   - 240x135 layout: top bar 14px / LCD viewport 102px / legend bar 16px, 8px grid
//   - 6 screen themes + 3 plastic finishes (same values as Zero v0.8.0), 5x7 font at 1x only
//   - LCD stripes, grid debug overlay; 9-page ROOT menu: MACHINE THEME DISPLAY KEYMAP SPEED
//     AUDIO DEVICES SYSTEM ABOUT
// fw 0.18: LCD viewport scaling + high-quality dot rendering
//   - 3 scale modes: FIT 5:3 (240x80, full width) / FIT 3:2 (216x72) / 1X PIXEL (144x48, 1:1)
//   - fractional modes use area-coverage anti-aliased upscaling (smooth, even glyph strokes)
//   - NVS namespace "g850", cfgver 3 (v2 scale 1 "1:1 PX" migrates to mode 2)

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
#include <cstdarg>

#include "core/g850.h"
#include "font5x7.h"

// ---------------- screen / colors ----------------
static constexpr int SCR_W = 240;
static constexpr int SCR_H = 135;
static constexpr int LCD_W = 144;
static constexpr int LCD_H = 48;
static constexpr uint8_t CFGVER = 3;
static const char *FW_VER = "0.18";

static constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
    return uint16_t(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

// LovyanGFX 16-bit sprite stores swap565 (byte-swapped RGB565); a plain rgb()
// value must be swapped on the way in and back on the way out. Direct g_fb
// writes must use fbStore()/fbLoad() to match what fillSprite/fillRect produce.
static inline uint16_t fbStore(uint16_t c) { return (uint16_t)((c >> 8) | (c << 8)); }
static inline uint16_t fbLoad(uint16_t c) { return (uint16_t)((c >> 8) | (c << 8)); }

// ---------------- themes / plastics (values identical to PockEmul Zero v0.8.0) ----------------
struct Theme {
    const char *name;
    uint16_t accent, lcdBg, lcdFg, dim, chipBg, swatch;
};
static const Theme THEMES[6] = {
    {"PHOSPHOR", rgb(0x39, 0xFF, 0x14), rgb(0x0A, 0x1A, 0x0D), rgb(0x8B, 0xFF, 0x9A), rgb(0x3F, 0x7A, 0x4A), rgb(0x0F, 0x2A, 0x16), rgb(0x39, 0xFF, 0x14)},
    {"AMBER",    rgb(0xFF, 0xB0, 0x00), rgb(0x1A, 0x12, 0x06), rgb(0xFF, 0xC4, 0x4D), rgb(0x8A, 0x5F, 0x17), rgb(0x2A, 0x1C, 0x06), rgb(0xFF, 0xB0, 0x00)},
    {"ICE",      rgb(0x4D, 0xD7, 0xFF), rgb(0x06, 0x14, 0x1B), rgb(0x9F, 0xE9, 0xFF), rgb(0x2B, 0x6F, 0x85), rgb(0x06, 0x20, 0x2A), rgb(0x4D, 0xD7, 0xFF)},
    {"VIOLET",   rgb(0xB3, 0x88, 0xFF), rgb(0x12, 0x0A, 0x1F), rgb(0xD5, 0xB8, 0xFF), rgb(0x5F, 0x46, 0x91), rgb(0x1D, 0x12, 0x33), rgb(0xB3, 0x88, 0xFF)},
    {"CRIMSON",  rgb(0xFF, 0x4D, 0x6D), rgb(0x1C, 0x07, 0x0B), rgb(0xFF, 0x9A, 0xAE), rgb(0x8A, 0x34, 0x45), rgb(0x2C, 0x0C, 0x14), rgb(0xFF, 0x4D, 0x6D)},
    {"MONO",     rgb(0x9A, 0xA8, 0x8F), rgb(0xC7, 0xCB, 0xB8), rgb(0x1C, 0x24, 0x16), rgb(0x6B, 0x75, 0x65), rgb(0x22, 0x27, 0x1F), rgb(0xC7, 0xCB, 0xB8)},
};
static constexpr int THEME_COUNT = 6;

struct Plastic {
    const char *name;
    uint8_t base[3];
    uint16_t light, dark, ink, swatch;
    float amp;
};
static const Plastic PLASTICS[3] = {
    {"GRAPHITE", {52, 56, 63},    rgb(0x56, 0x5D, 0x68), rgb(0x22, 0x25, 0x2A), rgb(0xE8, 0xEE, 0xF4), rgb(0x34, 0x38, 0x3F), 7.0f},
    {"BEIGE",    {205, 196, 174}, rgb(0xE4, 0xDC, 0xC9), rgb(0x8C, 0x82, 0x70), rgb(0x2B, 0x27, 0x20), rgb(0xCD, 0xC4, 0xAE), 8.0f},
    {"SMOKE",    {26, 29, 33},    rgb(0x3A, 0x40, 0x48), rgb(0x0B, 0x0D, 0x10), rgb(0xDB, 0xE5, 0xEE), rgb(0x1A, 0x1D, 0x21), 4.0f},
};
static constexpr int PLASTIC_COUNT = 3;

static constexpr uint16_t UI_TEXT = rgb(0xCF, 0xD9, 0xE3);
static constexpr uint16_t UI_DIM = rgb(0x7E, 0x93, 0xA6);
static constexpr uint16_t DARK_TEXT = rgb(0x04, 0x07, 0x0A);
static constexpr uint16_t PANEL_BG = rgb(0x08, 0x0C, 0x10);
static constexpr uint16_t BTN_BG = rgb(0x13, 0x1C, 0x26);
static constexpr uint16_t DIALOG_BG = rgb(0x0B, 0x10, 0x16);
static constexpr uint16_t MS_OK = rgb(0x62, 0xE0, 0x8A);
static constexpr uint16_t MS_WARN = rgb(0xF2, 0xB5, 0x44);
static constexpr uint16_t MS_OFF = rgb(0x8A, 0x97, 0xA8);
static constexpr uint16_t FRAME_DARK = rgb(0x0A, 0x0C, 0x0E);
static constexpr uint16_t SIGNAL_DARK = rgb(0x0B, 0x0C, 0x0E);

// ---------------- globals ----------------
static M5Canvas *g_canvas = nullptr;
static uint16_t *g_fb = nullptr; // 240x135 RGB565, the M5Canvas sprite buffer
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

// settings (NVS namespace "g850", cfgver 3)
struct Settings {
    uint8_t theme;    // 0..5
    uint8_t plastic;  // 0..2
    uint8_t scale;    // 0 = FIT 5:3, 1 = FIT 3:2, 2 = 1X PIXEL
    uint8_t speed;    // 0..4
    uint8_t volume;   // 0..10
    bool stripes;
    bool grid;
    bool paused;
    bool muted;
    bool beep;
    uint16_t baud;
};
static Settings g_cfg = {0, 0, 0, 2, 6, false, false, false, false, true, 1200};

// menu / ui state
enum Page : uint8_t {
    PG_MAIN = 0, PG_ROOT, PG_MACH, PG_MDETAIL, PG_MCONFIRM, PG_MROM,
    PG_THEME, PG_DISPLAY, PG_KEYMAP, PG_SPEED, PG_AUDIO, PG_DEVICES, PG_SYSTEM, PG_ABOUT, PG_QUIT
};
static Page g_page = PG_MAIN;
static int g_sel = 0;
static int g_tab = 0;
static int g_quitSel = 1; // MCONFIRM: 0=OK 1=CANCEL ; QUIT: 0=NO 1=YES
static char g_toast[40] = "";
static uint32_t g_toastUntil = 0;
static int g_escProg = -1; // -1 hidden, 0..100 while ESC is held
static bool g_fnDown = false;
static bool g_errScreen = false;
static uint32_t g_sym = 0;

// speed / fps / battery
static float g_speedEma = 0.0f;
static uint32_t g_lastRenderUs = 0;
static uint32_t g_lastStatusPrint = 0;
static uint32_t g_fpsLastMs = 0;
static int g_fps = 0;
static int g_fpsFrames = 0;

// SIO bridge (EXT header: G13 UART TX, G15 UART RX)
static bool g_sioLink = false;
static uint8_t g_sioRing[512];
static uint16_t g_sioHead = 0, g_sioTail = 0;
static uint32_t g_sioNextTxUs = 0;
static uint32_t g_sioRxBytes = 0, g_sioTxBytes = 0;

// keyboard edge state
static bool g_prevMat[4][14] = {};
static bool g_prevComboMenu = false;
static bool g_prevViewCombo = false;
static bool g_prevThemeCombo = false;

// buzzer (G850 BEEP pin -> M5.Speaker tone)
static bool g_soundOn = false;
static float g_soundFreq = 0;
static uint32_t g_soundLastMs = 0;
static uint8_t g_audLast = 0;
static uint32_t g_audEdges = 0, g_audSamples = 0;

static const char *SPEED_LABELS[5] = {"1.00X  AUTHENTIC", "1.50X  FAST", "2.00X  RECOMMENDED", "3.00X  FAST+", "5.00X  TURBO"};
static const float SPEED_MULT[5] = {1.00f, 1.50f, 2.00f, 3.00f, 5.00f};
static const uint16_t BAUDS[4] = {1200, 2400, 4800, 9600};

static inline bool menuOpen() { return g_page != PG_MAIN; }
static inline const Theme &TH() { return THEMES[g_cfg.theme]; }

// ---------------- framebuffer primitives (direct RGB565) ----------------
static inline void fbPixel(int x, int y, uint16_t c) {
    if ((unsigned)x < (unsigned)SCR_W && (unsigned)y < (unsigned)SCR_H) g_fb[y * SCR_W + x] = fbStore(c);
}

static void fbFill(int x, int y, int w, int h, uint16_t c) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > SCR_W) w = SCR_W - x;
    if (y + h > SCR_H) h = SCR_H - y;
    if (w <= 0 || h <= 0) return;
    const uint16_t sc = fbStore(c);
    for (int yy = y; yy < y + h; yy++) {
        uint16_t *p = g_fb + yy * SCR_W + x;
        for (int i = 0; i < w; i++) p[i] = sc;
    }
}

static void fbFrame(int x, int y, int w, int h, uint16_t c) {
    fbFill(x, y, w, 1, c);
    fbFill(x, y + h - 1, w, 1, c);
    fbFill(x, y, 1, h, c);
    fbFill(x + w - 1, y, 1, h, c);
}

// alpha blend a flat RGB colour over a rect (a = 0..255)
static void fbBlend(int x, int y, int w, int h, uint8_t cr, uint8_t cg, uint8_t cb, uint8_t a) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > SCR_W) w = SCR_W - x;
    if (y + h > SCR_H) h = SCR_H - y;
    if (w <= 0 || h <= 0) return;
    const int ia = 255 - a;
    const int ra = cr * a, ga = cg * a, ba = cb * a;
    for (int yy = y; yy < y + h; yy++) {
        uint16_t *p = g_fb + yy * SCR_W + x;
        for (int xx = 0; xx < w; xx++) {
            uint16_t c = fbLoad(p[xx]);
            int r = (c >> 11) & 31; r = (r << 3) | (r >> 2);
            int g = (c >> 5) & 63;  g = (g << 2) | (g >> 4);
            int b = c & 31;         b = (b << 3) | (b >> 2);
            r = (r * ia + ra) / 255;
            g = (g * ia + ga) / 255;
            b = (b * ia + ba) / 255;
            p[xx] = fbStore(rgb((uint8_t)r, (uint8_t)g, (uint8_t)b));
        }
    }
}

// darken a rect by multiplying with keep/256 (used by LCD stripes)
static void fbDarken(int x, int y, int w, int h, int keep) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > SCR_W) w = SCR_W - x;
    if (y + h > SCR_H) h = SCR_H - y;
    if (w <= 0 || h <= 0) return;
    for (int yy = y; yy < y + h; yy++) {
        uint16_t *p = g_fb + yy * SCR_W + x;
        for (int xx = 0; xx < w; xx++) {
            uint16_t c = fbLoad(p[xx]);
            int r = (c >> 11) & 31; r = ((r << 3) | (r >> 2)) * keep >> 8;
            int g = (c >> 5) & 63;  g = ((g << 2) | (g >> 4)) * keep >> 8;
            int b = c & 31;         b = ((b << 3) | (b >> 2)) * keep >> 8;
            p[xx] = fbStore(rgb((uint8_t)r, (uint8_t)g, (uint8_t)b));
        }
    }
}

// ---------------- text (5x7 font, 1x only) ----------------
static int textW(const char *s) {
    int n = (int)strlen(s);
    return n ? n * 6 - 1 : 0;
}

static void drawGlyph(char ch, int x, int y, uint16_t col) {
    uint8_t c = (uint8_t)ch;
    if (c < 0x20 || c > 0x7E) c = '?';
    if (c >= 'a' && c <= 'z') c -= 0x20; // uppercase only 5x7 font
    const uint8_t *cols = FONT5X7[c - 0x20];
    for (int r = 0; r < 7; r++) {
        int run = -1;
        for (int cx = 0; cx <= 5; cx++) {
            bool on = (cx < 5) && ((cols[cx] >> r) & 1);
            if (on && run < 0) run = cx;
            if (!on && run >= 0) {
                fbFill(x + run, y + r, cx - run, 1, col);
                run = -1;
            }
        }
    }
}

static void drawText(const char *s, int x, int y, uint16_t col) {
    for (int i = 0; s[i]; i++) {
        if (s[i] != ' ') drawGlyph(s[i], x + i * 6, y, col);
    }
}

static void drawRight(const char *s, int rx, int y, uint16_t col) {
    drawText(s, rx - textW(s), y, col);
}

static void drawCentered(const char *s, int y, uint16_t col) {
    drawText(s, (SCR_W - textW(s)) / 2, y, col);
}

static void drawCenteredIn(const char *s, int x, int w, int y, uint16_t col) {
    drawText(s, x + (w - textW(s) + 1) / 2, y, col); // round half up like JS Math.round
}

// ---------------- battery / settings / audio ----------------
static int batteryMv() {
    int mv = (int)M5.Power.getBatteryVoltage();
    if (mv < 0) mv = 0;
    if (mv > 5000) mv = 5000;
    return mv;
}

static int batteryPct() {
    int mv = batteryMv();
    if (mv <= 0) return 0;
    int pct = (mv - 3000) * 100 / 1200;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    return pct;
}

static void saveSettings() {
    Preferences p;
    p.begin("g850", false);
    p.putUChar("cfgver", CFGVER);
    p.putUChar("theme", g_cfg.theme);
    p.putUChar("plastic", g_cfg.plastic);
    p.putUChar("scale", g_cfg.scale);
    p.putBool("stripes", g_cfg.stripes);
    p.putBool("grid", g_cfg.grid);
    p.putUChar("speed", g_cfg.speed);
    p.putBool("muted", g_cfg.muted);
    p.putUChar("volume", g_cfg.volume);
    p.putBool("beep", g_cfg.beep);
    p.putUShort("baud", g_cfg.baud);
    p.end();
}

static void loadSettings() {
    Preferences p;
    p.begin("g850", true);
    uint8_t ver = p.getUChar("cfgver", 0);
    g_cfg.theme = p.getUChar("theme", 0);
    g_cfg.plastic = p.getUChar("plastic", 0);
    if (ver >= 2) g_cfg.scale = p.getUChar("scale", 0);
    else g_cfg.scale = 0; // fw <= 0.16 stored "view" (0/1/2) -> migrate to FIT 5:3
    if (ver < 3) {
        // v2: 0 = FIT INT (1x), 1 = 1:1 PX (1x) -> v3: 2 = 1X PIXEL
        g_cfg.scale = (g_cfg.scale == 1) ? 2 : 0;
    }
    g_cfg.stripes = p.getBool("stripes", false);
    g_cfg.grid = p.getBool("grid", false);
    g_cfg.speed = p.getUChar("speed", 2);
    g_cfg.muted = p.getBool("muted", false);
    g_cfg.volume = p.getUChar("volume", 6);
    g_cfg.beep = p.getBool("beep", true);
    g_cfg.baud = p.getUShort("baud", 1200);
    p.end();
    if (g_cfg.theme >= THEME_COUNT) g_cfg.theme = 0;
    if (g_cfg.plastic >= PLASTIC_COUNT) g_cfg.plastic = 0;
    if (g_cfg.speed > 4) g_cfg.speed = 2;
    if (g_cfg.volume > 10) g_cfg.volume = 6;
    if (g_cfg.scale > 2) g_cfg.scale = 0;
    bool baudOk = false;
    for (int i = 0; i < 4; i++) if (BAUDS[i] == g_cfg.baud) baudOk = true;
    if (!baudOk) g_cfg.baud = 1200;
    if (ver < 2) {
        Preferences w;
        w.begin("g850", false);
        w.remove("view");
        w.remove("viewver");
        w.end();
    }
    saveSettings();
    Serial.printf("[CFG] cfgver=%u->%u theme=%u plastic=%u scale=%u stripes=%d grid=%d speed=%u vol=%u mute=%d beep=%d baud=%u\n",
                  (unsigned)ver, (unsigned)CFGVER, (unsigned)g_cfg.theme, (unsigned)g_cfg.plastic, (unsigned)g_cfg.scale,
                  g_cfg.stripes ? 1 : 0, g_cfg.grid ? 1 : 0, (unsigned)g_cfg.speed, (unsigned)g_cfg.volume,
                  g_cfg.muted ? 1 : 0, g_cfg.beep ? 1 : 0, (unsigned)g_cfg.baud);
}

static void stopSound() {
    if (g_soundOn) { M5.Speaker.stop(); g_soundOn = false; }
}

static void applyAudio() {
    uint8_t vol = g_cfg.muted ? 0 : (uint8_t)(g_cfg.volume * 255 / 10);
    M5.Speaker.setVolume(vol);
    if (g_cfg.muted || !g_cfg.beep) stopSound();
}

// ---------------- toast ----------------
static void toast(const char *msg) {
    strncpy(g_toast, msg, sizeof(g_toast) - 1);
    g_toast[sizeof(g_toast) - 1] = 0;
    g_toastUntil = millis() + 1200;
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
        if (!g_hasMachine) { toast("NO ROM"); return; }
        Serial1.begin(g_cfg.baud, SERIAL_8N1, 15, 13); // RX=G15 (EXT pin14), TX=G13 (EXT pin12)
        g_machine.sio().connect(true);
        g_sioHead = g_sioTail = 0;
        g_sioNextTxUs = 0;
        g_sioLink = true;
        Serial.printf("[SIO] link ON, UART1 %u 8N1, TX=G13 RX=G15\n", (unsigned)g_cfg.baud);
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
        uint32_t byteUs = (10UL * 1000000UL) / g_cfg.baud;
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

static void releaseMachineKeys() {
    if (g_hasMachine) g_machine.release_keys();
    releaseInputLatch();
}

static void tapG850Key(int code) {
    if (!g_hasMachine || !code) return;
    g_machine.key(code, true);
    for (int i = 0; i < 80; i++) { g_machine.run(8000); delay(1); }
    g_machine.key(code, false);
    for (int i = 0; i < 60; i++) { g_machine.run(8000); delay(1); }
}

// ---------------- machine catalogue (same 7 entries as Zero v0.8.0) ----------------
struct MachInfo {
    const char *brand, *name, *tag, *cpu, *lcd, *rom, *info, *d1, *d2;
    bool soon;
};
static const MachInfo MACHINES[7] = {
    {"SHARP", "PC-G850V", "G850V", "Z80", "144x48", "PC-G850V.ROM", "360448 B - 22 BANKS", "BASIC / C / CASL / Z80 ASM", "CE-126P + CE-152 READY", false},
    {"CANON", "X-07", "X-07", "Z80", "120x32", "X-07.ROM", "20480 B - 20 KB", "BASIC / ASSEMBLER / CALC", "Z80 + CT6834 LCD CTRL", true},
    {"SHARP", "PC-1600", "PC1600", "LH5803+Z80", "156x32", "PC-1600.ROM", "ROM SET: 6 x 16384 B", "DUAL CPU POCKET COMPUTER", "156x32 DOT LCD", true},
    {"SHARP", "PC-1500", "PC1500", "LH5801", "156x7", "SYS1500.ROM", "16384 B - 16 KB", "LH5801 1.3 MHZ / BASIC", "1 LINE 26 CHAR LCD", true},
    {"SHARP", "PC-E500", "PE500", "SC62015", "240x32", "PC-E500.ROM", "262144 B - 8 BANKS", "E500 / E500S / E550 SERIES", "240x32 DOT LCD", true},
    {"SHARP", "PC-1211", "PC1211", "TINY BASIC", "144x7", "CHAR-1211.ROM", "15340 B - 5x7 CHAR FONT", "TINY BASIC SIMULATOR", "24 CHAR 1 LINE LCD", true},
    {"CASIO", "PB-1000", "PB1000", "HD61700", "192x32", "ROM0.BIN", "ROM0 6KB + ROM1 32KB + CHR 2KB", "CASIO PB-1000 (NOT SHARP)", "HD61700 / HD44352 LCD", true},
};

enum MachState : uint8_t { M_ACTIVE, M_NOROM, M_SOON, M_READY };

static MachState machState(int i) {
    if (i < 0 || i > 6) i = 0;
    if (MACHINES[i].soon) return M_SOON;
    if (i == 0) return g_hasMachine ? M_ACTIVE : M_NOROM;
    return M_READY;
}

static const char *machStateLabel(MachState s) {
    switch (s) {
        case M_ACTIVE: return "* ACTIVE";
        case M_NOROM:  return "O NO ROM";
        case M_READY:  return "* READY";
        default:       return "- SOON";
    }
}

static uint16_t machStateColor(MachState s) {
    switch (s) {
        case M_ACTIVE: case M_READY: return MS_OK;
        case M_NOROM:  return MS_WARN;
        default:       return MS_OFF;
    }
}

// ---------------- menu data ----------------
static const char *ROOT_ITEMS[9] = {"MACHINE", "THEME", "DISPLAY", "KEYMAP", "SPEED", "AUDIO", "DEVICES", "SYSTEM", "ABOUT"};
static const char *ROOT_DETAIL[9][4] = {
    {"SELECT MACHINE", "ROM IMAGE ON SD", "SWITCH = COLD BOOT", "ENTER TO OPEN"},
    {"6 SCREEN THEMES", "3 PLASTIC FINISHES", "LIVE PREVIEW", "ENTER TO OPEN"},
    {"LCD SCALE", "FIT 5:3 / 3:2 / 1X", "LCD STRIPES ON/OFF", "GRID 8PX (DEBUG)"},
    {"BASE + FN LAYERS", "HOST KEY COMBOS", "L/R SWITCH TAB", "READ ONLY"},
    {"CPU PACING SPEED", "5 STEPS + PAUSE", "REAL SPEED IN TOP BAR", "L/R TO CHANGE"},
    {"MUTE / VOLUME", "BEEP SOUND", "I2S ES8311 OUT", "L/R TO CHANGE"},
    {"SIO LINK / BAUD", "CE-126P PRINTER", "CE-152 TAPE", "ENTER TO OPEN"},
    {"SOFT RESET (HOT)", "SAVE CONFIG", "REBOOT ESP32", "ENTER TO OPEN"},
    {"VERSION / ROM", "FPS / BAT / HEAP", "LICENSE / CREDITS", nullptr},
};

static const char *KEYMAP_TABS[3] = {"BASE", "FN", "HOST"};
static const char *KEYMAP_TEXT[3][7] = {
    {"A-Z 0-9 SPACE ENTER BKSP TAB", "ESC TAP = BREAK / ON", "SHIFT = GK_SHIFT (HOLD)",
     "2NDF CONST MDF = DEDICATED KEYS", "FN = SECOND LAYER (HOLD)", "HOLD ESC 700MS = MENU", "POWER OFF: FN+ESC"},
    {"FN+1..0 = SIN COS TAN LN LOG", "        SQR SQU HAT FE RCP", "FN+- DEG  FN+= PLUS  FN+' NPR",
     "FN+Q..P = BASIC TEXT CLS 2NDF ANS", "CONST MDF CAPS KANA PI  BKSP=INS", "FN+ESC OFF  [ ] \\ = RCM MPLUS ASTER",
     "FN+; , . / = ARROWS (MENU TOO)"},
    {"FN+ENTER = OPEN / CLOSE MENU", "FN+SPACE = CYCLE LCD SCALE", "FN+SHIFT = NEXT THEME",
     "ESC HOLD 700MS = MENU (ANY PAGE)", "ESC TAP = G850 BREAK / ON", "MENU: FN+; , . / = ARROWS",
     "MENU: ENTER OK  ESC BACK  L/R CHANGE"},
};

// ---------------- flashing splash ----------------
static void drawFlashingScreen() {
    fbFill(0, 0, SCR_W, SCR_H, PANEL_BG);
    drawCentered("FLASHING ROM...", 52, TH().accent);
    drawCentered(g_sdRomName, 70, UI_TEXT);
    g_canvas->pushSprite(0, 0);
}

// ---------------- machine control ----------------
static void coldBootEmulator() {
    if (!g_hasMachine || !g_romPtr) return;
    g_machine.release_keys();
    releaseInputLatch();
    if (g_machine.init_mapped(g850::Kind::G850, g_romPtr, g_romSize)) g_machine.boot();
    memset(g_pxBuf, 0, sizeof(g_pxBuf));
    g_speedEma = 0.0f;
}

static void hotResetEmulator() {
    if (!g_hasMachine) return;
    g_machine.release_keys();
    releaseInputLatch();
    g_machine.boot();
}

// ---------------- menu actions ----------------
static void render();

static void toggleMenu() {
    releaseMachineKeys();
    if (g_page == PG_MAIN) {
        stopSound();
        g_page = PG_ROOT;
        g_sel = 0;
        g_toast[0] = 0;
    } else {
        g_page = PG_MAIN;
        g_sel = 0;
    }
}

static void rescanRom() {
    if (!g_sdOk) { toast("NO SD CARD"); return; }
    scanSdRom();
    if (!g_sdRomPath[0]) { toast("NO .ROM FILE ON SD"); return; }
    Serial.printf("[ROM] rescan found %s -> flashing\n", g_sdRomPath);
    drawFlashingScreen();
    if (flashRomFromSd(g_sdRomPath)) {
        Serial.println("[ROM] flash OK, restarting");
        delay(200);
        ESP.restart();
    } else {
        toast("FLASH FAILED");
    }
}

static const char *SCALE_LABELS[3] = {"FIT 5:3", "FIT 3:2", "1X PIXEL"};

static void changeDisplay(int dir) {
    if (g_sel == 0) {
        int s = (int)g_cfg.scale + (dir >= 0 ? 1 : -1);
        g_cfg.scale = (uint8_t)((s % 3 + 3) % 3);
    }
    else if (g_sel == 1) g_cfg.stripes = !g_cfg.stripes;
    else g_cfg.grid = !g_cfg.grid;
    saveSettings();
}

static void changeAudio(int dir) {
    if (g_sel == 0) g_cfg.muted = !g_cfg.muted;
    else if (g_sel == 1) {
        int v = (int)g_cfg.volume + dir;
        if (v < 0) v = 0;
        if (v > 10) v = 10;
        g_cfg.volume = (uint8_t)v;
    } else g_cfg.beep = !g_cfg.beep;
    applyAudio();
    saveSettings();
}

static void changeDevice(int dir) {
    if (g_sel == 0) {
        if (g_sioLink) sioSetLink(false);
        else sioSetLink(true);
    } else if (g_sel == 1) {
        int idx = 0;
        for (int i = 0; i < 4; i++) if (BAUDS[i] == g_cfg.baud) idx = i;
        uint16_t nb = BAUDS[(idx + dir + 4) % 4];
        if (nb != g_cfg.baud) {
            g_cfg.baud = nb;
            if (g_sioLink) { sioSetLink(false); sioSetLink(true); }
            saveSettings();
        }
    } else {
        toast(g_sel == 2 ? "CE-126P: POCKEMUL CORE ONLY" : "CE-152: POCKEMUL CORE ONLY");
    }
}

// dir: 0 = up, 1 = down, 2 = left, 3 = right
static void moveSel(int dir) {
    bool up = (dir == 0 || dir == 2);
    switch (g_page) {
        case PG_ROOT: g_sel = (g_sel + (up ? 8 : 1)) % 9; break;
        case PG_MACH: g_sel = (g_sel + (up ? 6 : 1)) % 7; break;
        case PG_MDETAIL: if (dir == 0 || dir == 1) g_sel = (g_sel + (up ? 6 : 1)) % 7; break;
        case PG_MCONFIRM: case PG_QUIT:
            if (dir == 2 || dir == 3) g_quitSel ^= 1;
            break;
        case PG_THEME: {
            int n = g_sel + ((dir == 1 || dir == 3) ? 1 : -1);
            if (n < 0) n = 8;
            if (n > 8) n = 0;
            g_sel = n;
            if (n < THEME_COUNT) g_cfg.theme = (uint8_t)n;
            else g_cfg.plastic = (uint8_t)(n - THEME_COUNT);
            saveSettings();
        } break;
        case PG_DISPLAY:
            if (dir == 0 || dir == 1) g_sel = (g_sel + (up ? 2 : 1)) % 3;
            else changeDisplay(dir == 3 ? 1 : -1);
            break;
        case PG_KEYMAP: if (dir == 2 || dir == 3) g_tab = (g_tab + (dir == 3 ? 1 : 2)) % 3; break;
        case PG_SPEED:
            if (dir == 0 || dir == 1) g_sel = (g_sel + (up ? 5 : 1)) % 6;
            else if (g_sel < 5) { g_cfg.speed = (uint8_t)g_sel; saveSettings(); }
            else { g_cfg.paused = !g_cfg.paused; if (g_cfg.paused) stopSound(); }
            break;
        case PG_AUDIO:
            if (dir == 0 || dir == 1) g_sel = (g_sel + (up ? 2 : 1)) % 3;
            else changeAudio(dir == 3 ? 1 : -1);
            break;
        case PG_DEVICES:
            if (dir == 0 || dir == 1) g_sel = (g_sel + (up ? 3 : 1)) % 4;
            else changeDevice(dir == 3 ? 1 : -1);
            break;
        case PG_SYSTEM: g_sel = (g_sel + (up ? 3 : 1)) % 4; break;
        default: break;
    }
}

static void enterRootItem(int i) {
    g_tab = 0;
    switch (i) {
        case 0: g_page = PG_MACH; g_sel = 0; break;
        case 1: g_page = PG_THEME; g_sel = g_cfg.theme; break;
        case 2: g_page = PG_DISPLAY; g_sel = 0; break;
        case 3: g_page = PG_KEYMAP; g_sel = 0; break;
        case 4: g_page = PG_SPEED; g_sel = g_cfg.speed; break;
        case 5: g_page = PG_AUDIO; g_sel = 0; break;
        case 6: g_page = PG_DEVICES; g_sel = 0; break;
        case 7: g_page = PG_SYSTEM; g_sel = 0; break;
        default: g_page = PG_ABOUT; g_sel = 0; break;
    }
}

static void pageBack() {
    switch (g_page) {
        case PG_MAIN: break;
        case PG_ROOT: toggleMenu(); break;
        case PG_MDETAIL: case PG_MCONFIRM: case PG_MROM: g_page = PG_MACH; break;
        case PG_MACH: g_page = PG_ROOT; g_sel = 0; break;
        case PG_QUIT: g_page = PG_SYSTEM; g_sel = 3; break;
        default: {
            int r = 0;
            switch (g_page) {
                case PG_THEME: r = 1; break;
                case PG_DISPLAY: r = 2; break;
                case PG_KEYMAP: r = 3; break;
                case PG_SPEED: r = 4; break;
                case PG_AUDIO: r = 5; break;
                case PG_DEVICES: r = 6; break;
                case PG_SYSTEM: r = 7; break;
                case PG_ABOUT: r = 8; break;
                default: r = 0; break;
            }
            g_page = PG_ROOT;
            g_sel = r;
        } break;
    }
}

static void pageOk() {
    switch (g_page) {
        case PG_ROOT:
            if (g_sel >= 0 && g_sel < 9) enterRootItem(g_sel);
            break;
        case PG_MACH:
            if (g_sel >= 0 && g_sel < 7) g_page = PG_MDETAIL;
            break;
        case PG_MDETAIL: {
            MachState ms = machState(g_sel);
            if (ms == M_SOON) toast("PLANNED - NOT IN THIS BUILD");
            else if (ms == M_NOROM) g_page = PG_MROM;
            else { g_quitSel = 1; g_page = PG_MCONFIRM; } // default focus: CANCEL
        } break;
        case PG_MCONFIRM:
            if (g_quitSel == 0) {
                toggleMenu(); // back to main screen
                coldBootEmulator();
                toast("BOOT PC-G850V");
            } else g_page = PG_MDETAIL;
            break;
        case PG_THEME: break;
        case PG_DISPLAY: changeDisplay(1); break;
        case PG_KEYMAP: g_tab = (g_tab + 1) % 3; break;
        case PG_SPEED:
            if (g_sel < 5) { g_cfg.speed = (uint8_t)g_sel; saveSettings(); }
            else { g_cfg.paused = !g_cfg.paused; if (g_cfg.paused) stopSound(); }
            break;
        case PG_AUDIO: changeAudio(1); break;
        case PG_DEVICES:
            if (g_sel == 0 || g_sel == 1) changeDevice(1);
            else toast(g_sel == 2 ? "CE-126P: POCKEMUL CORE ONLY" : "CE-152: POCKEMUL CORE ONLY");
            break;
        case PG_SYSTEM:
            if (g_sel == 0) { hotResetEmulator(); toast(g_hasMachine ? "SOFT RESET OK" : "NO ROM"); }
            else if (g_sel == 1) { releaseMachineKeys(); toast("KEY LOCKS RELEASED"); }
            else if (g_sel == 2) { saveSettings(); toast("CONFIG SAVED"); }
            else { g_quitSel = 0; g_page = PG_QUIT; } // default focus: NO
            break;
        case PG_QUIT:
            if (g_quitSel == 0) { g_page = PG_SYSTEM; g_sel = 3; }
            else {
                Serial.println("[SYS] REBOOT DEVICE (menu)");
                toggleMenu();
                toast("REBOOTING...");
                render();
                delay(600);
                ESP.restart();
            }
            break;
        default: break;
    }
}

// ---------------- LCD error-screen detection ----------------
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
    if (!g_hasMachine || menuOpen()) return false;
    g_machine.pixels(g_pxBuf);
    return bufHasError();
}

// ---------------- rendering ----------------
// LCD viewport geometry per scale mode (144x48 dots):
//   0 FIT 5:3  -> 240x80  full width, maximum size readable on 240x135
//   1 FIT 3:2  -> 216x72  centered with the full bevel frame visible
//   2 1X PIXEL -> 144x48  true 1:1 dots (zero scaling)
struct LcdGeo { int lx, ly, lw, lh; };
static LcdGeo lcdGeo() {
    switch (g_cfg.scale) {
        case 1:  return {12, 30, 216, 72};
        case 2:  return {48, 42, 144, 48};
        default: return {0, 26, 240, 80};
    }
}

static void drawBackdrop() {
    const Plastic &P = PLASTICS[g_cfg.plastic];
    uint32_t s = 0x5EED1234u;
    const float amp = P.amp;
    const float k = 2.0f * amp / 255.0f;
    const float b0 = (float)P.base[0], b1 = (float)P.base[1], b2 = (float)P.base[2];
    for (int y = 0; y < SCR_H; y++) {
        uint16_t *row = g_fb + y * SCR_W;
        for (int x = 0; x < SCR_W; x++) {
            s = s * 1664525u + 1013904223u;
            float n = (float)(s >> 24) * k - amp + 0.5f;
            int r = (int)floorf(b0 + n);
            int g = (int)floorf(b1 + n);
            int b = (int)floorf(b2 + n);
            if (r < 0) r = 0; else if (r > 255) r = 255;
            if (g < 0) g = 0; else if (g > 255) g = 255;
            if (b < 0) b = 0; else if (b > 255) b = 255;
            row[x] = fbStore(rgb((uint8_t)r, (uint8_t)g, (uint8_t)b));
        }
    }
    fbFill(0, 0, SCR_W, 1, P.light);
    fbFill(0, SCR_H - 1, SCR_W, 1, P.dark);
    fbFill(0, 0, 1, SCR_H, P.light);
    fbFill(SCR_W - 1, 0, 1, SCR_H, P.dark);
    fbFill(0, 13, SCR_W, 1, P.dark);
    fbFill(0, 14, SCR_W, 1, P.light);
    fbFill(0, 117, SCR_W, 1, P.dark);
    fbFill(0, 118, SCR_W, 1, P.light);
}

static const char *chipText() {
    if (!g_hasMachine) return "BASIC";
    static const char *mn[4] = {"RUN", "PRO", "TEXT", "CASL"};
    for (int i = 0; i < 4; i++) if ((g_sym >> i) & 1) return mn[i];
    return "BASIC";
}

static const char *speedText(char *buf, size_t n) {
    if (g_cfg.paused) return "PAUSE";
    if (!g_hasMachine) return "--";
    float sp = g_speedEma;
    if (sp < 10.0f) snprintf(buf, n, "%.2fX", (double)sp);
    else if (sp < 100.0f) snprintf(buf, n, "%.1fX", (double)sp);
    else snprintf(buf, n, "%.0fX", (double)sp);
    return buf;
}

static void drawChrome() {
    const Theme &T = TH();
    const Plastic &P = PLASTICS[g_cfg.plastic];
    const char *tag = MACHINES[0].tag;
    fbFill(4, 4, 5, 5, SIGNAL_DARK);
    fbFill(5, 5, 3, 3, T.accent);
    drawText(tag, 12, 3, P.ink);
    int chipX = 12 + (int)strlen(tag) * 6 + 4;
    fbFill(chipX, 1, 35, 11, T.chipBg);
    fbFrame(chipX, 1, 35, 11, T.dim);
    drawText(chipText(), chipX + 3, 3, T.lcdFg);

    char bat[8];
    snprintf(bat, sizeof bat, "%d%%", batteryPct());
    int rx = 236 - textW(bat);
    drawText(bat, rx, 3, P.ink);
    char spb[12];
    drawRight(speedText(spb, sizeof spb), rx - 6, 3, P.ink);

    const char *label = nullptr;
    if (g_page != PG_MAIN) label = "MENU";
    else if (g_fnDown) label = "FN";
    if (label) {
        int ctw = textW(label) + 8;
        int ccx = (SCR_W - ctw + 1) / 2; // round half up like JS Math.round
        fbFill(ccx, 1, ctw, 11, T.accent);
        drawText(label, ccx + 4, 3, DARK_TEXT);
    }
}

// One axis of the dst->src coverage mapping. Each destination pixel covers the
// source interval [a, b) in 1/256ths of a source pixel; since every scale here is
// >= 1 the interval can touch at most two source pixels (s0, s0+1).
struct AxisSpan { uint8_t i0, i1; uint16_t w0, w1, sum; };

static void buildAxisMap(AxisSpan *m, int nDst, int nSrc) {
    for (int d = 0; d < nDst; d++) {
        int a = (d * nSrc * 256) / nDst;
        int b = ((d + 1) * nSrc * 256) / nDst;
        int s0 = a >> 8;
        int bound = (s0 + 1) << 8;
        int w0 = (b < bound ? b : bound) - a;
        int w1 = (b > bound) ? (b - bound) : 0;
        if (s0 + 1 >= nSrc) w1 = 0;
        m[d].i0 = (uint8_t)s0;
        m[d].i1 = (uint8_t)(s0 + 1 < nSrc ? s0 + 1 : s0);
        m[d].w0 = (uint16_t)w0;
        m[d].w1 = (uint16_t)w1;
        m[d].sum = (uint16_t)(w0 + w1);
    }
}

// Draw the 144x48 1-bit dot matrix into the lw x lh viewport.
//  * 1X PIXEL: exact per-dot mapping (runs per row).
//  * fractional: area-coverage resampling — each dst pixel is the covered area of
//    the source dots, blended between lcdBg and lcdFg. Keeps glyph strokes even and
//    gives smooth diagonal edges instead of the jagged 2-2-1 nearest pattern.
static void drawLcdDots(const LcdGeo &G, const Theme &T) {
    const int lx = G.lx, ly = G.ly, lw = G.lw, lh = G.lh;
    if (g_cfg.scale == 2) {
        for (int dy = 0; dy < LCD_H; dy++) {
            const uint8_t *row = g_pxBuf + dy * LCD_W;
            int x = 0;
            while (x < LCD_W) {
                if (!row[x]) { x++; continue; }
                int s0 = x;
                while (x < LCD_W && row[x]) x++;
                fbFill(lx + s0, ly + dy, x - s0, 1, T.lcdFg);
            }
        }
        return;
    }
    // coverage LUT: 0..255 -> color between lcdBg and lcdFg
    static uint16_t lut[256];
    const int br = ((T.lcdBg >> 11) & 31) * 255 / 31;
    const int bg = ((T.lcdBg >> 5) & 63) * 255 / 63;
    const int bb = (T.lcdBg & 31) * 255 / 31;
    const int fr = ((T.lcdFg >> 11) & 31) * 255 / 31;
    const int fg = ((T.lcdFg >> 5) & 63) * 255 / 63;
    const int fb = (T.lcdFg & 31) * 255 / 31;
    for (int i = 0; i < 256; i++) {
        int r = br + ((fr - br) * i) / 255;
        int g = bg + ((fg - bg) * i) / 255;
        int b = bb + ((fb - bb) * i) / 255;
        lut[i] = fbStore(rgb((uint8_t)r, (uint8_t)g, (uint8_t)b));
    }
    static AxisSpan xm[SCR_W], ym[SCR_H];
    buildAxisMap(xm, lw, LCD_W);
    buildAxisMap(ym, lh, LCD_H);
    for (int y = 0; y < lh; y++) {
        const AxisSpan &ys = ym[y];
        const uint8_t *r0 = g_pxBuf + ys.i0 * LCD_W;
        const uint8_t *r1 = g_pxBuf + ys.i1 * LCD_W;
        uint16_t *dst = g_fb + (ly + y) * SCR_W + lx;
        const uint32_t area = (uint32_t)ys.sum;
        for (int x = 0; x < lw; x++) {
            const AxisSpan &xs = xm[x];
            uint32_t top = (uint32_t)r0[xs.i0] * xs.w0 + (uint32_t)r0[xs.i1] * xs.w1;
            uint32_t bot = (uint32_t)r1[xs.i0] * xs.w0 + (uint32_t)r1[xs.i1] * xs.w1;
            uint32_t acc = top * ys.w0 + bot * ys.w1;   // units: 1/256^2 src px
            if (!acc) continue;                          // bg already filled
            uint32_t total = area * xs.sum;
            uint32_t cov = (acc * 255 + total / 2) / total;
            if (cov > 255) cov = 255;
            dst[x] = lut[cov];
        }
    }
}

static void drawLcd() {
    const Theme &T = TH();
    const Plastic &P = PLASTICS[g_cfg.plastic];
    const LcdGeo G = lcdGeo();
    const int lx = G.lx, ly = G.ly, lw = G.lw, lh = G.lh;
    // bevel (plastic light/dark) + dark inner frame, exactly like Zero (fbFill clips
    // the side bevels automatically when the viewport is full width)
    fbFill(lx - 4, ly - 4, lw + 8, 2, P.light);
    fbFill(lx - 4, ly - 4, 2, lh + 8, P.light);
    fbFill(lx - 4, ly + lh + 2, lw + 8, 2, P.dark);
    fbFill(lx + lw + 2, ly - 4, 2, lh + 8, P.dark);
    fbFill(lx - 2, ly - 2, lw + 4, 2, FRAME_DARK);
    fbFill(lx - 2, ly - 2, 2, lh + 4, FRAME_DARK);
    fbFill(lx - 2, ly + lh, lw + 4, 2, P.light);
    fbFill(lx + lw, ly - 2, 2, lh + 4, P.light);
    fbFill(lx, ly, lw, lh, T.lcdBg);
    if (!g_hasMachine) {
        drawCenteredIn("NO ROM: PC-G850V", lx, lw, ly + 7, T.lcdFg);
        drawCenteredIn("PUT ROM ON SD CARD", lx, lw, ly + 18, T.lcdFg);
        drawCenteredIn("FN+ENTER: MENU", lx, lw, ly + 29, T.lcdFg);
    } else {
        drawLcdDots(G, T);
    }
    if (g_cfg.stripes) {
        for (int y = ly; y < ly + lh; y += 2) fbDarken(lx, y, lw, 1, 225);
        for (int dx = 0; dx < LCD_W; dx++) {
            int a = (dx * lw) / LCD_W, b = ((dx + 1) * lw) / LCD_W;
            if (b > a) fbDarken(lx + a, ly, b - a, lh, 240);
        }
    }
}

static const char *legendFor(Page p) {
    switch (p) {
        case PG_MAIN: return g_errScreen ? "ERROR  PRESS ENTER TO CLEAR" : "FN+ENT MENU  FN+SPC SCALE  ESC BREAK";
        case PG_ROOT: return "UP/DN MOVE  L/R CHANGE  OK  ESC BACK";
        case PG_MACH: return "UP/DN MOVE  OK DETAILS  ESC BACK";
        case PG_MDETAIL: return machState(g_sel) == M_SOON ? "PLANNED - READ ONLY  ESC BACK" : "ENTER SWITCH  UP/DN  ESC BACK";
        case PG_MCONFIRM: case PG_QUIT: return "L/R CHOOSE  OK CONFIRM  ESC CANCEL";
        case PG_MROM: return "R RESCAN   ESC BACK";
        case PG_ABOUT: return "ESC BACK";
        case PG_KEYMAP: return "L/R SWITCH TAB  ESC BACK";
        default: return "UP/DN MOVE  L/R CHANGE  OK  ESC BACK";
    }
}

static void drawMenu() {
    const Theme &T = TH();

    if (g_page == PG_QUIT) {
        fbBlend(0, 15, SCR_W, 102, 5, 8, 11, 209);
        fbFill(28, 38, 184, 60, DIALOG_BG);
        fbFrame(28, 38, 184, 60, T.accent);
        drawText("REBOOT DEVICE?", 40, 48, T.accent);
        const int bx[2] = {40, 124}, bw = 76, by = 72, bh = 14;
        const char *lbl[2] = {"NO", "YES"};
        for (int i = 0; i < 2; i++) {
            bool on = (g_quitSel == i);
            fbFill(bx[i], by, bw, bh, on ? T.accent : BTN_BG);
            fbFrame(bx[i], by, bw, bh, on ? T.accent : T.dim);
            drawCenteredIn(lbl[i], bx[i], bw, by + 3, on ? DARK_TEXT : UI_TEXT);
        }
        return;
    }
    if (g_page == PG_MCONFIRM) {
        fbBlend(0, 15, SCR_W, 102, 5, 8, 11, 209);
        int mi = g_sel < 0 ? 0 : (g_sel > 6 ? 6 : g_sel);
        const MachInfo &m = MACHINES[mi];
        fbFill(22, 32, 196, 72, DIALOG_BG);
        fbFrame(22, 32, 196, 72, T.accent);
        bool active = (machState(mi) == M_ACTIVE);
        drawText(active ? "REBOOT MACHINE" : "SWITCH MACHINE", 32, 40, T.accent);
        drawText(m.name, 32, 51, UI_TEXT);
        char l[48];
        snprintf(l, sizeof l, "ROM: %s", m.rom);
        drawText(l, 32, 61, UI_DIM);
        drawText("RAM DATA WILL BE LOST.", 32, 71, UI_DIM);
        const int bx[2] = {32, 124}, bw = 84, by = 84, bh = 13;
        const char *lbl[2] = {"OK", "CANCEL"};
        for (int i = 0; i < 2; i++) {
            bool on = (g_quitSel == i);
            fbFill(bx[i], by, bw, bh, on ? T.accent : BTN_BG);
            fbFrame(bx[i], by, bw, bh, on ? T.accent : T.dim);
            drawCenteredIn(lbl[i], bx[i], bw, by + 3, on ? DARK_TEXT : UI_TEXT);
        }
        return;
    }

    // dim only what the panel does not cover (exactly the same visual as blending 0,15,240,102)
    fbBlend(0, 15, SCR_W, 1, 5, 8, 11, 209);
    fbBlend(0, 115, SCR_W, 2, 5, 8, 11, 209);
    fbBlend(0, 16, 4, 99, 5, 8, 11, 209);
    fbBlend(236, 16, 4, 99, 5, 8, 11, 209);
    fbFill(4, 16, 232, 99, PANEL_BG);
    fbFrame(4, 16, 232, 99, T.dim);

    char l[64];
    switch (g_page) {
        case PG_ROOT: {
            int sel = g_sel < 0 ? 0 : (g_sel > 8 ? 8 : g_sel);
            for (int i = 0; i < 9; i++) {
                int y = 20 + i * 10;
                bool s = (i == sel);
                if (s) fbFill(6, y - 2, 80, 11, T.accent);
                drawText(ROOT_ITEMS[i], 10, y, s ? DARK_TEXT : UI_TEXT);
            }
            fbFill(90, 20, 1, 92, T.dim);
            drawText(ROOT_ITEMS[sel], 96, 20, T.accent);
            for (int li = 0; li < 4; li++) {
                const char *s = ROOT_DETAIL[sel][li];
                if (!s) break;
                drawText(s, 96, 34 + li * 10, UI_TEXT);
            }
            return;
        }
        case PG_MACH: {
            int sel = g_sel < 0 ? 0 : (g_sel > 6 ? 6 : g_sel);
            drawText("MACHINE", 10, 20, T.accent);
            drawRight("1 PORTED", 230, 20, UI_DIM);
            fbFill(6, 29, 228, 1, T.dim);
            for (int i = 0; i < 7; i++) {
                const MachInfo &m = MACHINES[i];
                int y = 33 + i * 10;
                bool s = (i == sel);
                MachState ms = machState(i);
                if (s) fbFill(6, y - 2, 228, 11, T.accent);
                drawText(m.name, 10, y, s ? DARK_TEXT : UI_TEXT);
                drawText(m.cpu, 100, y, s ? DARK_TEXT : UI_DIM);
                drawRight(machStateLabel(ms), 230, y, s ? DARK_TEXT : machStateColor(ms));
            }
            return;
        }
        case PG_MDETAIL: {
            int i = g_sel < 0 ? 0 : (g_sel > 6 ? 6 : g_sel);
            const MachInfo &m = MACHINES[i];
            MachState ms = machState(i);
            drawText("MACHINE DETAIL", 10, 20, T.accent);
            drawRight(m.brand, 230, 20, UI_DIM);
            fbFill(6, 29, 228, 1, T.dim);
            drawText(m.name, 10, 33, UI_TEXT);
            drawRight(machStateLabel(ms), 230, 33, machStateColor(ms));
            snprintf(l, sizeof l, "CPU %s  LCD %s", m.cpu, m.lcd);
            drawText(l, 10, 44, UI_DIM);
            snprintf(l, sizeof l, "ROM %s", m.rom);
            drawText(l, 10, 54, UI_DIM);
            drawText(m.info, 10, 64, UI_DIM);
            drawText(m.d1, 10, 78, UI_TEXT);
            drawText(m.d2, 10, 88, UI_TEXT);
            if (ms == M_SOON) drawText("PLANNED - NOT IN THIS BUILD", 10, 102, MS_OFF);
            else if (ms == M_NOROM) drawText("IMG (NONE)", 10, 102, UI_DIM);
            else { snprintf(l, sizeof l, "IMG %s", m.rom); drawText(l, 10, 102, UI_DIM); }
            return;
        }
        case PG_MROM: {
            const MachInfo &m = MACHINES[0];
            snprintf(l, sizeof l, "%s - ROM NOT FOUND", m.name);
            drawText(l, 10, 20, T.accent);
            fbFill(6, 29, 228, 1, T.dim);
            snprintf(l, sizeof l, "CPU %s  LCD %s", m.cpu, m.lcd);
            drawText(l, 10, 33, UI_DIM);
            snprintf(l, sizeof l, "FILE %s", m.rom);
            drawText(l, 10, 44, UI_TEXT);
            snprintf(l, sizeof l, "SIZE %s", m.info);
            drawText(l, 10, 55, UI_TEXT);
            drawText("PUT FILE ON SD CARD:", 10, 70, UI_DIM);
            drawText(" /G850.ROM  (ROOT DIR)", 10, 81, UI_TEXT);
            drawText(" /PC-G850V.ROM  /G850/", 10, 92, UI_TEXT);
            drawText("R: RESCAN SD CARD", 10, 106, UI_DIM);
            return;
        }
        case PG_THEME: {
            int sel = g_sel < 0 ? 0 : (g_sel > 8 ? 8 : g_sel);
            drawText("THEME", 10, 20, T.accent);
            fbFill(6, 29, 228, 1, T.dim);
            drawText("SCREEN THEME", 10, 33, UI_DIM);
            for (int ti = 0; ti < THEME_COUNT; ti++) {
                int y = 44 + ti * 10;
                bool s = (sel == ti);
                if (s) fbFill(6, y - 2, 114, 11, T.accent);
                fbFill(10, y + 1, 6, 6, THEMES[ti].swatch);
                drawText(THEMES[ti].name, 20, y, s ? DARK_TEXT : UI_TEXT);
            }
            drawText("PLASTIC FINISH", 132, 33, UI_DIM);
            for (int pj = 0; pj < PLASTIC_COUNT; pj++) {
                int y = 44 + pj * 11;
                bool s = (sel == THEME_COUNT + pj);
                if (s) fbFill(126, y - 2, 108, 11, T.accent);
                fbFill(130, y + 1, 6, 6, PLASTICS[pj].swatch);
                drawText(PLASTICS[pj].name, 140, y, s ? DARK_TEXT : UI_TEXT);
            }
            return;
        }
        case PG_DISPLAY: {
            int sel = g_sel < 0 ? 0 : (g_sel > 2 ? 2 : g_sel);
            drawText("DISPLAY", 10, 20, T.accent);
            fbFill(6, 29, 228, 1, T.dim);
            const char *labels[3] = {"LCD SCALE", "LCD STRIPES", "GRID 8PX"};
            const char *vals[3] = {SCALE_LABELS[g_cfg.scale > 2 ? 0 : g_cfg.scale], g_cfg.stripes ? "ON" : "OFF", g_cfg.grid ? "ON" : "OFF"};
            for (int di = 0; di < 3; di++) {
                int y = 40 + di * 16;
                bool s = (sel == di);
                if (s) fbFill(6, y - 3, 228, 13, T.accent);
                drawText(labels[di], 10, y, s ? DARK_TEXT : UI_TEXT);
                drawRight(vals[di], 230, y, s ? DARK_TEXT : T.accent);
            }
            LcdGeo G = lcdGeo();
            // zoom shown as a fixed-point integer with one decimal (240/144 = 1.67 -> 1.7)
            int zmul = (G.lw * 10 + LCD_W / 2) / LCD_W;
            snprintf(l, sizeof l, "VIEWPORT: %dX%d @ %d.%dX (%d,%d)", LCD_W, LCD_H, zmul / 10, zmul % 10, G.lx, G.ly);
            drawText(l, 10, 94, UI_DIM);
            drawText("L/R OR OK: CHANGE  ESC: BACK", 10, 104, UI_DIM);
            return;
        }
        case PG_KEYMAP: {
            int tab = (g_tab < 0 || g_tab > 2) ? 0 : g_tab;
            drawText("KEYMAP", 10, 20, T.accent);
            fbFill(6, 29, 228, 1, T.dim);
            int tx = 10;
            for (int t = 0; t < 3; t++) {
                int tw = textW(KEYMAP_TABS[t]) + 8;
                bool act = (tab == t);
                fbFill(tx, 33, tw, 11, act ? T.accent : BTN_BG);
                fbFrame(tx, 33, tw, 11, act ? T.accent : T.dim);
                drawText(KEYMAP_TABS[t], tx + 4, 35, act ? DARK_TEXT : UI_TEXT);
                tx += tw + 4;
            }
            for (int q = 0; q < 7; q++) drawText(KEYMAP_TEXT[tab][q], 10, 48 + q * 9, UI_TEXT);
            return;
        }
        case PG_SPEED: {
            int sel = g_sel < 0 ? 0 : (g_sel > 5 ? 5 : g_sel);
            drawText("SPEED", 10, 20, T.accent);
            fbFill(6, 29, 228, 1, T.dim);
            for (int i = 0; i < 6; i++) {
                int y = 36 + i * 10;
                bool s = (sel == i);
                if (s) fbFill(6, y - 2, 228, 11, T.accent);
                if (i < 5) snprintf(l, sizeof l, "%s", SPEED_LABELS[i]);
                else snprintf(l, sizeof l, "PAUSE  %s", g_cfg.paused ? "ON" : "OFF");
                drawText(l, 10, y, s ? DARK_TEXT : UI_TEXT);
                if (i < 5 && i == g_cfg.speed) drawRight("*", 230, y, s ? DARK_TEXT : T.accent);
            }
            drawText("PACING TARGET  REAL SPEED IN TOP BAR", 10, 102, UI_DIM);
            return;
        }
        case PG_AUDIO: {
            int sel = g_sel < 0 ? 0 : (g_sel > 2 ? 2 : g_sel);
            drawText("AUDIO", 10, 20, T.accent);
            fbFill(6, 29, 228, 1, T.dim);
            const char *labels[3] = {"MUTE", "VOLUME", "BEEP SOUND"};
            char vb[8];
            snprintf(vb, sizeof vb, "%u/10", (unsigned)g_cfg.volume);
            const char *vals[3] = {g_cfg.muted ? "ON" : "OFF", vb, g_cfg.beep ? "ON" : "OFF"};
            for (int a = 0; a < 3; a++) {
                int y = 42 + a * 18;
                bool s = (sel == a);
                if (s) fbFill(6, y - 3, 228, 13, T.accent);
                drawText(labels[a], 10, y, s ? DARK_TEXT : UI_TEXT);
                drawRight(vals[a], 230, y, s ? DARK_TEXT : T.accent);
            }
            drawText("OUTPUT: I2S ES8311 + NS4150B", 10, 100, UI_DIM);
            return;
        }
        case PG_DEVICES: {
            int sel = g_sel < 0 ? 0 : (g_sel > 3 ? 3 : g_sel);
            drawText("DEVICES", 10, 20, T.accent);
            drawRight(g_sioLink ? "SIO LINK ON" : "SIO OFF", 230, 20, UI_DIM);
            fbFill(6, 29, 228, 1, T.dim);
            const char *labels[4] = {"SIO LINK", "SIO BAUD", "CE-126P", "CE-152"};
            char bb[16];
            snprintf(bb, sizeof bb, "%u 8N1", (unsigned)g_cfg.baud);
            const char *vals[4] = {g_sioLink ? "ON" : "OFF", bb, "SOON", "SOON"};
            for (int i = 0; i < 4; i++) {
                int y = 36 + i * 10;
                bool s = (sel == i);
                if (s) fbFill(6, y - 2, 228, 11, T.accent);
                drawText(labels[i], 10, y, s ? DARK_TEXT : UI_TEXT);
                uint16_t vc = (i < 2) ? (s ? DARK_TEXT : T.accent) : (s ? DARK_TEXT : MS_OFF);
                drawRight(vals[i], 230, y, vc);
            }
            drawText("SIO: EXT G13 TX / G15 RX", 10, 84, UI_DIM);
            drawText("CE-126P + CE-152 NEED POCKEMUL CORE", 10, 94, UI_DIM);
            drawText("(CURRENT CORE: G800 / PC-G850V)", 10, 104, UI_DIM);
            return;
        }
        case PG_SYSTEM: {
            int sel = g_sel < 0 ? 0 : (g_sel > 3 ? 3 : g_sel);
            drawText("SYSTEM", 10, 20, T.accent);
            fbFill(6, 29, 228, 1, T.dim);
            const char *labels[4] = {"SOFT RESET (HOT)", "RELEASE KEY LOCKS", "SAVE CONFIG", "REBOOT ESP32"};
            for (int i = 0; i < 4; i++) {
                int y = 40 + i * 14;
                bool s = (sel == i);
                if (s) fbFill(6, y - 2, 228, 12, T.accent);
                drawText(labels[i], 10, y, s ? DARK_TEXT : UI_TEXT);
            }
            drawText("NVS: g850  CFGVER 2", 10, 102, UI_DIM);
            return;
        }
        case PG_ABOUT: {
            drawText("ABOUT", 10, 20, T.accent);
            fbFill(6, 29, 228, 1, T.dim);
            drawText("POCKEMUL ADV - ZERO UI ALIGNED", 10, 35, T.accent);
            drawText("FW 0.17 ADV  CFGVER 2", 10, 45, UI_TEXT);
            if (g_hasMachine) snprintf(l, sizeof l, "MACH: PC-G850V ROM: %.16s", g_romName[0] ? g_romName : "G850");
            else snprintf(l, sizeof l, "MACH: PC-G850V ROM: NONE");
            drawText(l, 10, 55, UI_TEXT);
            if (g_hasMachine) snprintf(l, sizeof l, "SIZE %uKB %d BANK HASH %08X", (unsigned)(g_romSize / 1024), g_machine.rom_banks(), (unsigned)g_machine.rom_hash());
            else snprintf(l, sizeof l, "SIZE -- BANK -- HASH --------");
            drawText(l, 10, 65, UI_TEXT);
            drawText("HOST: ESP32-S3FN8 LX7X2 240MHZ 512KB", 10, 75, UI_TEXT);
            drawText("SCREEN: 240X135 ST7789V2 RGB565", 10, 85, UI_TEXT);
            char spb[12];
            snprintf(l, sizeof l, "SPEED %s FPS %d BAT %d%% HEAP %uKB", speedText(spb, sizeof spb), g_fps, batteryPct(), (unsigned)(ESP.getFreeHeap() / 1024));
            drawText(l, 10, 95, UI_TEXT);
            drawText("CORE G800  UI ZERO v0.8.0  GPL-2.0+", 10, 105, UI_TEXT);
            return;
        }
        default: break;
    }
}

static void drawScene() {
    const Theme &T = TH();
    const Plastic &P = PLASTICS[g_cfg.plastic];
    drawBackdrop();
    drawChrome();
    drawLcd();
    if (g_page != PG_MAIN) drawMenu();

    const char *lg = legendFor(g_page);
    if (g_escProg >= 0) {
        char t[40];
        int n = (int)strlen(lg);
        if (n > 26) n = 26;
        memcpy(t, lg, n);
        t[n] = 0;
        drawText(t, 6, 122, P.ink);
        fbFrame(166, 124, 66, 5, P.ink);
        int w = 62 * g_escProg / 100;
        if (w > 0) fbFill(168, 126, w, 1, T.accent);
    } else {
        drawText(lg, 6, 122, P.ink);
    }

    if (g_toast[0]) {
        if ((int32_t)(millis() - g_toastUntil) >= 0) g_toast[0] = 0;
        else {
            int tw = textW(g_toast) + 10;
            if (tw > SCR_W - 2) tw = SCR_W - 2;
            int tx = (SCR_W - tw) / 2;
            fbFill(tx, 104, tw, 11, DIALOG_BG);
            fbFrame(tx, 104, tw, 11, T.accent);
            drawText(g_toast, tx + 5, 106, T.accent);
        }
    }

    if (g_cfg.grid) {
        for (int gx = 0; gx < SCR_W; gx += 8) fbBlend(gx, 0, 1, SCR_H, 77, 215, 255, 46);
        for (int gy = 0; gy < SCR_H; gy += 8) fbBlend(0, gy, SCR_W, 1, 77, 215, 255, 46);
    }
}

static void render() {
    if (!g_canvas || !g_fb) return;
    g_fpsFrames++;
    if (g_hasMachine) {
        g_machine.pixels(g_pxBuf);
        g_sym = g_machine.symbols();
    } else {
        g_sym = 0;
    }
    g_errScreen = g_hasMachine && bufHasError();
    drawScene();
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
    uint32_t nowMs = millis();

    // ESC (0,0): tap = G850 BREAK/ON (main) or BACK (menu); hold >= 700 ms = toggle menu (progress bar shown)
    bool escDown = cur[0][0];
    if (escDown && !g_prevMat[0][0]) { g_escDownMs = nowMs; g_escLpFired = false; }
    g_escProg = -1;
    if (escDown && !g_escLpFired) {
        uint32_t dur = nowMs - g_escDownMs;
        if (dur >= 700) {
            g_escLpFired = true;
            toggleMenu();
            memcpy(g_prevMat, cur, sizeof(cur));
            return;
        }
        g_escProg = (int)(dur * 100 / 700);
    }
    if (!escDown && g_prevMat[0][0]) {
        bool wasLp = g_escLpFired;
        g_escLpFired = false;
        if (menuOpen() && !wasLp) pageBack();
    }

    bool fn = cur[2][0];
    g_fnDown = fn;

    // Fn+Enter: toggle menu (any state)
    bool comboMenu = fn && cur[2][13];
    if (comboMenu && !g_prevComboMenu) {
        g_prevComboMenu = comboMenu;
        toggleMenu();
        memcpy(g_prevMat, cur, sizeof(cur));
        return;
    }
    g_prevComboMenu = comboMenu;

    // Fn+Space: cycle LCD scale (FIT 5:3 -> FIT 3:2 -> 1X PIXEL)
    bool viewCombo = fn && cur[3][13];
    if (viewCombo && !g_prevViewCombo) {
        g_cfg.scale = (uint8_t)((g_cfg.scale + 1) % 3);
        saveSettings();
        toast(g_cfg.scale == 0 ? "SCALE: FIT 5:3" : (g_cfg.scale == 1 ? "SCALE: FIT 3:2" : "SCALE: 1X PIXEL"));
    }
    g_prevViewCombo = viewCombo;

    // Fn+Shift: next theme
    bool themeCombo = fn && cur[2][1];
    if (themeCombo && !g_prevThemeCombo) {
        g_cfg.theme = (uint8_t)((g_cfg.theme + 1) % THEME_COUNT);
        saveSettings();
        char t[24];
        snprintf(t, sizeof t, "THEME: %s", THEMES[g_cfg.theme].name);
        toast(t);
        if (g_page == PG_THEME) g_sel = g_cfg.theme;
    }
    g_prevThemeCombo = themeCombo;

    if (!menuOpen()) {
        if (g_hasMachine) {
            for (int y = 0; y < 4; y++) {
                for (int x = 0; x < 14; x++) {
                    if (cur[y][x] == g_prevMat[y][x]) continue;
                    if (fn && y == 2 && x == 13) continue; // Fn+Enter menu combo: do not feed Enter
                    if (fn && y == 3 && x == 13) continue; // Fn+Space scale combo: do not feed Space
                    if (cur[y][x] && fn && y == 2 && x == 1) continue; // Fn+Shift theme combo
                    if (cur[y][x]) {
                        if (y == 2 && x == 13 && !fn && screenHasError()) {
                            // The real G850 ignores every key on an ERROR line until CLS is pressed.
                            g_cellKey[y][x] = 0;
                            tapG850Key(g850::Machine::GK_CLS);
                            continue;
                        }
                        int k = mapG850Key((uint8_t)y, (uint8_t)x, fn);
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
        bool enterE = pressedEdge(cur, 2, 13);
        bool upE = fn && pressedEdge(cur, 2, 11);
        bool downE = fn && pressedEdge(cur, 3, 11);
        bool leftE = fn && pressedEdge(cur, 3, 10);
        bool rightE = fn && pressedEdge(cur, 3, 12);
        if (g_page == PG_MROM && pressedEdge(cur, 1, 4)) { // R = rescan SD
            rescanRom();
        } else if (enterE) {
            pageOk();
        } else if (upE) moveSel(0);
        else if (downE) moveSel(1);
        else if (leftE) moveSel(2);
        else if (rightE) moveSel(3);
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
    bool allow = g_cfg.beep && !g_cfg.muted;
    if (allow && freq >= 40.0f && freq <= 12000.0f) {
        if (!g_soundOn || fabsf(freq - g_soundFreq) > g_soundFreq * 0.06f) {
            M5.Speaker.tone(freq, 5000, -1, true);
            g_soundFreq = freq;
            g_soundOn = true;
        }
        g_soundLastMs = now;
    } else if (g_soundOn && (!allow || (uint32_t)(now - g_soundLastMs) > 90)) {
        M5.Speaker.stop();
        g_soundOn = false;
    }
    g_audEdges = 0;
    g_audSamples = 0;
}

// ---------------- serial bring-up / verification commands ----------------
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

// HWCDC on ESP32-S3 can return a short write when its 256-byte TX ring is under
// host backpressure (the SerialStream wrapper ignores it). Pump in 64-byte
// chunks (one USB packet) and retry so the 64.8 KB frame is never truncated.
static void txWriteAll(const uint8_t *p, size_t n) {
    uint32_t t0 = millis();
    while (n) {
        size_t chunk = n > 64 ? 64 : n;
        size_t w = Serial.write(p, chunk);
        if (w == 0) {
            if (millis() - t0 > 10000) return;
            delay(1);
            continue;
        }
        p += w;
        n -= w;
        t0 = millis();
    }
}

// short printf that pumps bytes through txWriteAll so HWCDC backpressure never drops a line
static void diagPrintf(const char *fmt, ...) {
    char buf[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    txWriteAll((const uint8_t *)buf, strlen(buf));
}

// raw RGB565LE dump of the 240x135 canvas: header line + 64800 bytes (for pixel-exact screenshots)
static void dumpColorShot() {
    static const uint8_t hdr[] = "SHOTC2 240 135 RGB565LE\n";
    g_lastStatusPrint = millis(); // keep periodic STAT lines out of the raw frame stream
    txWriteAll(hdr, sizeof(hdr) - 1);
    uint16_t row[SCR_W];
    for (int y = 0; y < SCR_H; y++) {
        const uint16_t *src = g_fb + y * SCR_W;
        for (int x = 0; x < SCR_W; x++) row[x] = fbLoad(src[x]); // host expects plain RGB565LE
        txWriteAll((const uint8_t *)row, sizeof(row));
        Serial.flush();
    }
    txWriteAll((const uint8_t *)"\nENDC2\n", 7);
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
        uint32_t gotb = 0, idle = millis();
        while (gotb < want) {
            int av = Serial.available();
            if (av > 0) {
                if ((uint32_t)av > want - gotb) av = (int)(want - gotb);
                int r = Serial.readBytes(buf + gotb, av);
                if (r > 0) { gotb += (uint32_t)r; idle = millis(); }
            } else {
                if (millis() - idle > 3000) {
                    Serial.printf("[UP] timeout got=%lu want=%lu recvd=%lu\n", (unsigned long)gotb, (unsigned long)want, (unsigned long)recvd);
                    ok = false; break;
                }
                delay(1);
            }
        }
        if (!ok) break;
        size_t wr = f.write(buf, gotb);
        if (wr != (size_t)gotb) {
            Serial.printf("[UP] SD write err got=%lu wr=%u free=%u\n", (unsigned long)gotb, (unsigned)wr, (unsigned)SD.totalBytes());
            ok = false; break;
        }
        recvd += gotb;
        Serial.write(0x06); // per-block ACK for host flow control
        if ((recvd / 32768) != ((recvd - gotb) / 32768)) {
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

static const Page DBG_PAGES[] = {PG_ROOT, PG_MACH, PG_MDETAIL, PG_MCONFIRM, PG_MROM, PG_THEME, PG_DISPLAY, PG_KEYMAP,
                                 PG_SPEED, PG_AUDIO, PG_DEVICES, PG_SYSTEM, PG_ABOUT, PG_QUIT};
static constexpr int DBG_PAGE_COUNT = (int)(sizeof(DBG_PAGES) / sizeof(DBG_PAGES[0]));

static void serialGotoPage(Page p) {
    g_page = p;
    g_sel = 0;
    g_tab = 0;
    g_toast[0] = 0;
    if (p == PG_THEME) g_sel = g_cfg.theme;
    else if (p == PG_SPEED) g_sel = g_cfg.speed;
    else if (p == PG_MCONFIRM) g_quitSel = 1;
    else if (p == PG_QUIT) g_quitSel = 0;
    releaseMachineKeys();
}

static void serialCommands() {
    while (Serial.available() > 0) {
        int c = Serial.read();
        if (c == 'm') {
            toggleMenu();
            render();
            Serial.printf("[CMD] page=%d\n", (int)g_page);
        } else if (c == 'd') {
            if (menuOpen()) {
                int idx = 0;
                for (int i = 0; i < DBG_PAGE_COUNT; i++) if (DBG_PAGES[i] == g_page) idx = i;
                serialGotoPage(DBG_PAGES[(idx + 1) % DBG_PAGE_COUNT]);
                render();
                Serial.printf("[CMD] page=%d\n", (int)g_page);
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
                if (g_hasMachine && !menuOpen() && code > 0 && code < g850::Machine::GK_COUNT) {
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
        } else if (c == 'v') { // debug: cycle LCD scale FIT 5:3 -> FIT 3:2 -> 1X PIXEL
            g_cfg.scale = (uint8_t)((g_cfg.scale + 1) % 3);
            saveSettings();
            render();
            Serial.printf("[CMD] scale=%d %s\n", (int)g_cfg.scale, SCALE_LABELS[g_cfg.scale]);
        } else if (c == 't') { // debug: cycle colour theme
            g_cfg.theme = (uint8_t)((g_cfg.theme + 1) % THEME_COUNT);
            saveSettings();
            render();
            Serial.printf("[CMD] theme=%d %s\n", (int)g_cfg.theme, THEMES[g_cfg.theme].name);
        } else if (c == 'p') { // debug: cycle plastic finish
            g_cfg.plastic = (uint8_t)((g_cfg.plastic + 1) % PLASTIC_COUNT);
            saveSettings();
            render();
            Serial.printf("[CMD] plastic=%d %s\n", (int)g_cfg.plastic, PLASTICS[g_cfg.plastic].name);
        } else if (c == 'x') { // debug: toggle LCD stripes
            g_cfg.stripes = !g_cfg.stripes;
            saveSettings();
            render();
            Serial.printf("[CMD] stripes=%d\n", g_cfg.stripes ? 1 : 0);
        } else if (c == 'g') { // debug: toggle 8px grid
            g_cfg.grid = !g_cfg.grid;
            saveSettings();
            render();
            Serial.printf("[CMD] grid=%d\n", g_cfg.grid ? 1 : 0);
        } else if (c == 'e') { // debug: same path as ESC in menu (back)
            if (menuOpen()) {
                pageBack();
                render();
                Serial.printf("[CMD] esc -> page=%d\n", (int)g_page);
            }
        } else if (c == 'q') { // diagnostic: LCD viewport pixel statistics
            const LcdGeo G = lcdGeo();
            int nBright = 0, nDark = 0, nOther = 0;
            for (int y = 0; y < G.lh; y++)
                for (int x = 0; x < G.lw; x++) {
                    uint16_t c = fbLoad(g_fb[(G.ly + y) * SCR_W + G.lx + x]); // back to plain RGB565
                    int r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
                    int sum = r * 8 + g * 4 + b * 8;
                    if (sum > 128) nBright++;
                    else if (sum < 40) nDark++;
                    else nOther++;
                }
            diagPrintf("[DIAG] lcd %dx%d @%d,%d bright=%d dark=%d mid=%d scale=%d stripes=%d\n", G.lw, G.lh, G.lx, G.ly,
                       nBright, nDark, nOther, (int)g_cfg.scale, (int)g_cfg.stripes);
        } else if (c == 'z') { // diagnostic: buffer consistency self-test
            diagPrintf("[DIAG] heap=%u psram=%u fb=%p canvas=%dx%d spriteDepth=%04X panelDepth=%04X panel=%dx%d\n",
                       (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram(), (void *)g_fb,
                       (int)g_canvas->width(), (int)g_canvas->height(),
                       (unsigned)g_canvas->getColorDepth(), (unsigned)M5.Display.getColorDepth(),
                       (int)M5.Display.width(), (int)M5.Display.height());
            const int mid = 120 * SCR_W + 67;
            // pass 1: direct g_fb write (stored swapped) -> red
            for (int i = 0; i < SCR_W * SCR_H; i++) g_fb[i] = fbStore(0xF800);
            g_canvas->pushSprite(0, 0);
            diagPrintf("[DIAG] red-direct : fb0=%04X fbMid=%04X readPx00=%04X readPxMid=%04X (expect fb=00F8 readPx=F800)\n",
                       g_fb[0], g_fb[mid], g_canvas->readPixel(0, 0), g_canvas->readPixel(120, 67));
            delay(500);
            // pass 2: canvas method -> green
            g_canvas->fillSprite(0x07E0);
            g_canvas->pushSprite(0, 0);
            diagPrintf("[DIAG] green-canv: fb0=%04X fbMid=%04X readPx00=%04X readPxMid=%04X (expect fb=E007 readPx=07E0)\n",
                       g_fb[0], g_fb[mid], g_canvas->readPixel(0, 0), g_canvas->readPixel(120, 67));
            delay(500);
            render();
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
    Serial.setTxBufferSize(4096); // enlarge TX ring so 64.8 KB frame dumps don't hit host backpressure bail-out
    delay(150);
    if (M5.Display.width() != SCR_W || M5.Display.height() != SCR_H) M5.Display.setRotation(1);
    Serial.printf("\n[BOOT] Cardputer-ADV G850 emu fw%s (Zero v0.8.0 UI) board=%d display=%dx%d heap=%u psram=%u rst=%d\n",
                  FW_VER, (int)M5.getBoard(), (int)M5.Display.width(), (int)M5.Display.height(), (unsigned)ESP.getFreeHeap(),
                  (unsigned)ESP.getFreePsram(), (int)esp_reset_reason());

    loadSettings();

    g_canvas = new M5Canvas(&M5.Display);
    g_canvas->setColorDepth(16);
    void *buf = g_canvas->createSprite(SCR_W, SCR_H);
    if (!buf) {
        Serial.printf("[ERR] sprite alloc failed, heap=%u\n", (unsigned)ESP.getFreeHeap());
        while (true) delay(1000);
    }
    g_fb = (uint16_t *)g_canvas->getBuffer();
    if (!g_fb) {
        Serial.printf("[ERR] sprite buffer null, heap=%u\n", (unsigned)ESP.getFreeHeap());
        while (true) delay(1000);
    }
    Serial.printf("[UI] sprite %dx%d ok, fb=%p heap=%u\n", SCR_W, SCR_H, (void *)g_fb, (unsigned)ESP.getFreeHeap());
    applyAudio();

    // ROM: try flash partition first, then SD import (one-shot flash + reboot)
    bool mapped = mapStoredRom();
    initSD();
    if (!mapped && g_sdRomPath[0]) {
        drawFlashingScreen();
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
    g_fpsLastMs = millis();
    render();
}

void loop() {
    M5Cardputer.update();
    serialCommands();
    handleInput();

    static uint32_t lastEmuUs = 0;
    uint32_t now = micros();
    uint32_t elapsed = now - lastEmuUs;
    lastEmuUs = now;
    if (elapsed > 5000) elapsed = 5000;
    if (!menuOpen() && g_hasMachine && !g_cfg.paused) {
        int cyc = (int)((float)elapsed * 8.0f * SPEED_MULT[g_cfg.speed]);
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

    uint32_t now2 = micros();
    if (now2 - g_lastRenderUs >= 50000) {
        g_lastRenderUs = now2;
        render();
    }

    uint32_t ms = millis();
    if (ms - g_fpsLastMs >= 1000) {
        g_fps = g_fpsFrames;
        g_fpsFrames = 0;
        g_fpsLastMs = ms;
    }
    if (ms - g_lastStatusPrint >= 2000) {
        g_lastStatusPrint = ms;
        Serial.printf("[STAT] heap=%u speed=%.2fX sio=%d rx=%lu tx=%lu page=%d theme=%d plastic=%d scale=%d fps=%d\n",
                      (unsigned)ESP.getFreeHeap(), g_speedEma, g_sioLink ? 1 : 0,
                      (unsigned long)g_sioRxBytes, (unsigned long)g_sioTxBytes, (int)g_page,
                      (int)g_cfg.theme, (int)g_cfg.plastic, (int)g_cfg.scale, g_fps);
    }
    delay(1);
}