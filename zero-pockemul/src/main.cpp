// PC-G850 emulator for M5Stack Cardputer Zero (Raspberry Pi CM0, Linux aarch64)
// Native fbdev + evdev app following the v0.4 HTML design:
//   320x170 1:1 pixel framebuffer, plastic panel + bevel + LCD stripes,
//   six screen themes + three plastic finishes, complete 8-page menu system.
//
// Build: see Makefile. Headless check: pockemul-zero --fb none --out frame.png
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cerrno>
#include <ctime>
#include <string>
#include <map>
#include <vector>
#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/time.h>
#include <sys/mman.h>
#include <strings.h>
#include <termios.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <termios.h>
#include <unistd.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <linux/kd.h>
#include <pwd.h>

#include "font5x7.h"
#include "core/g850.h"
#include "core/periph.h"
#include "core/ce126_font.h"
#include "core/vm.h"

#define PZ_FW_VERSION "V0.2.0"

// ------------------------------------------------------------------ base ----
static const int W = 320, H = 170;
typedef uint32_t RGB;
static inline RGB rgb(int r, int g, int b) {
    return ((uint32_t)(r & 0xFF) << 16) | ((uint32_t)(g & 0xFF) << 8) | (uint32_t)(b & 0xFF);
}
static inline int R(RGB c) { return (c >> 16) & 0xFF; }
static inline int G(RGB c) { return (c >> 8) & 0xFF; }
static inline int B(RGB c) { return c & 0xFF; }

static RGB fb[W * H];
static std::vector<RGB> bgPanel(W * H);

static inline int iround(double v) { return (int)std::floor(v + 0.5); }
static inline void px(int x, int y, RGB c) {
    if (x >= 0 && y >= 0 && x < W && y < H) fb[y * W + x] = c;
}
static void fillRect(int x, int y, int w, int h, RGB c) {
    int x0 = std::max(0, x), y0 = std::max(0, y), x1 = std::min(W, x + w), y1 = std::min(H, y + h);
    for (int yy = y0; yy < y1; yy++) {
        RGB *row = fb + yy * W;
        for (int xx = x0; xx < x1; xx++) row[xx] = c;
    }
}
static void frameRect(int x, int y, int w, int h, RGB c) {
    fillRect(x, y, w, 1, c); fillRect(x, y + h - 1, w, 1, c);
    fillRect(x, y, 1, h, c); fillRect(x + w - 1, y, 1, h, c);
}
static void blendRect(int x, int y, int w, int h, RGB c, int alpha) {
    int x0 = std::max(0, x), y0 = std::max(0, y), x1 = std::min(W, x + w), y1 = std::min(H, y + h);
    int ia = 255 - alpha;
    for (int yy = y0; yy < y1; yy++) {
        RGB *row = fb + yy * W;
        for (int xx = x0; xx < x1; xx++) {
            RGB d = row[xx];
            row[xx] = rgb((R(d) * ia + R(c) * alpha) / 255, (G(d) * ia + G(c) * alpha) / 255,
                          (B(d) * ia + B(c) * alpha) / 255);
        }
    }
}
static void darkenRect(int x, int y, int w, int h, int keep256) {
    int x0 = std::max(0, x), y0 = std::max(0, y), x1 = std::min(W, x + w), y1 = std::min(H, y + h);
    for (int yy = y0; yy < y1; yy++) {
        RGB *row = fb + yy * W;
        for (int xx = x0; xx < x1; xx++) {
            RGB d = row[xx];
            row[xx] = rgb((R(d) * keep256) >> 8, (G(d) * keep256) >> 8, (B(d) * keep256) >> 8);
        }
    }
}

// ----------------------------------------------------------------- font ----
static void drawGlyph(char ch, int x, int y, RGB c, int scale) {
    unsigned char u = (unsigned char)ch;
    if (u < 0x20 || u > 0x7E) u = '?';
    if (u >= 'a' && u <= 'z') u -= 0x20;
    const uint8_t *g = FONT5X7[u - 0x20];
    for (int r = 0; r < 7; r++) {
        uint8_t row = g[r];
        if (!row) continue;
        for (int cc = 0; cc < 5; cc++) {
            if (row & (1 << (4 - cc))) fillRect(x + cc * scale, y + r * scale, scale, scale, c);
        }
    }
}
static int textW(const char *s, int scale = 1) {
    int n = (int)strlen(s);
    return n <= 0 ? 0 : (n * 6 - 1) * scale;
}
static void drawText(const char *s, int x, int y, RGB c, int scale = 1) {
    int cx = x;
    for (const char *p = s; *p; p++) {
        if (*p != ' ') drawGlyph(*p, cx, y, c, scale);
        cx += 6 * scale;
    }
}
static int drawRight(const char *s, int rightX, int y, RGB c, int scale = 1) {
    int w = textW(s, scale);
    drawText(s, rightX - w, y, c, scale);
    return rightX - w;
}

// ----------------------------------------------------------------- data ----
struct Theme {
    const char *name;
    RGB accent, lcdBg, lcdFg, dim, chipBg, swatch;
};
static const Theme THEMES[6] = {
    {"PHOSPHOR", 0x39ff14, 0x0a1a0d, 0x8bff9a, 0x3f7a4a, 0x0f2a16, 0x39ff14},
    {"AMBER",    0xffb000, 0x1a1206, 0xffc44d, 0x8a5f17, 0x2a1c06, 0xffb000},
    {"ICE",      0x4dd7ff, 0x06141b, 0x9fe9ff, 0x2b6f85, 0x06202a, 0x4dd7ff},
    {"VIOLET",   0xb388ff, 0x120a1f, 0xd5b8ff, 0x5f4691, 0x1d1233, 0xb388ff},
    {"CRIMSON",  0xff4d6d, 0x1c070b, 0xff9aae, 0x8a3445, 0x2c0c14, 0xff4d6d},
    {"MONO",     0x9aa88f, 0xc7cbb8, 0x1c2416, 0x6b7565, 0x22271f, 0xc7cbb8},
};
static const int THEME_COUNT = 6;

struct Plastic {
    const char *name;
    int base[3];
    RGB light, dark, ink, swatch;
    int amp;
};
static const Plastic PLASTICS[3] = {
    {"GRAPHITE", {52, 56, 63}, 0x565d68, 0x22252a, 0xe8eef4, 0x34383f, 7},
    {"BEIGE",    {205, 196, 174}, 0xe4dcc9, 0x8c8270, 0x2b2720, 0xcdc4ae, 8},
    {"SMOKE",    {26, 29, 33}, 0x3a4048, 0x0b0d10, 0xdbe5ee, 0x1a1d21, 4},
};
static const int PLASTIC_COUNT = 3;

static const RGB UI_TEXT = 0xcfd9e3;
static const RGB UI_DIM = 0x7e93a6;
static const RGB DARK_TEXT = 0x04070a;
static const RGB PANEL_BG = 0x080c10;
static const RGB BTN_BG = 0x131c26;
static const RGB DIALOG_BG = 0x0b1016;

static const double SPEEDS[5] = {1.0, 1.5, 2.0, 3.0, 5.0};
static const char *SPEED_LABELS[5] = {"1.00X  AUTHENTIC", "1.50X  FAST", "2.00X  RECOMMENDED", "3.00X  FAST+", "5.00X  TURBO"};
static const char *SPEED_VALUE[5] = {"1.00X", "1.50X", "2.00X", "3.00X", "5.00X"};
static const char *SCALE_LABELS[3] = {"FIT INT", "WIDE INT", "1:1 PX"};
static const char *SCALE_GEOM[3] = {"INTEGER FIT (16,37) 288X96", "INTEGER WIDE (0,31) 320X107", "1:1 NATIVE PIXELS (CENTERED)"};

static const char *ROOT_ITEMS[9] = {"MACHINE", "THEME", "DISPLAY", "KEYMAP", "SPEED", "AUDIO", "DEVICES", "SYSTEM", "ABOUT"};
static const char *ROOT_DETAIL[9][8] = {
    {"SELECT MACHINE + ROM", "PC-G850V PC-1500 PC-1600", "X-07 PC-E500 PC-1211 PB-1000", "PER-MACHINE ROM SLOT", "SWITCH = COLD BOOT", "ENTER TO OPEN", nullptr, nullptr},
    {"LCD THEME + PLASTIC", "6 SCREEN THEMES", "3 PLASTIC FINISHES", "LIVE PREVIEW", "ENTER TO OPEN", nullptr, nullptr, nullptr},
    {"LCD SCALE", " FIT 2X / WIDE / 1X", "LCD STRIPES  ON/OFF", "GRID 10PX (DEBUG)", nullptr, nullptr, nullptr, nullptr},
    {"LAYER CHEATSHEET", "BASE SYM FN ALT CTRL", "L/R SWITCH TAB", "READ ONLY", nullptr, nullptr, nullptr, nullptr},
    {"Z80 SPEED", "1.00X 1.50X 2.00X", "3.00X 5.00X TURBO", "PAUSE TOGGLE", nullptr, nullptr, nullptr, nullptr},
    {"MUTE / VOLUME", "BEEP SOUND", "ALSA OUT (M4)", nullptr, nullptr, nullptr, nullptr, nullptr},
    {"CE-126P PRINTER", "CE-152 CASSETTE", "PAPER VIEW / FEED", "TAPE LOAD / PLAY / REC", "RMT SWITCH", "ENTER TO OPEN", nullptr, nullptr},
    {"SOFT RESET", "RELEASE KEY LOCKS", "SAVE CONFIG", "EXIT TO APPLAUNCH", nullptr, nullptr, nullptr, nullptr},
    {"VERSION / ROM / HOST", "FPS / BATTERY", "LICENSE", nullptr, nullptr, nullptr, nullptr, nullptr},
};

static const char *KEYMAP_TABS[5] = {"BASE", "SYM", "FN", "ALT", "CTRL"};
static const char *KEYMAP_TEXT[5][8] = {
    {"A-Z 0-9 SPACE ENTER BKSP TAB ESC", "SHIFT: HOLD / TAP ONE-SHOT / 2X LOCK", "ESC TAP = BREAK   ESC HOLD 700MS = EXIT",
     "CTRL+ENTER = MENU   CTRL+CYCLE = SCALE", nullptr, nullptr, nullptr, nullptr},
    {"SYM+1..0 = ! @ # $ % ^ & * ( )", "SYM+Q..P = ~ ` _ - + = [ ] { }", "SYM+A S D G H J K L = ; : ' \" < > \\ |",
     "SYM+V B N M = , . / ?   (` = n/a)", "KERNEL MAPS SYM TO SYMBOLS AUTOMATICALLY", nullptr, nullptr, nullptr},
    {"FN+F/X/Z/C = UP/DOWN/LEFT/RIGHT", "FN+1..0 = SIN COS TAN LN LOG SQR SQU HAT FE RCP",
     "FN+O = KANA  FN+P = PI  FN+B = INSERT", "FN+BKSP = DEL  FN+K = CLS  FN+N = BREAK",
     "FN+Q PAUSE  FN+W/E THEME -/+  FN+H KEYMAP", "FN+A/S/D MUTE VOL- VOL+  FN+J SHOT",
     "FN+L/M = SPEED -/+  FN+U/I = VOL -/+", nullptr},
    {"ALT+Q BASIC  W TEXT  E CLS  R 2NDF", "ALT+T ANS  Y CONST  U MDF  I CAPS", "ALT+M MPLUS  C RCM  D DEG  N NPR",
     "ALT+S INSERT  A ASTER  Z OFF(2X)", "ALT+O KANA  ALT+P PI (ALIAS)", nullptr, nullptr, nullptr},
    {"CTRL+ENT MENU  SPACE SCALE  T THEME", "CTRL+H HELP  P PAUSE  S SHOT  R RESET", "CTRL+L ROM  D SPEED  O MUTE",
     "CTRL+Z RELEASE LOCKS  X QUIT", "ESC = BACK", nullptr, nullptr, nullptr},
};

static const char *LEGENDS[5] = {
    "FN SCI | ALT MODE | CTRL SYS | SYM PUNCT",
    "SYM+1..0 ! @ # $ % ^ & * ( )  Q~ _ - +",
    "FN: 1-0 SCI | F/X/Z/C ARROWS | K=CLS | B=INS",
    "ALT: Q BASIC W TEXT E CLS R 2NDF T ANS Y CONST",
    "CTRL: ENT MENU SPC SCL T THEME P PAUSE S SHOT",
};
static const char *MENU_LEGEND_LIST = "UP/DOWN MOVE  L/R CHANGE  OK ENTER  ESC BACK";
static const char *MENU_LEGEND_KEYMAP = "L/R SWITCH TAB  ESC BACK";
static const char *MENU_LEGEND_QUIT = "L/R CHOOSE  OK CONFIRM  ESC CANCEL";
static const char *MENU_LEGEND_ABOUT = "ESC BACK";

enum Page { P_ROOT = 0, P_MACH, P_THEME, P_DISPLAY, P_KEYMAP, P_SPEED, P_AUDIO, P_DEVICES, P_PAPER, P_TAPES, P_SYSTEM, P_ABOUT, P_QUIT, P_MDETAIL, P_MCONFIRM, P_MROMHELP };
static const int ROOT_PAGES[9] = {P_MACH, P_THEME, P_DISPLAY, P_KEYMAP, P_SPEED, P_AUDIO, P_DEVICES, P_SYSTEM, P_ABOUT};

// Peripheral menu (CE-126P printer + CE-152 tape deck)
static const int DEV_ITEMS = 8;
static const char *DEV_LABELS[DEV_ITEMS] = {"PAPER VIEW", "PRINTER FEED", "CLEAR PAPER", "TAPE FILES", "TAPE PLAY/STOP",
                                            "TAPE RECORD", "TAPE EJECT", "RMT SWITCH"};
static std::vector<std::string> tapes;
static int tapeSel = 0;

// ----------------------------------------------------------------- state ----
struct RomEntry {
    std::string name, path;
    long size = 0;
    int banks = 0;
    uint32_t fileHash = 0;
    bool valid = false;
};
static std::vector<RomEntry> roms;
static int romIdx = -1; // loaded ROM (index into roms, or -1 when loaded via --rom)

struct MenuState {
    bool open = false;
    int page = P_ROOT;
    int sel = 0;
    int tab = 0;
    int quitSel = 0;
    int machPick = 0; // machine index held by detail/confirm/rom-help pages
};
struct State {
    int theme = 0;
    int plastic = 0;
    int scale = 0; // 0 FIT2, 1 WIDE, 2 1X
    bool grid = false;
    bool stripes = false;
    int speedIdx = 2;
    bool paused = false;
    bool muted = false;
    int volume = 6;
    bool beep = true;
    MenuState menu;
    char toastMsg[48] = {0};
    long long toastUntil = 0;
    std::string layerNote = "none";
    long long layerUntil = 0;
    double fps = 0;
    int escProgress = -1;
    int paperScroll = 0; // first visible printer line
    int devSel = 0;
    int machBack = P_MACH; // page ESC returns to from P_MROMHELP
    int machPick = 0;      // machine index in confirm/detail/help
};
static State st;

static long long nowMs() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
static void toast(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(st.toastMsg, sizeof st.toastMsg, fmt, ap);
    va_end(ap);
    st.toastUntil = nowMs() + 1200;
}

// ----------------------------------------------------------------- config ----
static std::string g_confPath;
static std::string g_dataDir;
static std::string g_romPathArg;
static std::string g_machineArg;                        // --machine <id> / config machine=
static std::map<std::string, std::string> g_romSlots;   // rom_<id>= <path>
struct MachineDef;
static const MachineDef *curMachine = nullptr;
static const char *curMachineId();
static std::string g_evdevArg;
static std::string g_fbArg = "auto";
static std::string g_outArg;
static bool g_headless = false;
static int g_runMs = 0;
static int g_menuArg = -1, g_selArg = -1, g_tabArg = -1, g_quitArg = -1;
static bool g_noRom = false;
static bool g_selftest = false;
static int g_themeArg = -1, g_plasticArg = -1, g_scaleArg = -1, g_stripesArg = -1, g_gridArg = -1, g_speedArg = -1;

static std::string homeDir() {
    const char *h = getenv("HOME");
    if (h && *h) return h;
    struct passwd *pw = getpwuid(getuid());
    if (pw && pw->pw_dir) return pw->pw_dir;
    return "/tmp";
}

static void saveConfig() {
    if (g_confPath.empty()) return;
    std::string tmp = g_confPath + ".tmp";
    FILE *f = fopen(tmp.c_str(), "w");
    if (!f) return;
    fprintf(f, "cfgver=2\ntheme=%d\nplastic=%d\nscale=%d\nstripes=%d\ngrid=%d\nspeed=%d\n", st.theme, st.plastic, st.scale,
            st.stripes ? 1 : 0, st.grid ? 1 : 0, st.speedIdx);
    fprintf(f, "mute=%d\nvolume=%d\nbeep=%d\n", st.muted ? 1 : 0, st.volume, st.beep ? 1 : 0);
    if (const char *mid = curMachineId()) fprintf(f, "machine=%s\n", mid);
    for (auto &kv : g_romSlots) if (!kv.second.empty()) fprintf(f, "rom_%s=%s\n", kv.first.c_str(), kv.second.c_str());
    fclose(f);
    rename(tmp.c_str(), g_confPath.c_str());
}
static void loadConfig() {
    if (g_confPath.empty()) return;
    FILE *f = fopen(g_confPath.c_str(), "r");
    if (!f) return;
    char line[512];
    int cfgver = 0;
    while (fgets(line, sizeof line, f)) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        const char *k = line, *v = eq + 1;
        if (!strcmp(k, "cfgver")) cfgver = atoi(v);
        else if (!strcmp(k, "theme")) st.theme = atoi(v);
        else if (!strcmp(k, "plastic")) st.plastic = atoi(v);
        else if (!strcmp(k, "scale")) st.scale = atoi(v);
        else if (!strcmp(k, "stripes")) st.stripes = atoi(v) != 0;
        else if (!strcmp(k, "grid")) st.grid = atoi(v) != 0;
        else if (!strcmp(k, "speed")) st.speedIdx = atoi(v);
        else if (!strcmp(k, "mute")) st.muted = atoi(v) != 0;
        else if (!strcmp(k, "volume")) st.volume = atoi(v);
        else if (!strcmp(k, "beep")) st.beep = atoi(v) != 0;
        else if (!strcmp(k, "machine")) { if (g_machineArg.empty()) g_machineArg = v; }
        else if (!strncmp(k, "rom_", 4)) {
            std::string id = k + 4;
            if (id == "path") { // legacy single-slot key: belongs to the G850V
                if (g_romSlots.find("g850v") == g_romSlots.end()) g_romSlots["g850v"] = v;
            } else g_romSlots[id] = v;
        }
    }
    fclose(f);
    st.theme = ((st.theme % THEME_COUNT) + THEME_COUNT) % THEME_COUNT;
    st.plastic = ((st.plastic % PLASTIC_COUNT) + PLASTIC_COUNT) % PLASTIC_COUNT;
    st.scale = std::min(2, std::max(0, st.scale));
    st.speedIdx = std::min(4, std::max(0, st.speedIdx));
    st.volume = std::min(10, std::max(0, st.volume));
    // Pre-cfgver2 configs could hold a fractional WIDE scale (jagged LCD text) and
    // LCD scanline stripes saved while they were the default: migrate to the
    // pixel-exact defaults once (FIT integer, stripes off).
    if (cfgver < 2) { st.scale = 0; st.stripes = false; }
}

// ----------------------------------------------------------------- machine ----
// Multi-machine framework: exactly one pz::Vm is active; the machine table below
// drives both the selection UI and the loader.
static g850::Machine machine;
static g850::Peripherals periph;
static bool machineReady = false;
static char loadedRomName[64] = "";
static long loadedRomSize = 0;
static int loadedRomBanks = 0;
static uint32_t loadedRomHash = 0;
static uint8_t lcdDots[240 * 64];

static int validRomSize(long sz) {
    if (sz < 0x4000 || sz > 0x60000) return -1;
    long off = (sz % 0x4000 == 64) ? 64 : 0;
    if (off == 0 && sz % 0x4000 != 0) return -1;
    long banks = (sz - off) / 0x4000;
    if (banks < 1 || banks > 64) return -1;
    return (int)banks;
}
static uint32_t fnv1a32(const uint8_t *p, size_t n, uint32_t h = 2166136261u) {
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}
static bool readWholeFile(const std::string &path, std::vector<uint8_t> &out) {
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 4 * 1024 * 1024) { fclose(f); return false; }
    out.resize((size_t)sz);
    size_t got = fread(out.data(), 1, out.size(), f);
    fclose(f);
    return got == out.size();
}

// Adapter that exposes the original PC-G850V core through the pz::Vm interface.
struct G850Adapter : public pz::Vm {
    const char *id() const override { return "g850v"; }
    bool load(const uint8_t *rom, size_t size) override {
        periph.reset();
        machine.setBus(&periph);
        if (!machine.init(g850::Kind::G850, rom, size)) return false;
        machine.boot();
        return true;
    }
    void reset() override { machine.release_keys(); machine.boot(); }
    void run(uint32_t cycles) override { machine.run(cycles); }
    void key(int gk, bool down) override { machine.key(gk, down); }
    void releaseKeys() override { machine.release_keys(); }
    void pixels(uint8_t *out) const override { machine.pixels(out); }
    int width() const override { return g850::Machine::Width; }
    int height() const override { return g850::Machine::MaxHeight; }
    int clockHz() const override { return 8000000; }
    int romBanks() const override { return machine.rom_banks(); }
    uint32_t romHash() const override { return machine.rom_hash(); }
};
static G850Adapter g850Vm;
static pz::Vm *vm = nullptr;

struct MachineDef {
    const char *id;      // config key "machine=", also rom slot "rom_<id>="
    const char *brand;   // SHARP / CANON / CASIO
    const char *name;    // display name
    const char *tag;     // top-left HUD tag (<= 6 chars)
    const char *cpu;
    const char *lcd;     // WxH dots
    const char *romFile; // expected ROM file name
    const char *romInfo; // expected image description
    const char *d1, *d2; // detail page description lines
    const char *romKey;  // lowercase keyword used to match ROM file names
    bool ported;         // implemented in this build
    pz::Vm *(*create)(); // nullptr -> built-in G850 adapter
};
static const MachineDef MACHINES[] = {
    {"g850v", "SHARP", "PC-G850V", "G850V", "Z80", "144x48", "PC-G850V.ROM", "360448 B - 22 BANKS",
     "BASIC / C / CASL / Z80 ASM", "CE-126P + CE-152 READY", "g850", true, nullptr},
    {"x07", "CANON", "X-07", "X-07", "Z80", "120x32", "X-07.ROM", "20480 B - 20 KB",
     "BASIC / ASSEMBLER / CALC", "Z80 + CT6834 LCD CTRL", "x07", true, pz::createX07Vm},
    {"pc1600", "SHARP", "PC-1600", "PC1600", "LH5803+Z80", "156x32", "PC-1600.ROM", "ROM SET: 6 x 16384 B",
     "DUAL CPU POCKET COMPUTER", "156x32 DOT LCD", "1600", true, pz::createPc1600Vm},
    {"pc1500", "SHARP", "PC-1500", "PC1500", "LH5801", "156x7", "SYS1500.ROM", "16384 B - 16 KB",
     "LH5801 1.3 MHZ / BASIC", "1 LINE 26 CHAR LCD", "1500", true, pz::createPc1500Vm},
    {"pce500", "SHARP", "PC-E500", "PE500", "SC62015", "240x32", "PC-E500.ROM", "262144 B - 8 BANKS",
     "E500 / E500S / E550 SERIES", "240x32 DOT LCD", "e500", true, pz::createE500Vm},
    {"pc1211", "SHARP", "PC-1211", "PC1211", "TINY BASIC", "144x7", "CHAR-1211.ROM", "15340 B - 5x7 CHAR FONT (NO CPU ROM)",
     "TINY BASIC SIMULATOR", "24 CHAR 1 LINE LCD", "1211", true, pz::createPc1211Vm},
    {"pb1000", "CASIO", "PB-1000", "PB1000", "HD61700", "192x32", "ROM0.BIN", "6144 B + ROM1.BIN 32768 B + CHR.BIN 2048 B",
     "CASIO PB-1000 (NOT SHARP)", "HD61700 / HD44352 LCD", "rom0", true, pz::createPb1000Vm},
};
static const int MACHINE_COUNT = (int)(sizeof(MACHINES) / sizeof(MACHINES[0]));
static const char *curMachineId() { return curMachine ? curMachine->id : nullptr; }

static bool nameHasKey(const std::string &name, const char *key) {
    std::string a = name;
    for (auto &c : a) c = (char)tolower((unsigned char)c);
    return a.find(key) != std::string::npos;
}
static bool romFits(const MachineDef &d, long size) {
    if (!strcmp(d.id, "g850v")) return validRomSize(size) > 0;
    if (!strcmp(d.id, "pc1500")) return size == 0x4000;
    if (!strcmp(d.id, "x07")) return size == 0x5000 || size == 0x5001; // 20 KB ROM (+1 trailing byte in PockEmul dump)
    if (!strcmp(d.id, "pc1600")) return size == 0x4000 || size == 0x18000 || size == 0x18001; // romI-0 slot or merged 6x16 KB set
    if (!strcmp(d.id, "pce500")) return size == 0x40000; // s3.rom / s3-8.3-E500S.rom (256 KB system ROM)
    if (!strcmp(d.id, "pc1211")) return size == 15340; // PockEmul resources/pc1211/char-1211.rom (Tiny Basic, no CPU ROM)
    if (!strcmp(d.id, "pb1000")) return size == 6144 || size == 32768; // rom0.bin (6 KB) or rom1.bin (32 KB), sibling files required
    return false;
}
static int machineIndex(const char *id) {
    for (int i = 0; i < MACHINE_COUNT; i++) if (!strcmp(MACHINES[i].id, id)) return i;
    return -1;
}
static std::string bestRomFor(const MachineDef &d) {
    if (!d.ported) return "";
    // 1) explicit slot (config rom_<id>= / previous switch), if still valid
    auto it = g_romSlots.find(d.id);
    if (it != g_romSlots.end() && !it->second.empty()) {
        struct stat sb;
        if (stat(it->second.c_str(), &sb) == 0 && S_ISREG(sb.st_mode) && romFits(d, (long)sb.st_size)) return it->second;
    }
    // 2) scanned ROMs: filename keyword match beats size-only fallback
    std::string best;
    int bestScore = 0;
    bool isPc1600 = !strcmp(d.id, "pc1600");
    for (const RomEntry &r : roms) {
        if (!romFits(d, r.size)) continue;
        bool exact = (r.name == d.romFile);
        bool key = nameHasKey(r.name, d.romKey);
        if (isPc1600) {
            // PC-1600 needs its 6-chip ROM set: only accept the dedicated slot file or a
            // name with the model keyword (or one of the known chip names).
            if (!exact && !key) {
                const char *n = r.name.c_str();
                if (strncasecmp(n, "romi-0", 6) && strncasecmp(n, "romii-0", 7) && strncasecmp(n, "rom3b", 5) &&
                    strncasecmp(n, "romiii-3", 8) && strncasecmp(n, "romiv-6", 7) && strncasecmp(n, "rom1500", 7)) continue;
            }
        }
        int sc = exact ? 20 : (key ? 10 : (isPc1600 ? 5 : 1));
        if (sc > bestScore) { bestScore = sc; best = r.path; }
    }
    return best;
}
static void releaseVm() {
    if (vm && vm != &g850Vm) delete vm;
    vm = nullptr;
    machineReady = false;
}
static int activateMachine(const MachineDef &def, const std::string &romPath) {
    releaseVm();
    curMachine = &def;
    loadedRomName[0] = 0; loadedRomSize = 0; loadedRomBanks = 0; loadedRomHash = 0;
    if (!def.ported) return 0; // SOON machine: selected but nothing to boot
    std::vector<uint8_t> buf;
    if (romPath.empty() || !readWholeFile(romPath, buf)) return -1;
    if (!romFits(def, (long)buf.size())) return -1;
    pz::Vm *nv = def.create ? def.create() : &g850Vm;
    if (!nv->loadFile(romPath.c_str())) {
        if (nv != &g850Vm) delete nv;
        return -1;
    }
    vm = nv;
    machineReady = true;
    loadedRomSize = (long)buf.size();
    loadedRomBanks = nv->romBanks();
    loadedRomHash = nv->romHash();
    const char *base = strrchr(romPath.c_str(), '/');
    base = base ? base + 1 : romPath.c_str();
    snprintf(loadedRomName, sizeof loadedRomName, "%s", base);
    g_romSlots[def.id] = romPath;
    romIdx = -1;
    for (size_t i = 0; i < roms.size(); i++) if (roms[i].path == romPath) { romIdx = (int)i; break; }
    return 0;
}

static bool endsWithRom(const char *name) {
    size_t n = strlen(name);
    if (n < 5) return false;
    const char *e = name + n - 4;
    return strcasecmp(e, ".rom") == 0 || strcasecmp(e, ".bin") == 0;
}
static void addRomCandidate(const std::string &path) {
    struct stat sb;
    if (stat(path.c_str(), &sb) != 0 || !S_ISREG(sb.st_mode)) return;
    for (auto &r : roms) if (r.path == path) return;
    RomEntry e;
    e.path = path;
    const char *base = strrchr(path.c_str(), '/');
    e.name = base ? base + 1 : path.c_str();
    e.size = (long)sb.st_size;
    int banks = validRomSize(e.size);
    e.valid = banks > 0;
    e.banks = banks > 0 ? banks : 0;
    if (!e.valid) {
        for (int i = 0; i < MACHINE_COUNT; i++) {
            if (MACHINES[i].ported && romFits(MACHINES[i], e.size)) { e.valid = true; e.banks = 1; break; }
        }
    }
    if (e.valid) {
        printf("[rom] found %s (%ld bytes, %d banks)\n", path.c_str(), e.size, e.banks);
    }
    roms.push_back(e);
}
static void scanRomDir(const std::string &dir, int depth) {
    DIR *d = opendir(dir.c_str());
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d))) {
        if (de->d_name[0] == '.') continue;
        std::string p = dir + "/" + de->d_name;
        struct stat sb;
        if (stat(p.c_str(), &sb) != 0) continue;
        if (S_ISREG(sb.st_mode)) {
            if (endsWithRom(de->d_name)) addRomCandidate(p);
        } else if (S_ISDIR(sb.st_mode) && depth > 0) {
            scanRomDir(p, depth - 1);
        }
    }
    closedir(d);
}
static void scanRoms(bool verbose) {
    roms.clear();
    scanRomDir(homeDir() + "/.local/share/pockemul-zero", 1);
    DIR *md = opendir("/media");
    if (md) {
        struct dirent *de;
        while ((de = readdir(md))) {
            if (de->d_name[0] == '.') continue;
            std::string p = std::string("/media/") + de->d_name;
            struct stat sb;
            if (stat(p.c_str(), &sb) == 0 && S_ISDIR(sb.st_mode)) scanRomDir(p, 2);
        }
        closedir(md);
    }
    if (!g_dataDir.empty()) scanRomDir(g_dataDir + "/ROM", 1);
    // keep only valid ROMs in the list
    roms.erase(std::remove_if(roms.begin(), roms.end(), [](const RomEntry &e) { return !e.valid; }), roms.end());
    // hash identical to Machine::rom_hash(): FNV-1a over (base64 + ROM). For a headerless
    // ROM the core prepends its built-in default base, so replicate that here for the list.
    static const uint8_t kDefaultBase[64] = {
        0xc3, 0xf4, 0xbf, 0x00, 0x00, 0x00, 0x00, 0x00, 0xc9, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0xc9, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xc9, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0xc9, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xc9, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0xc9, 0x03, 0xbd, 0x00, 0x00, 0x00, 0x00, 0x00, 0xc9, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    };
    for (auto &r : roms) {
        FILE *f = fopen(r.path.c_str(), "rb");
        if (!f) continue;
        uint32_t h = 2166136261u;
        if (r.size % 0x4000 != 64) h = fnv1a32(kDefaultBase, 64, h);
        uint8_t chunk[8192];
        size_t n;
        while ((n = fread(chunk, 1, sizeof chunk, f)) > 0) h = fnv1a32(chunk, n, h);
        fclose(f);
        r.fileHash = h;
    }
    if (verbose) printf("[rom] scan: %zu valid ROM(s)\n", roms.size());
}

struct Geo { int lx, ly, lw, lh; };
// Native dot size of the active machine's LCD (used by the 1:1 viewport).
static void nativeLcdDims(int &w, int &h) {
    w = vm ? vm->width() : g850::Machine::Width;
    h = vm ? vm->height() : g850::Machine::MaxHeight;
    if (w < 1) w = g850::Machine::Width;
    if (h < 1) h = g850::Machine::MaxHeight;
    if (w > W) w = W;
    if (h > 101) h = 101; // keep the 1:1 panel between HUD (y=22) and legend (y=147)
}
static Geo currentGeo() {
    if (st.scale == 0) return {16, 37, 288, 96};
    if (st.scale == 1) return {0, 31, 320, 107};
    int w = 144, h = 48;
    nativeLcdDims(w, h);
    return {(W - w) / 2, 22 + (125 - h) / 2, w, h};
}
// Pixel-exact LCD scaling: the largest integer block size that fits the viewport.
// Every emulated dot maps to a uniform sc x sc block of physical pixels (1:1 dot
// reproduction, no fractional stretch, no filtering).
static int pixelExactScale(int lw, int lh, int w, int h) {
    if (w < 1 || h < 1) return 1;
    return std::max(1, std::min(lw / w, lh / h));
}

// ----------------------------------------------------------------- background ----
static int g_bgScale = -1, g_bgPlastic = -1, g_bgLcdW = -1, g_bgLcdH = -1;
static inline int clamp8(int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }
static void rebuildBackground() {
    const Plastic &P = PLASTICS[st.plastic];
    uint32_t s = 0x5EED1234u;
    for (int i = 0; i < W * H; i++) {
        s = s * 1664525u + 1013904223u;
        double n = (((double)(s >> 24) / 255.0) - 0.5) * 2.0 * P.amp;
        int r = clamp8(iround(P.base[0] + n)), g = clamp8(iround(P.base[1] + n)), b = clamp8(iround(P.base[2] + n));
        bgPanel[i] = rgb(r, g, b);
    }
    auto bpx = [&](int x, int y, RGB c) {
        if (x >= 0 && y >= 0 && x < W && y < H) bgPanel[y * W + x] = c;
    };
    auto bfill = [&](int x, int y, int w, int h, RGB c) {
        for (int yy = std::max(0, y); yy < std::min(H, y + h); yy++)
            for (int xx = std::max(0, x); xx < std::min(W, x + w); xx++) bgPanel[yy * W + xx] = c;
    };
    for (int x = 0; x < W; x++) { bpx(x, 0, P.light); bpx(x, H - 1, P.dark); }
    for (int y = 0; y < H; y++) { bpx(0, y, P.light); bpx(W - 1, y, P.dark); }
    bfill(0, 21, W, 1, P.dark);
    bfill(0, 22, W, 1, P.light);
    bfill(0, 147, W, 1, P.dark);
    bfill(0, 148, W, 1, P.light);

    Geo bgGeo = currentGeo();
    int lx = bgGeo.lx, ly = bgGeo.ly, lw = bgGeo.lw, lh = bgGeo.lh;
    g_bgScale = st.scale; g_bgPlastic = st.plastic;
    nativeLcdDims(g_bgLcdW, g_bgLcdH);
    bfill(lx - 4, ly - 4, lw + 8, 2, P.light);
    bfill(lx - 4, ly - 4, 2, lh + 8, P.light);
    bfill(lx - 4, ly + lh + 2, lw + 8, 2, P.dark);
    bfill(lx + lw + 2, ly - 4, 2, lh + 8, P.dark);
    bfill(lx - 2, ly - 2, lw + 4, 2, 0x0a0c0e);
    bfill(lx - 2, ly - 2, 2, lh + 4, 0x0a0c0e);
    bfill(lx - 2, ly + lh, lw + 4, 2, P.light);
    bfill(lx + lw, ly - 2, 2, lh + 4, P.light);
    if (st.scale != 1) {
        int bx0 = lx - 2, by0 = ly - 2, bx1 = lx + lw + 1, by1 = ly + lh + 1;
        int ax0 = bx0 - 6, ay0 = by0 - 6, ax1 = bx1 + 6, ay1 = by1 + 6;
        bfill(ax0, ay0, 8, 1, P.light); bfill(ax0, ay0, 1, 8, P.light);
        bfill(ax1 - 7, ay0, 8, 1, P.light); bfill(ax1, ay0, 1, 8, P.light);
        bfill(ax0, ay1, 8, 1, P.light); bfill(ax0, ay1 - 7, 1, 8, P.light);
        bfill(ax1 - 7, ay1, 8, 1, P.light); bfill(ax1, ay1 - 7, 1, 8, P.light);
    }
}

// ----------------------------------------------------------------- menu logic ----
static int curLayer() {
    extern bool g_ctrlDown, g_altDown, g_symDown;
    if (g_ctrlDown) return 4;
    if (g_altDown) return 3;
    if (g_symDown) return 1;
    if (st.layerNote == "fn" && nowMs() < st.layerUntil) return 2;
    return 0;
}
static void layerNote(const char *name, long long ms = 350) {
    st.layerNote = name;
    st.layerUntil = nowMs() + ms;
}

static void setTheme(int idx) {
    idx = ((idx % THEME_COUNT) + THEME_COUNT) % THEME_COUNT;
    st.theme = idx;
    toast("THEME: %s", THEMES[idx].name);
}
static void nextTheme(int delta) { setTheme(st.theme + delta); }
static void setPlastic(int idx) {
    idx = ((idx % PLASTIC_COUNT) + PLASTIC_COUNT) % PLASTIC_COUNT;
    if (idx != st.plastic) {
        st.plastic = idx;
        rebuildBackground();
    }
}
static void cycleScale(int delta) {
    st.scale = ((st.scale + delta) % 3 + 3) % 3;
    rebuildBackground();
    toast("SCALE: %s", SCALE_LABELS[st.scale]);
}
static void togglePause() {
    st.paused = !st.paused;
    toast(st.paused ? "PAUSED" : "RESUMED");
}
static void toggleMute() {
    st.muted = !st.muted;
    toast("MUTE: %s", st.muted ? "ON" : "OFF");
}
static void changeVolume(int delta) {
    st.volume = std::min(10, std::max(0, st.volume + delta));
    toast("VOLUME: %d/10", st.volume);
}
static void speedSet(int idx) {
    st.speedIdx = ((idx % 5) + 5) % 5;
    toast("SPEED: %s", SPEED_VALUE[st.speedIdx]);
}

static void openMenu(int page = P_ROOT) {
    st.menu.open = true;
    st.menu.page = page;
    st.menu.sel = 0;
    st.menu.tab = 0;
    st.menu.quitSel = 0;
    if (page == P_MACH) {
        scanRoms(true);
        st.menu.sel = 0;
        for (int i = 0; i < MACHINE_COUNT; i++) if (&MACHINES[i] == curMachine) st.menu.sel = i;
        st.menu.machPick = st.menu.sel;
    } else if (page == P_THEME) {
        st.menu.sel = st.theme;
    } else if (page == P_SPEED) {
        st.menu.sel = st.speedIdx;
    }
    if (machineReady && vm) vm->releaseKeys();
}
static void closeMenu() {
    st.menu.open = false;
    if (machineReady && vm) vm->releaseKeys();
}

// ----------------------------------------------------------------- machine selection UI ----
enum { MS_SOON = 0, MS_NOROM, MS_READY, MS_ACTIVE };
static const RGB MS_OK = 0x62e08a;
static const RGB MS_WARN = 0xf2b544;
static const RGB MS_OFF = 0x8a97a8;

static int machState(const MachineDef &d, std::string *romOut = nullptr) {
    std::string rp = bestRomFor(d);
    if (romOut) *romOut = rp;
    if (!d.ported) return MS_SOON;
    if (curMachine == &d && machineReady) return MS_ACTIVE;
    return rp.empty() ? MS_NOROM : MS_READY;
}
static const char *machStateLabel(int stt) {
    switch (stt) {
    case MS_ACTIVE: return "* ACTIVE";
    case MS_READY: return "* READY";
    case MS_NOROM: return "o NO ROM";
    default: return "- SOON";
    }
}
static void goRomHelp(int fromPage) {
    st.machBack = fromPage;
    st.menu.page = P_MROMHELP;
    st.menu.sel = 0;
}
static void rescanForMachine() {
    scanRoms(true);
    if (curMachine && curMachine->ported && !machineReady) {
        std::string rp = bestRomFor(*curMachine);
        if (!rp.empty() && activateMachine(*curMachine, rp) == 0) {
            toast("ROM FOUND: %.16s", loadedRomName);
            saveConfig();
            st.menu.open = false;
            return;
        }
    }
    toast("RESCAN: NO ROM");
}
static void confirmSwitch(int idx) {
    if (idx < 0 || idx >= MACHINE_COUNT) return;
    const MachineDef &d = MACHINES[idx];
    std::string rp = bestRomFor(d);
    if (rp.empty()) {
        // Switch identity, stop the old VM, and guide the user to the ROM help page.
        releaseVm();
        curMachine = &d;
        loadedRomName[0] = 0; loadedRomSize = 0; loadedRomBanks = 0; loadedRomHash = 0; romIdx = -1;
        saveConfig();
        goRomHelp(P_MDETAIL);
        return;
    }
    if (activateMachine(d, rp) == 0) {
        saveConfig();
        toast("SWITCHED: %.16s", d.name);
        st.menu.open = false;
    } else {
        toast("LOAD FAILED");
        goRomHelp(P_MDETAIL);
    }
}
static std::string tapeDir() {
    // Always a user-writable location: the deb installs its data dir read-only under /usr/share/APPLaunch.
    const char *e = getenv("POCKEMUL_ZERO_DATA");
    std::string base = (e && *e) ? e : homeDir() + "/.local/share/pockemul-zero";
    return base + "/tape";
}
static bool mkdirP(const std::string &p) {
    struct stat sb;
    if (stat(p.c_str(), &sb) == 0) return S_ISDIR(sb.st_mode);
    size_t sl = p.find_last_of('/');
    if (sl != std::string::npos && sl > 0) mkdirP(p.substr(0, sl));
    if (mkdir(p.c_str(), 0755) == 0) return true;
    return errno == EEXIST;
}
static void scanTapes() {
    tapes.clear();
    DIR *d = opendir(tapeDir().c_str());
    if (d) {
        struct dirent *de;
        while ((de = readdir(d))) {
            if (de->d_name[0] == '.') continue;
            size_t n = strlen(de->d_name);
            if (n > 4 && strcasecmp(de->d_name + n - 4, ".wav") == 0) tapes.push_back(tapeDir() + "/" + de->d_name);
        }
        closedir(d);
    }
    std::sort(tapes.begin(), tapes.end());
    if (tapeSel >= (int)tapes.size()) tapeSel = std::max(0, (int)tapes.size() - 1);
}
static void deviceAction(int delta) {
    (void)delta;
    char msg[64];
    switch (st.devSel) {
    case 0:
        st.menu.page = P_PAPER;
        st.paperScroll = 0;
        break;
    case 1: periph.printer.feed(); toast("PAPER FEED"); break;
    case 2: periph.printer.clearPaper(); st.paperScroll = 0; toast("PAPER CLEARED"); break;
    case 3:
        scanTapes();
        st.menu.page = P_TAPES;
        st.menu.sel = tapeSel;
        break;
    case 4:
        if (periph.tape.mode() == g850::Ce152::PLAY) { periph.tape.stop(); toast("TAPE STOP"); }
        else if (periph.tape.hasTape()) { periph.tape.play(); toast("TAPE PLAY"); }
        else toast("NO TAPE LOADED");
        break;
    case 5:
        if (periph.tape.mode() == g850::Ce152::RECORD) { periph.tape.stop(); toast("REC STOPPED"); }
        else {
            if (!mkdirP(tapeDir())) { toast("NO TAPE DIR"); break; }
            time_t tt = time(nullptr);
            struct tm tmv;
            localtime_r(&tt, &tmv);
            snprintf(msg, sizeof msg, "rec_%04d%02d%02d_%02d%02d%02d.wav", tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
                     tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
            std::string path = tapeDir() + "/" + msg;
            std::string err;
            if (periph.tape.recordWav(path, &err)) toast("REC: %.24s", msg);
            else toast("REC FAILED");
        }
        break;
    case 6: periph.tape.eject(); toast("TAPE EJECTED"); break;
    default:
        periph.printer.rmt_switch = !periph.printer.rmt_switch;
        toast("RMT: %s", periph.printer.rmt_switch ? "SEL1" : "ON");
        break;
    }
}
static void menuEsc() {
    if (!st.menu.open) return;
    if (st.menu.page == P_ROOT) { closeMenu(); return; }
    if (st.menu.page == P_QUIT) { st.menu.page = P_SYSTEM; st.menu.sel = 3; return; }
    if (st.menu.page == P_PAPER) { st.menu.page = P_DEVICES; st.menu.sel = 0; st.devSel = 0; return; }
    if (st.menu.page == P_TAPES) { st.menu.page = P_DEVICES; st.menu.sel = 3; st.devSel = 3; return; }
    if (st.menu.page == P_DEVICES) { st.menu.page = P_ROOT; st.menu.sel = 6; return; }
    if (st.menu.page == P_MCONFIRM) { st.menu.page = P_MDETAIL; st.menu.sel = st.menu.machPick; return; }
    if (st.menu.page == P_MDETAIL) { st.menu.page = P_MACH; st.menu.sel = st.menu.machPick; return; }
    if (st.menu.page == P_MROMHELP) { st.menu.page = st.machBack; st.menu.sel = st.menu.machPick; return; }
    st.menu.page = P_ROOT;
    st.menu.sel = 0;
}
static void applyThemeSel() {
    int sel = st.menu.sel;
    if (sel < 6) {
        if (st.theme != sel) { st.theme = sel; toast("THEME: %s", THEMES[sel].name); }
    } else {
        int pi = sel - 6;
        if (st.plastic != pi) { st.plastic = pi; rebuildBackground(); toast("FINISH: %s", PLASTICS[pi].name); }
    }
}
static void cycleThemeInGroup(int delta) {
    if (st.menu.sel < 6) {
        st.theme = ((st.theme + delta) % THEME_COUNT + THEME_COUNT) % THEME_COUNT;
        st.menu.sel = st.theme;
        toast("THEME: %s", THEMES[st.theme].name);
    } else {
        st.plastic = ((st.plastic + delta) % PLASTIC_COUNT + PLASTIC_COUNT) % PLASTIC_COUNT;
        st.menu.sel = 6 + st.plastic;
        rebuildBackground();
        toast("FINISH: %s", PLASTICS[st.plastic].name);
    }
}
static void displayToggle(int delta) {
    if (st.menu.sel == 0) {
        st.scale = ((st.scale + delta) % 3 + 3) % 3;
        rebuildBackground();
        toast("SCALE: %s", SCALE_LABELS[st.scale]);
    } else if (st.menu.sel == 1) {
        st.stripes = !st.stripes;
        toast("STRIPES: %s", st.stripes ? "ON" : "OFF");
    } else {
        st.grid = !st.grid;
        toast("GRID 10PX: %s", st.grid ? "ON" : "OFF");
    }
}
static void audioAction(int delta) {
    if (st.menu.sel == 0) {
        st.muted = !st.muted;
        toast("MUTE: %s", st.muted ? "ON" : "OFF");
    } else if (st.menu.sel == 1) {
        st.volume = std::min(10, std::max(0, st.volume + delta));
        toast("VOLUME: %d/10", st.volume);
    } else {
        st.beep = !st.beep;
        toast("BEEP: %s", st.beep ? "ON" : "OFF");
    }
}
static void screenshotAndToast(); // fwd
static void doSoftReset() {
    if (!machineReady || !vm) { toast("NO ROM"); return; }
    vm->releaseKeys();
    vm->reset();
    toast("SOFT RESET");
}
static void releaseAllKeys();
static void systemAction() {
    switch (st.menu.sel) {
    case 0: doSoftReset(); break;
    case 1: releaseAllKeys(); toast("KEY LOCKS RELEASED"); break;
    case 2: saveConfig(); toast("CONFIG SAVED"); break;
    default: st.menu.page = P_QUIT; st.menu.quitSel = 0; break;
    }
}
static void enterRootItem() {
    int p = ROOT_PAGES[st.menu.sel];
    st.menu.page = p;
    st.menu.tab = 0;
    if (p == P_MACH) {
        scanRoms(true);
        st.menu.sel = 0;
        for (int i = 0; i < MACHINE_COUNT; i++) if (&MACHINES[i] == curMachine) st.menu.sel = i;
        st.menu.machPick = st.menu.sel;
    } else if (p == P_THEME) {
        st.menu.sel = st.theme;
    } else if (p == P_SPEED) {
        st.menu.sel = st.speedIdx;
    } else if (p == P_DEVICES) {
        scanTapes();
        st.menu.sel = 0;
        st.devSel = 0;
    } else {
        st.menu.sel = 0;
    }
}
static bool g_running = true;

static int listSizeForPage(int page) {
    switch (page) {
    case P_ROOT: return 9;
    case P_MACH: return MACHINE_COUNT;
    case P_THEME: return 9;
    case P_DISPLAY: return 3;
    case P_SPEED: return 6;
    case P_AUDIO: return 3;
    case P_DEVICES: return DEV_ITEMS;
    case P_TAPES: return (int)tapes.size();
    case P_SYSTEM: return 4;
    default: return 1;
    }
}
static void menuMove(int dir) { // 0 up, 1 down, 2 left, 3 right
    if (!st.menu.open) return;
    auto &M = st.menu;
    int p = M.page;
    if (p == P_QUIT) {
        if (dir <= 1 || dir >= 2) M.quitSel = 1 - M.quitSel;
        return;
    }
    if (p == P_MDETAIL) {
        if (dir == 0) { M.sel = (M.sel - 1 + MACHINE_COUNT) % MACHINE_COUNT; M.machPick = M.sel; }
        else if (dir == 1) { M.sel = (M.sel + 1) % MACHINE_COUNT; M.machPick = M.sel; }
        return;
    }
    if (p == P_MCONFIRM) { if (dir <= 1 || dir >= 2) M.quitSel = 1 - M.quitSel; return; }
    if (p == P_PAPER) {
        if (dir == 0) st.paperScroll = std::max(0, st.paperScroll - 1);
        else if (dir == 1) st.paperScroll++;
        else if (dir == 2) st.paperScroll = std::max(0, st.paperScroll - 8);
        else st.paperScroll += 8;
        return;
    }
    int n = listSizeForPage(p);
    if (p == P_DEVICES) {
        if (dir <= 1) { if (n > 0) { M.sel = (M.sel + (dir == 0 ? n - 1 : 1)) % n; st.devSel = M.sel; } }
        else if (M.sel == 4 || M.sel == 7) deviceAction(dir == 2 ? -1 : 1);
        return;
    }
    if (dir == 0 && n > 0) { M.sel = (M.sel - 1 + n) % n; if (p == P_THEME) applyThemeSel(); }
    else if (dir == 1 && n > 0) { M.sel = (M.sel + 1) % n; if (p == P_THEME) applyThemeSel(); }
    else if (dir == 2) {
        if (p == P_THEME) cycleThemeInGroup(-1);
        else if (p == P_DISPLAY) displayToggle(-1);
        else if (p == P_KEYMAP) M.tab = (M.tab + 4) % 5;
        else if (p == P_SPEED) speedSet(st.speedIdx - 1);
        else if (p == P_AUDIO) audioAction(-1);
    } else if (dir == 3) {
        if (p == P_THEME) cycleThemeInGroup(1);
        else if (p == P_DISPLAY) displayToggle(1);
        else if (p == P_KEYMAP) M.tab = (M.tab + 1) % 5;
        else if (p == P_SPEED) speedSet(st.speedIdx + 1);
        else if (p == P_AUDIO) audioAction(1);
    }
}
static void menuEnter() {
    if (!st.menu.open) return;
    auto &M = st.menu;
    switch (M.page) {
    case P_ROOT: enterRootItem(); break;
    case P_MACH:
        if (M.sel >= 0 && M.sel < MACHINE_COUNT) {
            M.machPick = M.sel;
            M.page = P_MDETAIL;
        }
        break;
    case P_MDETAIL: {
        const MachineDef &d = MACHINES[M.machPick];
        if (!d.ported) { toast("SOON: NOT IN THIS BUILD"); break; }
        if (curMachine == &d && machineReady) { toast("ALREADY ACTIVE"); break; }
        M.quitSel = 1; // default focus = CANCEL
        M.page = P_MCONFIRM;
        break;
    }
    case P_MCONFIRM:
        if (M.quitSel == 0) confirmSwitch(M.machPick);
        else { M.page = P_MDETAIL; M.sel = M.machPick; }
        break;
    case P_MROMHELP:
        rescanForMachine();
        break;
    case P_THEME: applyThemeSel(); break;
    case P_DISPLAY: displayToggle(1); break;
    case P_SPEED:
        if (M.sel < 5) speedSet(M.sel);
        else togglePause();
        break;
    case P_AUDIO: audioAction(1); break;
    case P_DEVICES: st.devSel = M.sel; deviceAction(1); break;
    case P_TAPES: {
        if (M.sel >= 0 && M.sel < (int)tapes.size()) {
            std::string err;
            if (periph.tape.loadWav(tapes[M.sel], &err)) {
                tapeSel = M.sel;
                const char *base = strrchr(tapes[M.sel].c_str(), '/');
                toast("LOADED: %.20s", base ? base + 1 : tapes[M.sel].c_str());
                st.menu.page = P_DEVICES; st.menu.sel = 4; st.devSel = 4;
            } else {
                toast("LOAD FAIL: %.16s", err.c_str());
            }
        }
        break;
    }
    case P_SYSTEM: systemAction(); break;
    case P_QUIT:
        if (M.quitSel == 1) { closeMenu(); g_running = false; }
        else { M.page = P_SYSTEM; M.sel = 3; }
        break;
    default: break;
    }
}
static void menuKey(int code) {
    if (code == KEY_UP) menuMove(0);
    else if (code == KEY_DOWN) menuMove(1);
    else if (code == KEY_LEFT) menuMove(2);
    else if (code == KEY_RIGHT) menuMove(3);
    else if (code == KEY_ENTER || code == KEY_KPENTER) menuEnter();
    else if (code == KEY_ESC) menuEsc();
    else if (code == KEY_R && st.menu.page == P_MROMHELP) rescanForMachine();
}

// ----------------------------------------------------------------- rendering ----
static int batteryPercent() {
    static long long lastCheck = -100000;
    static int pct = -1;
    long long now = nowMs();
    if (now - lastCheck < 5000) return pct;
    lastCheck = now;
    pct = -1;
    DIR *d = opendir("/sys/class/power_supply");
    if (d) {
        struct dirent *de;
        while ((de = readdir(d))) {
            if (de->d_name[0] == '.') continue;
            std::string p = std::string("/sys/class/power_supply/") + de->d_name + "/capacity";
            FILE *f = fopen(p.c_str(), "r");
            if (f) {
                int v = -1;
                if (fscanf(f, "%d", &v) == 1 && v >= 0 && v <= 100) { pct = v; fclose(f); break; }
                fclose(f);
            }
        }
        closedir(d);
    }
    return pct;
}

static void drawMenuOverlay() {
    const Theme &T = THEMES[st.theme];
    auto &M = st.menu;
    blendRect(0, 23, 320, 124, rgb(5, 8, 11), 209);

    if (M.page == P_QUIT) {
        fillRect(50, 50, 220, 70, DIALOG_BG);
        frameRect(50, 50, 220, 70, T.accent);
        drawText("EXIT TO APPLAUNCH?", 64, 62, T.accent, 1);
        int bx[2] = {66, 178}, bw = 76, by = 88, bh = 18;
        for (int i = 0; i < 2; i++) {
            bool on = (M.quitSel == i);
            fillRect(bx[i], by, bw, bh, on ? T.accent : BTN_BG);
            frameRect(bx[i], by, bw, bh, on ? T.accent : T.dim);
            const char *lbl = i == 0 ? "NO" : "YES";
            drawText(lbl, bx[i] + iround((bw - textW(lbl, 1)) / 2.0), by + 6, on ? DARK_TEXT : UI_TEXT, 1);
        }
        return;
    }

    if (M.page == P_MCONFIRM) {
        const MachineDef &d = MACHINES[std::min(std::max(M.machPick, 0), MACHINE_COUNT - 1)];
        fillRect(36, 40, 248, 90, DIALOG_BG);
        frameRect(36, 40, 248, 90, T.accent);
        bool isCur = (curMachine == &d);
        drawText(isCur ? "REBOOT MACHINE" : "SWITCH MACHINE", 50, 50, T.accent, 1);
        drawText(d.name, 50, 64, UI_TEXT, 1);
        std::string rp;
        machState(d, &rp);
        const char *rb = strrchr(rp.c_str(), '/');
        rb = rb ? rb + 1 : rp.c_str();
        char rline[48];
        snprintf(rline, sizeof rline, "ROM: %.28s", rb[0] ? rb : "-");
        drawText(rline, 50, 76, UI_DIM, 1);
        drawText("RAM DATA WILL BE LOST.", 50, 88, UI_DIM, 1);
        int bx[2] = {60, 168}, bw = 88, by = 103, bh = 16;
        for (int i = 0; i < 2; i++) {
            bool on = (M.quitSel == i);
            fillRect(bx[i], by, bw, bh, on ? T.accent : BTN_BG);
            frameRect(bx[i], by, bw, bh, on ? T.accent : T.dim);
            const char *lbl = i == 0 ? "OK" : "CANCEL";
            drawText(lbl, bx[i] + iround((bw - textW(lbl, 1)) / 2.0), by + 5, on ? DARK_TEXT : UI_TEXT, 1);
        }
        return;
    }

    fillRect(6, 26, 308, 118, PANEL_BG);
    frameRect(6, 26, 308, 118, T.dim);

    if (M.page == P_ROOT) {
        for (int k = 0; k < 9; k++) {
            int iy = 30 + k * 12;
            if (k == M.sel) {
                fillRect(10, iy - 2, 110, 11, T.accent);
                drawText(ROOT_ITEMS[k], 14, iy, DARK_TEXT, 1);
            } else {
                drawText(ROOT_ITEMS[k], 14, iy, UI_TEXT, 1);
            }
        }
        fillRect(124, 30, 1, 110, T.dim);
        drawText(ROOT_ITEMS[M.sel], 130, 32, T.accent, 1);
        const char *const *lines = ROOT_DETAIL[M.sel];
        for (int li = 0; li < 8 && lines[li]; li++) drawText(lines[li], 130, 48 + li * 11, UI_TEXT, 1);
        return;
    }

    if (M.page == P_MACH) {
        drawText("MACHINE", 12, 32, T.accent, 1);
        int ported = 0;
        for (int i = 0; i < MACHINE_COUNT; i++) if (MACHINES[i].ported) ported++;
        char cnt[24];
        snprintf(cnt, sizeof cnt, "%d PORTED", ported);
        drawRight(cnt, 306, 32, UI_DIM, 1);
        fillRect(10, 42, 300, 1, T.dim);
        for (int i = 0; i < MACHINE_COUNT; i++) {
            const MachineDef &d = MACHINES[i];
            int ry = 50 + i * 13;
            bool sel = (i == M.sel);
            if (sel) fillRect(10, ry - 3, 300, 12, T.accent);
            RGB c1 = sel ? DARK_TEXT : UI_TEXT;
            drawText(d.name, 14, ry, c1, 1);
            drawText(d.cpu, 146, ry, sel ? DARK_TEXT : UI_DIM, 1);
            int stt = machState(d);
            RGB sc = sel ? DARK_TEXT : (stt == MS_SOON ? MS_OFF : (stt == MS_NOROM ? MS_WARN : MS_OK));
            drawRight(machStateLabel(stt), 306, ry, sc, 1);
        }
        return;
    }

    if (M.page == P_MDETAIL) {
        const MachineDef &d = MACHINES[std::min(std::max(M.sel, 0), MACHINE_COUNT - 1)];
        drawText("MACHINE DETAIL", 12, 32, T.accent, 1);
        drawRight(d.brand, 306, 32, UI_DIM, 1);
        fillRect(10, 42, 300, 1, T.dim);
        std::string rp;
        int stt = machState(d, &rp);
        drawText(d.name, 14, 48, UI_TEXT, 1);
        drawRight(machStateLabel(stt), 306, 48, stt == MS_SOON ? MS_OFF : (stt == MS_NOROM ? MS_WARN : MS_OK), 1);
        char l1[64];
        snprintf(l1, sizeof l1, "CPU %s  LCD %s", d.cpu, d.lcd);
        drawText(l1, 14, 61, UI_DIM, 1);
        snprintf(l1, sizeof l1, "ROM %s", d.romFile);
        drawText(l1, 14, 72, UI_DIM, 1);
        drawText(d.romInfo, 14, 83, UI_DIM, 1);
        drawText(d.d1, 14, 97, UI_TEXT, 1);
        drawText(d.d2, 14, 108, UI_TEXT, 1);
        if (stt == MS_SOON) drawText("PLANNED - NOT IN THIS BUILD", 14, 126, MS_OFF, 1);
        else {
            const char *rb = strrchr(rp.c_str(), '/');
            rb = rb ? rb + 1 : rp.c_str();
            char l2[64];
            snprintf(l2, sizeof l2, "IMG %.28s", rb[0] ? rb : "(NONE)");
            drawText(l2, 14, 126, UI_DIM, 1);
        }
        return;
    }

    if (M.page == P_MROMHELP) {
        const MachineDef &d = MACHINES[std::min(std::max(M.machPick, 0), MACHINE_COUNT - 1)];
        char hdr[48];
        snprintf(hdr, sizeof hdr, "%s - ROM NOT FOUND", d.name);
        drawText(hdr, 12, 32, T.accent, 1);
        fillRect(10, 42, 300, 1, T.dim);
        char l1[72];
        snprintf(l1, sizeof l1, "CPU %s  LCD %s", d.cpu, d.lcd);
        drawText(l1, 14, 48, UI_DIM, 1);
        snprintf(l1, sizeof l1, "FILE %s", d.romFile);
        drawText(l1, 14, 60, UI_TEXT, 1);
        snprintf(l1, sizeof l1, "SIZE %s", d.romInfo);
        drawText(l1, 14, 72, UI_TEXT, 1);
        drawText("PUT FILE IN:", 14, 88, UI_DIM, 1);
        drawText(" ~/.local/share/pockemul-zero/", 14, 99, UI_TEXT, 1);
        drawText(" /media/*/ (SD CARD)", 14, 110, UI_TEXT, 1);
        drawText("R: RESCAN ROMS", 14, 126, UI_DIM, 1);
        return;
    }

    if (M.page == P_THEME) {
        drawText("THEME", 12, 32, T.accent, 1);
        fillRect(10, 42, 300, 1, T.dim);
        drawText("SCREEN THEME", 12, 46, UI_DIM, 1);
        for (int ti = 0; ti < 6; ti++) {
            int ty = 58 + ti * 11;
            bool sel = (M.sel == ti);
            if (sel) fillRect(10, ty - 2, 148, 11, T.accent);
            fillRect(13, ty + 1, 6, 6, THEMES[ti].swatch);
            drawText(THEMES[ti].name, 24, ty, sel ? DARK_TEXT : UI_TEXT, 1);
        }
        drawText("PLASTIC FINISH", 166, 46, UI_DIM, 1);
        for (int pj = 0; pj < 3; pj++) {
            int py = 58 + pj * 14;
            bool sel = (M.sel == 6 + pj);
            if (sel) fillRect(162, py - 3, 146, 12, T.accent);
            fillRect(166, py + 1, 6, 6, PLASTICS[pj].swatch);
            drawText(PLASTICS[pj].name, 177, py, sel ? DARK_TEXT : UI_TEXT, 1);
        }
        return;
    }

    if (M.page == P_DISPLAY) {
        drawText("DISPLAY", 12, 32, T.accent, 1);
        fillRect(10, 42, 300, 1, T.dim);
        const char *labels[3] = {"LCD SCALE", "LCD STRIPES", "GRID 10PX"};
        const char *vals[3] = {SCALE_LABELS[st.scale], st.stripes ? "ON" : "OFF", st.grid ? "ON" : "OFF"};
        for (int di = 0; di < 3; di++) {
            int dy = 52 + di * 18;
            bool sel = (M.sel == di);
            if (sel) fillRect(10, dy - 3, 300, 13, T.accent);
            drawText(labels[di], 14, dy, sel ? DARK_TEXT : UI_TEXT, 1);
            drawRight(vals[di], 306, dy, sel ? DARK_TEXT : T.accent, 1);
        }
        char vg[48];
        snprintf(vg, sizeof vg, "VIEWPORT: %s", SCALE_GEOM[st.scale]);
        drawText(vg, 12, 114, UI_DIM, 1);
        drawText("L/R OR OK: CHANGE   ESC: BACK", 12, 126, UI_DIM, 1);
        return;
    }

    if (M.page == P_KEYMAP) {
        drawText("KEYMAP", 12, 32, T.accent, 1);
        fillRect(10, 42, 300, 1, T.dim);
        int tx = 12;
        for (int t = 0; t < 5; t++) {
            int tw = textW(KEYMAP_TABS[t], 1) + 8;
            bool act = (M.tab == t);
            fillRect(tx, 46, tw, 11, act ? T.accent : BTN_BG);
            frameRect(tx, 46, tw, 11, act ? T.accent : T.dim);
            drawText(KEYMAP_TABS[t], tx + 4, 48, act ? DARK_TEXT : UI_TEXT, 1);
            tx += tw + 4;
        }
        const char *const *kl = KEYMAP_TEXT[M.tab];
        for (int q = 0; q < 8 && kl[q]; q++) drawText(kl[q], 12, 64 + q * 11, UI_TEXT, 1);
        return;
    }

    if (M.page == P_SPEED) {
        drawText("SPEED", 12, 32, T.accent, 1);
        fillRect(10, 42, 300, 1, T.dim);
        for (int s = 0; s < 6; s++) {
            int sy = 52 + s * 12;
            bool sel = (M.sel == s);
            if (sel) fillRect(10, sy - 2, 300, 11, T.accent);
            char lab[40];
            if (s < 5) snprintf(lab, sizeof lab, "%s", SPEED_LABELS[s]);
            else snprintf(lab, sizeof lab, "PAUSE  %s", st.paused ? "ON" : "OFF");
            drawText(lab, 14, sy, sel ? DARK_TEXT : UI_TEXT, 1);
            if (s < 5 && s == st.speedIdx) drawText("*", 300, sy, sel ? DARK_TEXT : T.accent, 1);
        }
        return;
    }

    if (M.page == P_AUDIO) {
        drawText("AUDIO", 12, 32, T.accent, 1);
        fillRect(10, 42, 300, 1, T.dim);
        const char *al[3] = {"MUTE", "VOLUME", "BEEP SOUND"};
        char av[3][16];
        snprintf(av[0], 16, "%s", st.muted ? "ON" : "OFF");
        snprintf(av[1], 16, "%d/10", st.volume);
        snprintf(av[2], 16, "%s", st.beep ? "ON" : "OFF");
        for (int a = 0; a < 3; a++) {
            int ay = 56 + a * 18;
            bool sel = (M.sel == a);
            if (sel) fillRect(10, ay - 3, 300, 13, T.accent);
            drawText(al[a], 14, ay, sel ? DARK_TEXT : UI_TEXT, 1);
            drawRight(av[a], 306, ay, sel ? DARK_TEXT : T.accent, 1);
        }
        drawText("ALSA OUTPUT: RESERVED FOR M4", 12, 120, UI_DIM, 1);
        return;
    }

    if (M.page == P_DEVICES) {
        drawText("DEVICES", 12, 30, T.accent, 1);
        char pst[16];
        snprintf(pst, sizeof pst, "CE-126P %s", periph.printer.step() || periph.printer.bytesPrinted() ? "READY" : "IDLE");
        drawRight(pst, 306, 30, UI_DIM, 1);
        fillRect(10, 40, 300, 1, T.dim);
        for (int i = 0; i < DEV_ITEMS; i++) {
            int y = 47 + i * 11;
            bool sel = (M.sel == i);
            if (sel) fillRect(10, y - 2, 300, 11, T.accent);
            RGB c = sel ? DARK_TEXT : UI_TEXT;
            drawText(DEV_LABELS[i], 14, y, c, 1);
            char val[28] = "";
            switch (i) {
            case 0: snprintf(val, sizeof val, "%d BYTE%s", (int)periph.printer.bytesPrinted(), periph.printer.bytesPrinted() == 1 ? "" : "S"); break;
            case 3: snprintf(val, sizeof val, "%d WAV", (int)tapes.size()); break;
            case 4:
                snprintf(val, sizeof val, "%s", periph.tape.mode() == g850::Ce152::PLAY ? "PLAYING" : (periph.tape.hasTape() ? "STOP" : "NO TAPE"));
                break;
            case 5: snprintf(val, sizeof val, "%s", periph.tape.mode() == g850::Ce152::RECORD ? "RECORDING" : "NEW WAV"); break;
            case 6: snprintf(val, sizeof val, "%s", periph.tape.hasTape() ? periph.tape.name().c_str() : "-"); break;
            case 7: snprintf(val, sizeof val, "RMT %s", periph.printer.rmt_switch ? "SEL1" : "ON"); break;
            default: break;
            }
            if (val[0]) drawRight(val, 306, y, sel ? DARK_TEXT : T.accent, 1);
        }
        return;
    }

    if (M.page == P_PAPER) {
        drawText("CE-126P PAPER", 12, 30, T.accent, 1);
        fillRect(10, 40, 300, 1, T.dim);
        // split printer text into lines at CR
        std::vector<std::string> lines(1);
        for (unsigned char ch : periph.printer.text) {
            if (ch == 0x0d) lines.push_back(std::string());
            else if (ch >= 0x20 && ch < 0x7f) lines.back().push_back((char)ch);
        }
        if (lines.size() > 1 && lines.back().empty()) lines.pop_back();
        const int showLines = 10, rowH = 9, colW = 6, left = 14, top = 45;
        int maxScroll = std::max(0, (int)lines.size() - showLines);
        if (st.paperScroll > maxScroll) st.paperScroll = maxScroll;
        if (st.paperScroll < 0) st.paperScroll = 0;
        if (periph.printer.text.empty()) {
            drawText("PAPER IS EMPTY", 14, 60, UI_DIM, 1);
            drawText("RUN LPRINT IN BASIC", 14, 74, UI_TEXT, 1);
        }
        for (int li = 0; li < showLines && st.paperScroll + li < (int)lines.size(); li++) {
            const std::string &ln = lines[st.paperScroll + li];
            int y = top + li * rowH;
            for (int ci = 0; ci < (int)ln.size() && ci < 48; ci++) {
                unsigned char ch = (unsigned char)ln[ci];
                if (ch < 0x20) ch = '?';
                const g850::Ce126Glyph &gl = g850::kCe126Font[ch];
                int x = left + ci * colW;
                for (int r = 0; r < 7; r++) {
                    uint8_t row = gl.row[r];
                    if (!row) continue;
                    for (int c = 0; c < 5; c++)
                        if (row & (1u << c)) px(x + c, y + r, T.lcdFg);
                }
            }
        }
        char sb[32];
        snprintf(sb, sizeof sb, "LINE %d/%d  %d BYTES", st.paperScroll + 1, (int)std::max<size_t>(1, lines.size()),
                 (int)periph.printer.bytesPrinted());
        drawText(sb, 12, 140, UI_DIM, 1);
        return;
    }

    if (M.page == P_TAPES) {
        drawText("TAPE FILES (.WAV)", 12, 30, T.accent, 1);
        fillRect(10, 40, 300, 1, T.dim);
        int n = (int)tapes.size();
        if (n == 0) {
            drawText("NO TAPE FILES", 14, 56, T.accent, 1);
            drawText("RECORD A NEW TAPE FROM", 14, 72, UI_DIM, 1);
            drawText("DEVICES > TAPE RECORD", 14, 84, UI_TEXT, 1);
            drawText("DIR: ~/.local/share/pockemul-zero/tape", 14, 104, UI_DIM, 1);
        } else {
            int show = std::min(n, 6);
            int first = 0;
            if (M.sel >= show) first = M.sel - show + 1;
            for (int r = 0; r < show && first + r < n; r++) {
                int idx = first + r;
                int y = 48 + r * 13;
                bool sel = (idx == M.sel);
                if (sel) fillRect(10, y - 2, 300, 12, T.accent);
                const char *base = strrchr(tapes[idx].c_str(), '/');
                drawText(base ? base + 1 : tapes[idx].c_str(), 14, y, sel ? DARK_TEXT : UI_TEXT, 1);
            }
            drawText("ENTER: LOAD TAPE (THEN PLAY)", 14, 130, UI_DIM, 1);
        }
        return;
    }

    if (M.page == P_SYSTEM) {
        drawText("SYSTEM", 12, 32, T.accent, 1);
        fillRect(10, 42, 300, 1, T.dim);
        const char *sl[4] = {"SOFT RESET (HOT)", "RELEASE KEY LOCKS", "SAVE CONFIG", "EXIT TO APPLAUNCH"};
        for (int y2 = 0; y2 < 4; y2++) {
            int yy = 52 + y2 * 14;
            bool sel = (M.sel == y2);
            if (sel) fillRect(10, yy - 2, 300, 12, T.accent);
            drawText(sl[y2], 14, yy, sel ? DARK_TEXT : UI_TEXT, 1);
        }
        return;
    }

    if (M.page == P_ABOUT) {
        drawText("ABOUT", 12, 32, T.accent, 1);
        fillRect(10, 42, 300, 1, T.dim);
        char l1[48], l2[48], l3[48], l4[48];
        if (machineReady) {
            snprintf(l1, sizeof l1, "FW " PZ_FW_VERSION " POCKEMUL-ZERO");
            snprintf(l2, sizeof l2, "ROM: %s  %ldKB %d BANKS", loadedRomName, loadedRomSize / 1024, loadedRomBanks);
            snprintf(l3, sizeof l3, "ROM CHECK: %08X", (unsigned)loadedRomHash);
        } else {
            snprintf(l1, sizeof l1, "FW " PZ_FW_VERSION " POCKEMUL-ZERO");
            snprintf(l2, sizeof l2, "ROM: NONE LOADED");
            snprintf(l3, sizeof l3, "ROM CHECK: --------");
        }
        int mv = batteryPercent();
        char bbuf[8];
        if (mv >= 0) snprintf(bbuf, sizeof bbuf, "%d%%", mv);
        else snprintf(bbuf, sizeof bbuf, "--");
        snprintf(l4, sizeof l4, "SPEED: %s  FPS: %.0f  BAT: %s", st.paused ? "PAUSE" : SPEED_VALUE[st.speedIdx], st.fps, bbuf);
        const char *AL[8] = {"POCKEMUL G850V PORT - CARDPUTER ZERO", l1, l2, l3, "HOST: CM0 RP3A0 A53X4 512MB",
                             "SCREEN: 320X170 FBDEV RGB565", l4, "CORE: POCKEMUL PORT  LICENSE: GPL-2.0+"};
        for (int z = 0; z < 8; z++) drawText(AL[z], 12, 46 + z * 11, z == 0 ? T.accent : UI_TEXT, 1);
        return;
    }
}

static const char *menuLegend() {
    switch (st.menu.page) {
    case P_KEYMAP: return MENU_LEGEND_KEYMAP;
    case P_QUIT: return MENU_LEGEND_QUIT;
    case P_ABOUT: return MENU_LEGEND_ABOUT;
    case P_MACH: return "UP/DOWN MOVE  OK DETAILS  ESC BACK";
    case P_MCONFIRM: return "L/R CHOOSE  OK CONFIRM  ESC CANCEL";
    case P_MDETAIL: {
        if (st.menu.sel >= 0 && st.menu.sel < MACHINE_COUNT && !MACHINES[st.menu.sel].ported)
            return "PLANNED - READ ONLY  UP/DOWN  ESC BACK";
        return "ENTER SWITCH  UP/DOWN MOVE  ESC BACK";
    }
    case P_MROMHELP: return "R RESCAN   ESC BACK";
    case P_PAPER: return "UP/DOWN SCROLL  L/R PAGE  ESC BACK";
    default: return MENU_LEGEND_LIST;
    }
}

static void drawLcd(const Theme &T, const Geo &g) {
    fillRect(g.lx, g.ly, g.lw, g.lh, T.lcdBg);
    if (machineReady && vm) {
        int w = std::min(240, vm->width()), h = std::min(64, vm->height());
        if (w < 1 || h < 1) return;
        vm->pixels(lcdDots);
        static int xs[240], ws[240], ys[64], hs[64];
        // All scale modes are pixel-exact integer scales (1:1 LCD dots):
        //   FIT  = largest integer scale inside the bezel viewport
        //   WIDE = largest integer scale across the full 320 px width
        //   1:1  = native dot-for-dot (sc = 1) in a panel sized to the LCD
        int sc = (st.scale == 2) ? 1 : pixelExactScale(g.lw, g.lh, w, h);
        int ox = g.lx + (g.lw - w * sc) / 2;
        int oy = g.ly + (g.lh - h * sc) / 2;
        for (int dx = 0; dx < w; dx++) { xs[dx] = ox + dx * sc; ws[dx] = sc; }
        for (int dy = 0; dy < h; dy++) { ys[dy] = oy + dy * sc; hs[dy] = sc; }
        for (int dy = 0; dy < h; dy++) {
            const uint8_t *row = lcdDots + dy * w;
            for (int dx = 0; dx < w; dx++) {
                if (row[dx]) fillRect(xs[dx], ys[dy], ws[dx], hs[dy], T.lcdFg);
            }
        }
        if (st.stripes) {
            for (int y = g.ly; y < g.ly + g.lh; y += 2) darkenRect(g.lx, y, g.lw, 1, 225);
            for (int dx = 0; dx < w; dx++) darkenRect(xs[dx], g.ly, 1, g.lh, 240);
        }
    } else {
        char l1[40];
        const char *nm = curMachine ? curMachine->name : "G850V";
        snprintf(l1, sizeof l1, "NO ROM: %s", nm);
        drawText(l1, g.lx + iround((g.lw - textW(l1, 2)) / 2.0), g.ly + g.lh / 2 - 24, T.lcdFg, 2);
        const char *l2 = "CTRL+L: SELECT MACHINE";
        const char *l3 = "CTRL+ENTER: MENU";
        drawText(l2, g.lx + iround((g.lw - textW(l2, 1)) / 2.0), g.ly + g.lh / 2 + 4, T.lcdFg, 1);
        drawText(l3, g.lx + iround((g.lw - textW(l3, 1)) / 2.0), g.ly + g.lh / 2 + 18, T.lcdFg, 1);
        if (st.stripes) {
            for (int y = g.ly; y < g.ly + g.lh; y += 2) darkenRect(g.lx, y, g.lw, 1, 225);
        }
    }
}

static void draw() {
    const Theme &T = THEMES[st.theme];
    const Plastic &P = PLASTICS[st.plastic];
    {
        int nw = 0, nh = 0;
        nativeLcdDims(nw, nh);
        if (g_bgScale != st.scale || g_bgPlastic != st.plastic || g_bgLcdW != nw || g_bgLcdH != nh)
            rebuildBackground();
    }
    Geo G = currentGeo();
    long long now = nowMs();

    memcpy(fb, bgPanel.data(), sizeof(RGB) * W * H);

    // top HUD
    const char *tag = (curMachine && machineReady) ? curMachine->tag : (g_noRom ? "ZERO" : "ZERO");
    fillRect(6, 9, 5, 5, 0x0b0c0e);
    fillRect(7, 10, 3, 3, T.accent);
    drawText(tag, 14, 7, P.ink, 1);
    int chipX = 14 + (int)strlen(tag) * 6 + 4;
    fillRect(chipX, 3, 35, 16, T.chipBg);
    frameRect(chipX, 3, 35, 16, T.dim);
    drawText("BASIC", chipX + 3, 7, T.lcdFg, 1);

    char clockS[8] = "21:42", batS[8] = "--";
    time_t tt = time(nullptr);
    struct tm tmv;
    localtime_r(&tt, &tmv);
    snprintf(clockS, sizeof clockS, "%02d:%02d", tmv.tm_hour, tmv.tm_min);
    int bat = batteryPercent();
    if (bat >= 0) snprintf(batS, sizeof batS, "%d%%", bat);
    const char *spTxt = st.paused ? "PAUSE" : SPEED_VALUE[st.speedIdx];
    int rx = drawRight(clockS, 313, 7, P.ink, 1);
    rx = drawRight(batS, rx - 6, 7, P.ink, 1);
    drawRight(spTxt, rx - 6, 7, P.ink, 1);

    const char *centerLabel = nullptr;
    if (st.menu.open) centerLabel = "MENU";
    else {
        int ly = curLayer();
        if (ly == 1) centerLabel = "SYM";
        else if (ly == 2) centerLabel = "FN";
        else if (ly == 3) centerLabel = "ALT";
        else if (ly == 4) centerLabel = "CTRL";
    }
    if (centerLabel) {
        int ctw = textW(centerLabel, 1) + 8;
        int ccx = iround((W - ctw) / 2.0);
        fillRect(ccx, 3, ctw, 16, T.accent);
        drawText(centerLabel, ccx + 4, 7, DARK_TEXT, 1);
    }

    drawLcd(T, G);

    if (st.menu.open) drawMenuOverlay();

    // bottom legend
    const char *legend;
    if (st.menu.open) legend = menuLegend();
    else legend = LEGENDS[curLayer()];
    drawText(legend, 6, 155, P.ink, 1);

    // Esc hold progress bar
    if (st.escProgress >= 0 && st.escProgress <= 100) {
        frameRect(122, 162, 76, 5, P.ink);
        int w = (72 * st.escProgress) / 100;
        if (w > 0) fillRect(124, 164, w, 1, T.accent);
    }

    // toast
    if (st.toastMsg[0] && now < st.toastUntil) {
        int tw = textW(st.toastMsg, 1) + 10;
        int tx = iround((W - tw) / 2.0);
        fillRect(tx, 136, tw, 11, DIALOG_BG);
        frameRect(tx, 136, tw, 11, T.accent);
        drawText(st.toastMsg, tx + 5, 138, T.accent, 1);
    }

    if (st.grid) {
        for (int gx = 0; gx < 320; gx += 10) blendRect(gx, 0, 1, 170, rgb(77, 215, 255), 46);
        for (int gy = 0; gy < 170; gy += 10) blendRect(0, gy, 320, 1, rgb(77, 215, 255), 46);
    }
}

// ----------------------------------------------------------------- png / ppm ----
static uint32_t crc32buf(const uint8_t *buf, size_t len, uint32_t crc = 0xFFFFFFFFu) {
    static uint32_t tbl[256];
    static bool init = false;
    if (!init) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            tbl[i] = c;
        }
        init = true;
    }
    for (size_t i = 0; i < len; i++) crc = tbl[(crc ^ buf[i]) & 0xFF] ^ (crc >> 8);
    return crc;
}
static uint32_t adler32buf(const uint8_t *buf, size_t len) {
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < len; i++) { a = (a + buf[i]) % 65521; b = (b + a) % 65521; }
    return (b << 16) | a;
}
static void putBE32(std::vector<uint8_t> &v, uint32_t x) {
    v.push_back((x >> 24) & 0xFF); v.push_back((x >> 16) & 0xFF); v.push_back((x >> 8) & 0xFF); v.push_back(x & 0xFF);
}
static void putChunk(std::vector<uint8_t> &out, const char *type, const std::vector<uint8_t> &data) {
    putBE32(out, (uint32_t)data.size());
    size_t start = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data.begin(), data.end());
    uint32_t crc = crc32buf(out.data() + start, out.size() - start) ^ 0xFFFFFFFFu;
    putBE32(out, crc);
}
static bool writePng(const char *path, const RGB *buf, int w, int h) {
    std::vector<uint8_t> raw;
    raw.reserve((w * 3 + 1) * h);
    for (int y = 0; y < h; y++) {
        raw.push_back(0);
        for (int x = 0; x < w; x++) {
            RGB c = buf[y * w + x];
            raw.push_back(R(c)); raw.push_back(G(c)); raw.push_back(B(c));
        }
    }
    // zlib stream with stored deflate blocks
    std::vector<uint8_t> z;
    z.push_back(0x78); z.push_back(0x01);
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t n = std::min<size_t>(65535, raw.size() - pos);
        bool last = (pos + n >= raw.size());
        z.push_back(last ? 1 : 0);
        z.push_back(n & 0xFF); z.push_back((n >> 8) & 0xFF);
        z.push_back(~n & 0xFF); z.push_back((~n >> 8) & 0xFF);
        z.insert(z.end(), raw.begin() + pos, raw.begin() + pos + n);
        pos += n;
    }
    uint32_t ad = adler32buf(raw.data(), raw.size());
    putBE32(z, ad);

    std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    std::vector<uint8_t> ihdr;
    putBE32(ihdr, w); putBE32(ihdr, h);
    ihdr.push_back(8); ihdr.push_back(2); ihdr.push_back(0); ihdr.push_back(0); ihdr.push_back(0);
    putChunk(png, "IHDR", ihdr);
    putChunk(png, "IDAT", z);
    putChunk(png, "IEND", {});
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    fwrite(png.data(), 1, png.size(), f);
    fclose(f);
    return true;
}
static bool writePpm(const char *path, const RGB *buf, int w, int h) {
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int i = 0; i < w * h; i++) {
        fputc(R(buf[i]), f); fputc(G(buf[i]), f); fputc(B(buf[i]), f);
    }
    fclose(f);
    return true;
}
static bool writeImage(const char *path, const RGB *buf, int w, int h) {
    const char *dot = strrchr(path, '.');
    if (dot && !strcasecmp(dot, ".ppm")) return writePpm(path, buf, w, h);
    return writePng(path, buf, w, h);
}

static void screenshotAndToast() {
    std::string dir = homeDir() + "/Pictures/g850";
    mkdir((homeDir() + "/Pictures").c_str(), 0755);
    mkdir(dir.c_str(), 0755);
    time_t tt = time(nullptr);
    struct tm tmv;
    localtime_r(&tt, &tmv);
    char fn[512];
    snprintf(fn, sizeof fn, "%s/shot_%04d%02d%02d_%02d%02d%02d.png", dir.c_str(), tmv.tm_year + 1900, tmv.tm_mon + 1,
             tmv.tm_mday, tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
    draw();
    if (writePng(fn, fb, W, H)) toast("SHOT SAVED");
    else toast("SHOT FAILED");
}

// ----------------------------------------------------------------- framebuffer ----
static int fbFd = -1;
static uint8_t *fbMem = nullptr;
static size_t fbMemLen = 0;
static int fbBpp = 16;
static int fbStride = 640;
static int fbRoff = 11, fbRlen = 5, fbGoff = 5, fbGlen = 6, fbBoff = 0, fbBlen = 5;

static int openFramebuffer(const std::string &arg) {
    std::string dev;
    if (arg != "auto") {
        dev = arg;
    } else {
        const char *envfb = getenv("VT_FB");
        if (envfb && *envfb) dev = envfb;
    }
    if (dev.empty()) {
        // 1) /proc/fb: prefer panel-like drivers (st7789 / mipi / panel / dbid)
        std::vector<std::string> pref, others;
        FILE *pf = fopen("/proc/fb", "r");
        if (pf) {
            char line[256];
            while (fgets(line, sizeof line, pf)) {
                int idx = -1;
                char name[200] = "";
                if (sscanf(line, "%d %199s", &idx, name) == 2) {
                    std::string low = name;
                    for (auto &c : low) c = (char)tolower((unsigned char)c);
                    std::string path = "/dev/fb" + std::to_string(idx);
                    if (low.find("st7789") != std::string::npos || low.find("mipi") != std::string::npos ||
                        low.find("panel") != std::string::npos || low.find("dbid") != std::string::npos)
                        pref.push_back(path);
                    else
                        others.push_back(path);
                }
            }
            fclose(pf);
        }
        // 2) remaining /dev/fb*
        DIR *d = opendir("/dev");
        if (d) {
            struct dirent *de;
            while ((de = readdir(d))) {
                if (strncmp(de->d_name, "fb", 2) == 0) {
                    std::string path = std::string("/dev/") + de->d_name;
                    if (std::find(pref.begin(), pref.end(), path) == pref.end() && std::find(others.begin(), others.end(), path) == others.end())
                        others.push_back(path);
                }
            }
            closedir(d);
        }
        // 3) first candidate whose geometry is 320x170; remember first openable as fallback
        std::string fallback;
        std::vector<std::string> all = pref;
        all.insert(all.end(), others.begin(), others.end());
        for (auto &p : all) {
            int fd = open(p.c_str(), O_RDWR);
            if (fd < 0) continue;
            struct fb_var_screeninfo v;
            bool ok = (ioctl(fd, FBIOGET_VSCREENINFO, &v) == 0 && v.xres == W && v.yres == H);
            close(fd);
            if (fallback.empty()) fallback = p;
            if (ok) { dev = p; break; }
        }
        if (dev.empty()) dev = fallback;
    }
    fbFd = open(dev.c_str(), O_RDWR);
    if (fbFd < 0) { perror("fb open"); return -1; }
    struct fb_var_screeninfo v;
    struct fb_fix_screeninfo f;
    if (ioctl(fbFd, FBIOGET_VSCREENINFO, &v) != 0 || ioctl(fbFd, FBIOGET_FSCREENINFO, &f) != 0) { perror("fb ioctl"); return -1; }
    printf("[fb] %s %ux%u bpp=%u stride=%u\n", dev.c_str(), v.xres, v.yres, v.bits_per_pixel, f.line_length);
    if (v.xres != W || v.yres != H) { fprintf(stderr, "[fb] unexpected size %ux%u\n", v.xres, v.yres); }
    fbBpp = v.bits_per_pixel;
    fbStride = f.line_length ? f.line_length : (int)v.xres * (fbBpp / 8);
    fbRoff = v.red.offset; fbRlen = v.red.length;
    fbGoff = v.green.offset; fbGlen = v.green.length;
    fbBoff = v.blue.offset; fbBlen = v.blue.length;
    fbMemLen = f.smem_len;
    fbMem = (uint8_t *)mmap(nullptr, fbMemLen, PROT_READ | PROT_WRITE, MAP_SHARED, fbFd, 0);
    if (fbMem == MAP_FAILED) { perror("mmap"); fbMem = nullptr; return -1; }
    return 0;
}
static inline uint32_t packFb(RGB c) {
    uint32_t r = (uint32_t)(R(c) * ((1 << fbRlen) - 1) / 255);
    uint32_t g = (uint32_t)(G(c) * ((1 << fbGlen) - 1) / 255);
    uint32_t b = (uint32_t)(B(c) * ((1 << fbBlen) - 1) / 255);
    return (r << fbRoff) | (g << fbGoff) | (b << fbBoff);
}
static void presentFb() {
    if (!fbMem) return;
    if (fbBpp == 16) {
        for (int y = 0; y < H; y++) {
            uint16_t *row = (uint16_t *)(fbMem + (size_t)y * fbStride);
            const RGB *src = fb + y * W;
            for (int x = 0; x < W; x++) row[x] = (uint16_t)packFb(src[x]);
        }
    } else if (fbBpp == 32) {
        for (int y = 0; y < H; y++) {
            uint32_t *row = (uint32_t *)(fbMem + (size_t)y * fbStride);
            const RGB *src = fb + y * W;
            for (int x = 0; x < W; x++) row[x] = packFb(src[x]);
        }
    } else if (fbBpp == 24) {
        for (int y = 0; y < H; y++) {
            uint8_t *row = fbMem + (size_t)y * fbStride;
            const RGB *src = fb + y * W;
            for (int x = 0; x < W; x++) {
                uint32_t v = packFb(src[x]);
                row[x * 3] = v & 0xFF; row[x * 3 + 1] = (v >> 8) & 0xFF; row[x * 3 + 2] = (v >> 16) & 0xFF;
            }
        }
    }
}

// ----------------------------------------------------------------- input ----
bool g_ctrlDown = false, g_altDown = false, g_symDown = false;
static bool g_shiftDown = false;
static int symShiftWraps = 0;
static bool symWrapped[KEY_MAX + 1];
static int evFd = -1;
static int downMap[KEY_MAX + 1];
struct PendingRelease { int gk; long long at; };
static std::vector<PendingRelease> pending;

static bool escHeld = false, escConsumed = false;
static long long escDownMs = 0;

static const int LETTER_GK[26] = {
    g850::Machine::GK_A, g850::Machine::GK_B, g850::Machine::GK_C, g850::Machine::GK_D, g850::Machine::GK_E,
    g850::Machine::GK_F, g850::Machine::GK_G, g850::Machine::GK_H, g850::Machine::GK_I, g850::Machine::GK_J,
    g850::Machine::GK_K, g850::Machine::GK_L, g850::Machine::GK_M, g850::Machine::GK_N, g850::Machine::GK_O,
    g850::Machine::GK_P, g850::Machine::GK_Q, g850::Machine::GK_R, g850::Machine::GK_S, g850::Machine::GK_T,
    g850::Machine::GK_U, g850::Machine::GK_V, g850::Machine::GK_W, g850::Machine::GK_X, g850::Machine::GK_Y,
    g850::Machine::GK_Z};
static const int DIGIT_GK[10] = {g850::Machine::GK_0, g850::Machine::GK_1, g850::Machine::GK_2,
                                 g850::Machine::GK_3, g850::Machine::GK_4, g850::Machine::GK_5,
                                 g850::Machine::GK_6, g850::Machine::GK_7, g850::Machine::GK_8,
                                 g850::Machine::GK_9};

static void releaseAllKeys() {
    if (machineReady && vm) vm->releaseKeys();
    memset(downMap, 0, sizeof downMap);
    pending.clear();
    g_ctrlDown = g_altDown = g_symDown = g_shiftDown = false;
    symShiftWraps = 0;
    memset(symWrapped, 0, sizeof symWrapped);
}

static void gkDown(int gk) {
    if (machineReady && vm && gk) vm->key(gk, true);
}
static void gkUp(int gk) {
    if (machineReady && vm && gk) vm->key(gk, false);
}

// top row keycodes are QWERTY order, not alphabetical
static const int kRowQWERTY[10] = {'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P'};
// bottom row Linux keycodes KEY_Z..KEY_M are Z X C V B N M (not a linear letter sequence)
static const int kRowZXCV[7] = {'Z', 'X', 'C', 'V', 'B', 'N', 'M'};
// home row Linux keycodes KEY_A..KEY_L are A S D F G H J K L (no B/C/E/I; the old code - 'A' was wrong)
static const int kRowASDF[9] = {'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L'};
static int mapKeyToGk(int code) {
    if (code >= KEY_Q && code <= KEY_P) return LETTER_GK[kRowQWERTY[code - KEY_Q] - 'A'];
    if (code >= KEY_A && code <= KEY_L) return LETTER_GK[kRowASDF[code - KEY_A] - 'A'];
    if (code >= KEY_Z && code <= KEY_M) return LETTER_GK[kRowZXCV[code - KEY_Z] - 'A'];
    if (code >= KEY_1 && code <= KEY_0) return DIGIT_GK[code == KEY_0 ? 0 : code - KEY_1 + 1];
    switch (code) {
    case KEY_SPACE: return g850::Machine::GK_SPACE;
    case KEY_ENTER: case KEY_KPENTER: return g850::Machine::GK_RETURN;
    case KEY_BACKSPACE: return g850::Machine::GK_BACKSPACE;
    case KEY_TAB: return g850::Machine::GK_TAB;
    case KEY_COMMA: return g850::Machine::GK_COMMA;
    case KEY_DOT: return g850::Machine::GK_PERIOD;
    case KEY_SLASH: return g850::Machine::GK_SLASH;
    case KEY_SEMICOLON: return g850::Machine::GK_SEMICOLON;
    case KEY_APOSTROPHE: return g850::Machine::GK_SEMICOLON;
    case KEY_EQUAL: return g850::Machine::GK_EQUAL;
    case KEY_MINUS: return g850::Machine::GK_MINUS;
    case KEY_LEFTBRACE: return g850::Machine::GK_LKAKKO;
    case KEY_RIGHTBRACE: return g850::Machine::GK_RKAKKO;
    case KEY_F1: return g850::Machine::GK_SIN;
    case KEY_F2: return g850::Machine::GK_COS;
    case KEY_F3: return g850::Machine::GK_TAN;
    case KEY_F4: return g850::Machine::GK_LN;
    case KEY_F5: return g850::Machine::GK_LOG;
    case KEY_F6: return g850::Machine::GK_SQR;
    case KEY_F7: return g850::Machine::GK_SQU;
    case KEY_F8: return g850::Machine::GK_HAT;
    case KEY_F9: return g850::Machine::GK_FE;
    case KEY_F10: return g850::Machine::GK_RCP;
    case KEY_F11: return g850::Machine::GK_KANA;
    case KEY_F12: return g850::Machine::GK_PI;
    case KEY_UP: return g850::Machine::GK_UP;
    case KEY_DOWN: return g850::Machine::GK_DOWN;
    case KEY_LEFT: return g850::Machine::GK_LEFT;
    case KEY_RIGHT: return g850::Machine::GK_RIGHT;
    case KEY_DELETE: return g850::Machine::GK_INSERT;
    case KEY_INSERT: return g850::Machine::GK_INSERT;
    case KEY_HOME: return g850::Machine::GK_CLS;
    case KEY_END: return g850::Machine::GK_BREAK; // FN+N (END) -> BREAK
    default: return 0;
    }
}

static void handleCtrlCombo(int code) {
    if (code == KEY_ENTER || code == KEY_KPENTER) openMenu(P_ROOT);
    else if (code == KEY_SPACE) cycleScale(1);
    else if (code == KEY_T) nextTheme(1);
    else if (code == KEY_H) openMenu(P_KEYMAP);
    else if (code == KEY_P) togglePause();
    else if (code == KEY_S) screenshotAndToast();
    else if (code == KEY_R) doSoftReset();
    else if (code == KEY_L) openMenu(P_MACH);
    else if (code == KEY_D) speedSet(st.speedIdx + 1);
    else if (code == KEY_O) toggleMute();
    else if (code == KEY_Z) { releaseAllKeys(); toast("KEY LOCKS RELEASED"); }
    else if (code == KEY_X) g_running = false;
}
static int altMapGk(int code) {
    switch (code) {
    case KEY_Q: return g850::Machine::GK_BASIC;
    case KEY_W: return g850::Machine::GK_TEXT;
    case KEY_E: return g850::Machine::GK_CLS;
    case KEY_R: return g850::Machine::GK_2NDF;
    case KEY_T: return g850::Machine::GK_ANS;
    case KEY_Y: return g850::Machine::GK_CONST;
    case KEY_U: return g850::Machine::GK_MDF;
    case KEY_I: return g850::Machine::GK_CAPS;
    case KEY_O: return g850::Machine::GK_KANA;
    case KEY_P: return g850::Machine::GK_PI;
    case KEY_M: return g850::Machine::GK_MPLUS;
    case KEY_C: return g850::Machine::GK_RCM;
    case KEY_D: return g850::Machine::GK_DEG;
    case KEY_N: return g850::Machine::GK_NPR;
    case KEY_S: return g850::Machine::GK_INSERT;
    case KEY_A: return g850::Machine::GK_ASTER;
    default: return 0;
    }
}
// Symbol placeholders generated by the Cardputer Zero TCA8418 driver while its SYM layer
// is active (device-tree linux,keymap1, see tca8418_keypad_m5stack.c). Each symbol maps
// to a real PC-G850V key (optionally with the G850 SHIFT key held); verified on the ROM.
struct SymTarget { int gk; bool shift; };
static SymTarget symTarget(int code) {
    using G = g850::Machine;
    switch (code) {
    case 26: return {G::GK_Q, true};          // !  (G850V SHIFT+Q)
    case 27: return {G::GK_P, true};          // @  (SHIFT+P)
    case 39: return {G::GK_E, true};          // #  (SHIFT+E)
    case 40: return {G::GK_R, true};          // $  (SHIFT+R)
    case 41: return {G::GK_T, true};          // %  (SHIFT+T)
    case 43: return {G::GK_HAT, false};       // ^  (y^x key)
    case 51: return {G::GK_Y, true};          // &  (SHIFT+Y)
    case 52: return {G::GK_ASTER, false};     // *  (keypad *)
    case 53: return {G::GK_LKAKKO, false};    // (  (keypad "(")
    case 94: return {G::GK_RKAKKO, false};    // )  (keypad ")")
    case 55: return {G::GK_J, true};          // ~  (SHIFT+J)
    case 69: return {0, false};               // `  no PC-G850V equivalent
    case 70: return {G::GK_K, true};          // _  (SHIFT+K)
    case 71: return {G::GK_MINUS, false};     // -
    case 72: return {G::GK_PLUS, false};      // +
    case 73: return {G::GK_EQUAL, false};     // =
    case 74: return {G::GK_A, true};          // [  (SHIFT+A)
    case 75: return {G::GK_S, true};          // ]  (SHIFT+S)
    case 76: return {G::GK_D, true};          // {  (SHIFT+D)
    case 77: return {G::GK_F, true};          // }  (SHIFT+F)
    case 79: return {G::GK_SEMICOLON, false}; // ;
    case 80: return {G::GK_SEMICOLON, true};  // :  (SHIFT+;)
    case 81: return {G::GK_U, true};          // '  (SHIFT+U)
    case 82: return {G::GK_W, true};          // "  (SHIFT+W)
    case 83: return {G::GK_I, true};          // <  (SHIFT+I)
    case 85: return {G::GK_O, true};          // >  (SHIFT+O)
    case 86: return {G::GK_G, true};          // \  (SHIFT+G; G850V ROM prints the yen glyph)
    case 89: return {G::GK_H, true};          // |  (SHIFT+H)
    case 90: return {G::GK_COMMA, false};     // ,
    case 91: return {G::GK_PERIOD, false};    // .
    case 92: return {G::GK_SLASH, false};     // /
    case 93: return {G::GK_COMMA, true};      // ?  (SHIFT+,)
    default: return {0, false};
    }
}

static bool isFnOutputKey(int code) {
    return (code >= KEY_F1 && code <= KEY_F12) || code == KEY_UP || code == KEY_DOWN || code == KEY_LEFT || code == KEY_RIGHT ||
           code == KEY_DELETE || code == KEY_HOME || code == KEY_PAGEUP || code == KEY_PAGEDOWN || code == KEY_PLAYPAUSE ||
           code == KEY_MUTE || code == KEY_VOLUMEUP || code == KEY_VOLUMEDOWN || code == KEY_PREVIOUSSONG || code == KEY_NEXTSONG ||
           code == KEY_HELP || code == KEY_SYSRQ;
}
static bool isPunctKey(int code) {
    return code == KEY_COMMA || code == KEY_DOT || code == KEY_SLASH || code == KEY_SEMICOLON || code == KEY_APOSTROPHE ||
           code == KEY_EQUAL || code == KEY_MINUS || code == KEY_LEFTBRACE || code == KEY_RIGHTBRACE;
}

static void onKeyPress(int code) {
    long long now = nowMs();
    // modifier keys: the TCA8418 driver emits the base-keymap keycode
    if (code == KEY_LEFTCTRL || code == KEY_RIGHTCTRL) { g_ctrlDown = true; return; }
    if (code == KEY_LEFTALT || code == KEY_RIGHTALT) { g_altDown = true; return; }
    if (code == KEY_LEFTSHIFT || code == KEY_RIGHTSHIFT) {
        g_shiftDown = true;
        if (!st.menu.open) gkDown(g850::Machine::GK_SHIFT);
        return;
    }
    // SYM key: driver emits KEY_CD. While the SYM layer is active the driver sends
    // symbol placeholder keycodes (see symTarget) instead of the normal keymap.
    if (code == KEY_CD || code == KEY_COMPOSE) { g_symDown = true; return; }
    // Fn key itself: driver emits KEY_DVD when the FN layer activates; the keys pressed
    // in the FN layer already arrive as their final Linux keycodes (F1..F12, arrows, ...).
    if (code == KEY_DVD) return;

    if (code == KEY_ESC) {
        if (st.menu.open) { menuEsc(); escConsumed = true; return; }
        escHeld = true; escConsumed = false; escDownMs = now;
        return;
    }

    if (st.menu.open) {
        menuKey(code);
        return;
    }

    if (g_ctrlDown) { handleCtrlCombo(code); return; }

    // Fn-layer app shortcuts (kernel emits final keycodes for FN+key)
    if (code == KEY_PREVIOUSSONG) { nextTheme(-1); layerNote("fn"); return; }
    if (code == KEY_NEXTSONG) { nextTheme(1); layerNote("fn"); return; }
    if (code == KEY_PLAYPAUSE) { togglePause(); layerNote("fn"); return; }
    if (code == KEY_MUTE) { toggleMute(); layerNote("fn"); return; }
    if (code == KEY_VOLUMEDOWN) { changeVolume(-1); layerNote("fn"); return; }
    if (code == KEY_VOLUMEUP) { changeVolume(1); layerNote("fn"); return; }
    if (code == KEY_BRIGHTNESSDOWN) { changeVolume(-1); layerNote("fn"); return; }
    if (code == KEY_BRIGHTNESSUP) { changeVolume(1); layerNote("fn"); return; }
    if (code == KEY_HELP) { openMenu(P_KEYMAP); return; }
    if (code == KEY_SYSRQ) { screenshotAndToast(); layerNote("fn"); return; }
    if (code == KEY_PAGEUP) { speedSet(st.speedIdx - 1); layerNote("fn"); return; }     // FN+L = speed -
    if (code == KEY_PAGEDOWN) { speedSet(st.speedIdx + 1); layerNote("fn"); return; }   // FN+M = speed +

    if (g_altDown) {
        static long long lastAltZ = -100000;
        if (code == KEY_Z) {
            long long t = nowMs();
            if (t - lastAltZ < 800) {
                lastAltZ = -100000;
                gkDown(g850::Machine::GK_OFF);
                pending.push_back({g850::Machine::GK_OFF, t + 80});
            } else {
                lastAltZ = t;
                toast("ALT+Z AGAIN: POWER OFF");
            }
            return;
        }
        int gk = altMapGk(code);
        if (gk) {
            gkDown(gk);
            downMap[code] = gk;
            layerNote("alt");
            return;
        }
    }
    if (g_symDown) {
        SymTarget t = symTarget(code);
        if (t.gk) {
            if (t.shift) {
                gkDown(g850::Machine::GK_SHIFT);
                symShiftWraps++;
                symWrapped[code] = true;
            }
            gkDown(t.gk);
            downMap[code] = t.gk;
            layerNote("sym");
            return;
        }
        if (code == 69) { toast("` NOT ON G850V"); return; }   // SYM+W = grave, unavailable
        if (code == KEY_DELETE) {                                // SYM layer turns BKSP into DELETE
            gkDown(g850::Machine::GK_BACKSPACE);
            downMap[code] = g850::Machine::GK_BACKSPACE;
            layerNote("sym");
            return;
        }
    }

    int gk = mapKeyToGk(code);
    if (gk) {
        gkDown(gk);
        downMap[code] = gk;
        if (isFnOutputKey(code)) layerNote("fn");
        else if (isPunctKey(code)) layerNote("sym");
    }
}

static void onKeyRelease(int code) {
    if (code == KEY_LEFTCTRL || code == KEY_RIGHTCTRL) { g_ctrlDown = false; return; }
    if (code == KEY_LEFTALT || code == KEY_RIGHTALT) { g_altDown = false; return; }
    if (code == KEY_LEFTSHIFT || code == KEY_RIGHTSHIFT) {
        g_shiftDown = false;
        if (!st.menu.open && symShiftWraps == 0) gkUp(g850::Machine::GK_SHIFT);
        return;
    }
    if (code == KEY_CD || code == KEY_COMPOSE) { g_symDown = false; return; }
    if (code == KEY_ESC) {
        escHeld = false;
        st.escProgress = -1;
        if (!escConsumed && !st.menu.open) {
            long long held = nowMs() - escDownMs;
            if (held < 700) {
                gkDown(g850::Machine::GK_BREAK);
                pending.push_back({g850::Machine::GK_BREAK, nowMs() + 60});
            }
        }
        escConsumed = false;
        return;
    }
    if (code >= 0 && code <= KEY_MAX) {
        int gk = downMap[code];
        if (gk) {
            gkUp(gk);
            downMap[code] = 0;
            if (symWrapped[code]) {
                symWrapped[code] = false;
                if (symShiftWraps > 0) symShiftWraps--;
                if (!g_shiftDown && symShiftWraps == 0) gkUp(g850::Machine::GK_SHIFT);
            }
        }
    }
}

static void processTimers(long long now) {
    for (size_t i = 0; i < pending.size();) {
        if (now >= pending[i].at) { gkUp(pending[i].gk); pending.erase(pending.begin() + i); }
        else i++;
    }
    if (escHeld && !escConsumed && !st.menu.open) {
        long long held = now - escDownMs;
        st.escProgress = (int)std::min(100LL, std::max(0LL, held * 100 / 700));
        if (held >= 700) { g_running = false; }
    } else {
        st.escProgress = -1;
    }
}
static void pollInput() {
    if (evFd >= 0) {
        struct input_event ev;
        while (read(evFd, &ev, sizeof ev) == sizeof ev) {
            if (ev.type != EV_KEY) continue;
            if (ev.value == 1) onKeyPress(ev.code);
            else if (ev.value == 0) onKeyRelease(ev.code);
        }
    }
    processTimers(nowMs());
}

// ----------------------------------------------------------------- selftest ----
// Scripted logic test (no hardware needed): pockemul-zero --selftest --rom <rom>
static int runSelfTest() {
    int fails = 0;
    auto check = [&](bool cond, const char *name) {
        printf("[selftest] %s  %s\n", cond ? "PASS" : "FAIL", name);
        if (!cond) fails++;
    };
    auto tap = [&](int code) { onKeyPress(code); onKeyRelease(code); };
    // Deterministic defaults: the selftest must not depend on the saved config file
    st.theme = 0; st.plastic = 0; st.scale = 0; st.stripes = false; st.grid = false;
    st.speedIdx = 2; st.paused = false; st.muted = false; st.volume = 6; st.beep = true;
    // The scripted selftest drives the PC-G850V core directly: force it active
    if (!(curMachine && !strcmp(curMachine->id, "g850v") && machineReady && vm == &g850Vm)) {
        std::string rp = g_romSlots.count("g850v") ? g_romSlots["g850v"] : std::string();
        if (rp.empty()) rp = g_romPathArg;
        if (rp.empty()) rp = bestRomFor(MACHINES[0]);
        if (rp.empty() || activateMachine(MACHINES[0], rp) != 0) {
            printf("[selftest] FAIL  rom loaded\n[selftest] FAILED (1 failures)\n");
            return 1;
        }
    }
    rebuildBackground();
    check(machineReady, "rom loaded");
    if (!machineReady) return 1;

    machine.run(8000 * 600);
    uint8_t a[144 * 48];
    machine.pixels(a);
    auto tapM = [&](int code) { onKeyPress(code); machine.run(8000 * 90); onKeyRelease(code); machine.run(8000 * 140); };
    tapM(KEY_Y); tapM(KEY_ENTER);
    machine.run(8000 * 3000);
    uint8_t b[144 * 48];
    machine.pixels(b);
    int diff = 0;
    for (int i = 0; i < 144 * 48; i++) diff += (a[i] != b[i]);
    check(diff > 30, "Y+ENTER after MEMORY CLEAR prompt changes LCD (BASIC boot)");

    g_ctrlDown = true; tap(KEY_ENTER); g_ctrlDown = false;
    check(st.menu.open && st.menu.page == P_ROOT && st.menu.sel == 0, "CTRL+ENTER opens ROOT menu");
    tap(KEY_DOWN);
    check(st.menu.sel == 1, "ROOT down -> THEME");
    tap(KEY_ENTER);
    check(st.menu.page == P_THEME && st.menu.sel == st.theme, "ROOT->THEME opens at current theme");
    tap(KEY_DOWN);
    check(st.theme == 1, "THEME down applies AMBER live");
    for (int i = 0; i < 5; i++) tap(KEY_DOWN);
    tap(KEY_DOWN);
    check(st.plastic == 1, "THEME down applies BEIGE plastic live");
    tap(KEY_ESC);
    check(st.menu.open && st.menu.page == P_ROOT && st.menu.sel == 0, "ESC returns to ROOT");
    tap(KEY_DOWN); tap(KEY_DOWN); tap(KEY_ENTER);
    check(st.menu.page == P_DISPLAY && st.menu.sel == 0, "ROOT->DISPLAY");
    tap(KEY_RIGHT);
    check(st.scale == 1, "DISPLAY right -> WIDE");
    tap(KEY_DOWN); tap(KEY_ENTER);
    check(st.stripes, "DISPLAY stripes toggled ON");
    tap(KEY_ENTER);
    check(!st.stripes, "DISPLAY stripes toggled OFF");
    // pixel-exact scaling: every LCD dot -> uniform sc x sc block (1:1 dot map)
    check(pixelExactScale(288, 96, 144, 48) == 2, "PXSCALE G850V 144x48 FIT -> 2x");
    check(pixelExactScale(288, 96, 120, 32) == 2, "PXSCALE X-07 120x32 FIT -> 2x");
    check(pixelExactScale(288, 96, 156, 32) == 1, "PXSCALE PC-1600 156x32 FIT -> 1x (no fractional)");
    check(pixelExactScale(288, 96, 240, 32) == 1, "PXSCALE PC-E500 240x32 FIT -> 1x (no fractional)");
    check(pixelExactScale(288, 96, 192, 32) == 1, "PXSCALE PB-1000 192x32 FIT -> 1x (no fractional)");
    check(pixelExactScale(288, 96, 156, 7) == 1, "PXSCALE PC-1500 156x7 FIT -> 1x");
    check(pixelExactScale(288, 96, 144, 7) == 2, "PXSCALE PC-1211 144x7 FIT -> 2x");
    check(pixelExactScale(320, 107, 156, 32) == 2, "PXSCALE PC-1600 156x32 WIDE -> 2x (312x64, integer)");
    check(pixelExactScale(320, 107, 240, 32) == 1, "PXSCALE PC-E500 240x32 WIDE -> 1x (no fractional)");
    check(pixelExactScale(320, 107, 144, 48) == 2, "PXSCALE G850V 144x48 WIDE -> 2x");
    tap(KEY_ESC);
    for (int i = 0; i < 4; i++) tap(KEY_DOWN);
    tap(KEY_ENTER);
    check(st.menu.page == P_SPEED && st.menu.sel == st.speedIdx, "ROOT->SPEED at current speed");
    tap(KEY_RIGHT);
    check(st.speedIdx == 3, "SPEED right -> 3.00X");
    tap(KEY_ESC);
    for (int i = 0; i < 5; i++) tap(KEY_DOWN);
    tap(KEY_ENTER);
    check(st.menu.page == P_AUDIO, "ROOT->AUDIO");
    int vol0 = st.volume;
    tap(KEY_DOWN); tap(KEY_RIGHT);
    check(st.volume == std::min(10, vol0 + 1), "AUDIO volume +1");
    tap(KEY_ESC);
    for (int i = 0; i < 6; i++) tap(KEY_DOWN);
    tap(KEY_ENTER);
    check(st.menu.page == P_DEVICES, "ROOT->DEVICES (7th item)");
    tap(KEY_ESC);
    check(st.menu.page == P_ROOT && st.menu.sel == 6, "ESC DEVICES -> ROOT sel=6");
    tap(KEY_DOWN);
    tap(KEY_ENTER);
    check(st.menu.page == P_SYSTEM, "ROOT->SYSTEM");
    for (int i = 0; i < 3; i++) tap(KEY_DOWN);
    tap(KEY_ENTER);
    check(st.menu.page == P_QUIT, "SYSTEM exit opens QUIT dialog");
    tap(KEY_ESC);
    check(st.menu.page == P_SYSTEM && st.menu.sel == 3, "QUIT ESC -> SYSTEM sel=3");
    tap(KEY_ENTER);
    tap(KEY_RIGHT);
    check(st.menu.quitSel == 1, "QUIT right selects YES");
    tap(KEY_ENTER);
    check(!st.menu.open && !g_running, "QUIT YES closes menu and requests exit");
    g_running = true;
    onKeyPress(KEY_ESC);
    check(escHeld && !escConsumed, "ESC press arms hold tracker");
    onKeyRelease(KEY_ESC);
    check(!pending.empty() && pending.back().gk == g850::Machine::GK_BREAK, "ESC tap queues G850 BREAK");
    processTimers(nowMs() + 100);
    check(pending.empty() || pending.back().gk != g850::Machine::GK_BREAK, "BREAK auto-released");

    // --- Cardputer Zero TCA8418 driver keycode tests (real device mapping) ---
    onKeyPress(KEY_Q); check(downMap[KEY_Q] == g850::Machine::GK_Q, "base Q -> G850 Q"); onKeyRelease(KEY_Q);
    onKeyPress(KEY_Y); check(downMap[KEY_Y] == g850::Machine::GK_Y, "base Y -> G850 Y"); onKeyRelease(KEY_Y);
    onKeyPress(KEY_1); check(downMap[KEY_1] == g850::Machine::GK_1, "base 1 -> G850 1"); onKeyRelease(KEY_1);
    onKeyPress(KEY_0); check(downMap[KEY_0] == g850::Machine::GK_0, "base 0 -> G850 0"); onKeyRelease(KEY_0);
    {
        // every letter keycode (incl. the Z..M row) must map to its own G850 letter
        int bad = 0;
        for (int c = KEY_Q; c <= KEY_P; ++c) { onKeyPress(c); if (downMap[c] != LETTER_GK[kRowQWERTY[c - KEY_Q] - 'A']) bad++; onKeyRelease(c); }
        for (int c = KEY_A; c <= KEY_L; ++c) { onKeyPress(c); if (downMap[c] != LETTER_GK[kRowASDF[c - KEY_A] - 'A']) bad++; onKeyRelease(c); }
        // spot-check the home row against literal G850 keys (KEY_A..KEY_L is A S D F G H J K L)
        const int expectHome[] = {g850::Machine::GK_A, g850::Machine::GK_S, g850::Machine::GK_D, g850::Machine::GK_F,
                                  g850::Machine::GK_G, g850::Machine::GK_H, g850::Machine::GK_J, g850::Machine::GK_K,
                                  g850::Machine::GK_L};
        for (int i = 0; i < 9; ++i) { onKeyPress(KEY_A + i); if (downMap[KEY_A + i] != expectHome[i]) bad++; onKeyRelease(KEY_A + i); }
        for (int c = KEY_Z; c <= KEY_M; ++c) { onKeyPress(c); if (downMap[c] != LETTER_GK[kRowZXCV[c - KEY_Z] - 'A']) bad++; onKeyRelease(c); }
        // spot-check against literal G850 keys for the row that was mis-indexed before
        const int expectN[] = {g850::Machine::GK_Z, g850::Machine::GK_X, g850::Machine::GK_C, g850::Machine::GK_V,
                               g850::Machine::GK_B, g850::Machine::GK_N, g850::Machine::GK_M};
        for (int i = 0; i < 7; ++i) { onKeyPress(KEY_Z + i); if (downMap[KEY_Z + i] != expectN[i]) bad++; onKeyRelease(KEY_Z + i); }
        for (int c = KEY_1; c <= KEY_0; ++c) { onKeyPress(c); if (downMap[c] != DIGIT_GK[c == KEY_0 ? 0 : c - KEY_1 + 1]) bad++; onKeyRelease(c); }
        check(bad == 0, "all 36 letter/digit keycodes map to themselves");
    }
    g_symDown = true;
    onKeyPress(26); check(downMap[26] == g850::Machine::GK_Q && symWrapped[26], "SYM+1 (!) -> SHIFT+Q");
    onKeyRelease(26); check(!symWrapped[26] && symShiftWraps == 0, "sym shift wrapper released");
    onKeyPress(90); check(downMap[90] == g850::Machine::GK_COMMA && !symWrapped[90], "SYM+V (,) -> COMMA");
    onKeyRelease(90);
    onKeyPress(53); check(downMap[53] == g850::Machine::GK_LKAKKO && !symWrapped[53], "SYM+9 (() -> LKAKKO");
    onKeyRelease(53);
    onKeyPress(94); check(downMap[94] == g850::Machine::GK_RKAKKO && !symWrapped[94], "SYM+0 ()) -> RKAKKO");
    onKeyRelease(94);
    onKeyPress(93); check(downMap[93] == g850::Machine::GK_COMMA && symWrapped[93], "SYM+M (?) -> SHIFT+COMMA");
    onKeyRelease(93);
    onKeyPress(80); check(downMap[80] == g850::Machine::GK_SEMICOLON && symWrapped[80], "SYM+S (:) -> SHIFT+;");
    onKeyRelease(80);
    onKeyPress(43); check(downMap[43] == g850::Machine::GK_HAT && !symWrapped[43], "SYM+6 (^) -> HAT");
    onKeyRelease(43);
    onKeyPress(70); check(downMap[70] == g850::Machine::GK_K && symWrapped[70], "SYM+E (_) -> SHIFT+K");
    onKeyRelease(70);
    onKeyPress(69); check(downMap[69] == 0, "SYM+W (`) has no G850V key");
    onKeyRelease(KEY_CD); g_symDown = false;
    g_altDown = true; onKeyPress(KEY_Q);
    check(downMap[KEY_Q] == g850::Machine::GK_BASIC, "ALT+Q maps to BASIC");
    onKeyRelease(KEY_Q); g_altDown = false;
    g_ctrlDown = true; tap(KEY_P); g_ctrlDown = false;
    check(st.paused, "CTRL+P toggles pause");
    st.paused = false;
    onKeyPress(KEY_F1);
    check(downMap[KEY_F1] == g850::Machine::GK_SIN, "Fn+1 -> F1 -> SIN");
    onKeyRelease(KEY_F1);
    onKeyPress(KEY_UP);
    check(downMap[KEY_UP] == g850::Machine::GK_UP, "Fn+F -> UP -> G850 UP");
    onKeyRelease(KEY_UP);
    onKeyPress(KEY_END);
    check(downMap[KEY_END] == g850::Machine::GK_BREAK, "Fn+N (END) -> G850 BREAK");
    onKeyRelease(KEY_END);
    {
        int sp0 = st.speedIdx;
        onKeyPress(KEY_PAGEUP);
        check(st.speedIdx == sp0 - 1, "Fn+L (PGUP) -> speed -");
        onKeyRelease(KEY_PAGEUP);
        onKeyPress(KEY_PAGEDOWN);
        check(st.speedIdx == sp0, "Fn+M (PGDN) -> speed +");
        onKeyRelease(KEY_PAGEDOWN);
    }
    g_running = true;
    onKeyPress(KEY_ESC);
    processTimers(escDownMs + 350);
    check(g_running && st.escProgress >= 45 && st.escProgress <= 55, "ESC hold shows progress (~50%)");
    processTimers(escDownMs + 720);
    check(!g_running, "ESC hold 700ms requests exit");
    g_running = true;
    onKeyRelease(KEY_ESC);
    processTimers(nowMs() + 1000);   // flush the queued BREAK from the ESC tap test
    pending.clear();
    machine.release_keys();

    // --- peripherals: CE-126P printer state machine (protocol unit test) ---
    {
        g850::Peripherals p;
        uint64_t ns = 0;
        auto adv = [&](uint64_t us) { ns += us * 1000ULL; p.tick(ns); };
        auto clockByte = [&](int v) {
            for (int b = 0; b < 8; b++) {
                p.printer.in_d_out = ((v >> b) & 1) != 0;
                p.printer.in_busy = true;
                adv(100);
                p.printer.in_busy = false;
                adv(3100);
            }
        };
        // device select 0x0F
        p.printer.in_mt_out1 = true;
        adv(1);     // step 0 sees XOUT high, arms 15ms timer
        adv(16000);
        check(p.printer.out_ack, "CE-126P XOUT high -> ACK");
        clockByte(0x0f);
        adv(10000); // step 4->5->0
        check(p.printer.deviceCode() == 0x0f && p.printer.step() == 0, "CE-126P accepts device code 0x0F");
        // second device select 0x20 on same XOUT pulse
        check(p.printer.out_ack == false, "CE-126P ACK released after select");
        p.printer.in_mt_out1 = false; adv(1000);
        p.printer.in_mt_out1 = true; adv(1); adv(16000);
        check(p.printer.out_ack, "CE-126P second XOUT -> ACK");
        clockByte(0x20);
        p.printer.in_mt_out1 = false; adv(2500);
        check(p.printer.deviceCode() == 0x20 && p.printer.step() == 0, "CE-126P accepts device code 0x20");
        // data phase: XOUT low, bytes clocked by BUSY edges (ACK follows BUSY)
        p.printer.in_mt_out1 = false; adv(100);
        auto dataByte = [&](int v) {
            for (int b = 0; b < 8; b++) {
                p.printer.in_d_out = ((v >> b) & 1) != 0;
                p.printer.in_busy = true; adv(100);
                bool ackHi = p.printer.out_ack;
                p.printer.in_busy = false; adv(100);
                (void)ackHi;
            }
        };
        dataByte(0x41);
        check(p.printer.text == "A" && p.printer.bytesPrinted() == 1, "CE-126P data phase byte 0x41 prints 'A'");
        dataByte(0x0d);
        dataByte(0x20); dataByte(0x0f); // control char + space -> printed as space
        dataByte(0x42); dataByte(0x43);
        check(p.printer.bytesPrinted() >= 5, "CE-126P CR and control-char handling");
        p.printer.clearPaper();
        p.printer.feed();
        check(p.printer.text == "\r", "CE-126P feed = CR");
        p.printer.clearPaper();
        check(p.printer.text.empty(), "CE-126P clear paper");
    }

    // --- peripherals: CE-152 cassette (record -> load -> play) ---
    {
        g850::Peripherals p;
        const char *wf = "/tmp/pzm-selftest.wav";
        std::string err;
        bool okRec = p.tape.recordWav(wf, &err);
        check(okRec, "CE-152 recordWav creates WAV");
        uint64_t ns = 0;
        p.tape.pin_rmt = true;
        for (int i = 0; i < 160; i++) { p.tape.pin_out = ((i / 4) & 1) != 0; ns += 1000000ULL; p.tape.tick(ns); }
        long long rec = p.tape.position();
        p.tape.stop();
        check(rec > 1000, "CE-152 records 16kHz samples");
        bool okLoad = p.tape.loadWav(wf, &err);
        check(okLoad && p.tape.freq() == 16000 && p.tape.mode() == g850::Ce152::LOAD, "CE-152 loadWav reads header");
        p.tape.play();
        ns = 0;
        int hi = 0, lo = 0;
        for (int i = 0; i < 40; i++) { ns += 1000000ULL; p.tape.tick(ns); if (p.tape.pin_in) hi++; else lo++; }
        check(hi > 0 && lo > 0, "CE-152 play returns thresholded bit stream");
        p.tape.eject();
        remove(wf);
    }

    // --- peripherals end-to-end with the real PC-G850V ROM ---
    if (machineReady) {
        machine.run(8000 * 900);   // let the ROM's key scan settle after the synthetic UI key tests
        periph.printer.clearPaper();
        auto tapG = [&](int gk) { machine.key(gk, true); machine.run(8000 * 90); machine.key(gk, false); machine.run(8000 * 140); };
        auto typeG = [&](const char *t) {
            using M = g850::Machine;
            for (; *t; t++) {
                char c = *t;
                if (c == ' ') tapG(M::GK_SPACE);
                else if (c == '+') tapG(M::GK_PLUS);
                else if (c >= '0' && c <= '9') {
                    static const int dg[10] = {M::GK_0, M::GK_1, M::GK_2, M::GK_3, M::GK_4, M::GK_5, M::GK_6, M::GK_7, M::GK_8, M::GK_9};
                    tapG(dg[c - '0']);
                }
                else if (c >= 'A' && c <= 'Z') {
                    static const int tab[26] = {M::GK_A, M::GK_B, M::GK_C, M::GK_D, M::GK_E, M::GK_F, M::GK_G, M::GK_H, M::GK_I, M::GK_J, M::GK_K, M::GK_L, M::GK_M, M::GK_N, M::GK_O, M::GK_P, M::GK_Q, M::GK_R, M::GK_S, M::GK_T, M::GK_U, M::GK_V, M::GK_W, M::GK_X, M::GK_Y, M::GK_Z};
                    tapG(tab[c - 'A']);
                }
            }
        };
        // ensure we're at a clean RUN prompt
        periph.printer.clearPaper();
        typeG("LPRINT 1+2"); tapG(g850::Machine::GK_RETURN); machine.run(8000 * 2500);
        check(periph.printer.text.find("3.") != std::string::npos, "ROM LPRINT 1+2 -> CE-126P prints 3.");
        // tape round trip (in PRO mode, exactly as exercised on the ROM by the dev harness)
        const char *wf = "/tmp/pzm-selftest-tape.wav";
        periph.tape.eject();
        std::string err;
        tapG(g850::Machine::GK_BASIC); machine.run(8000 * 500);
        typeG("10 PRINT 42"); tapG(g850::Machine::GK_RETURN); machine.run(8000 * 500);
        typeG("20 PRINT 99"); tapG(g850::Machine::GK_RETURN); machine.run(8000 * 500);
        bool okR = periph.tape.recordWav(wf, &err);
        check(okR, "ROM tape: recordWav ok");
        if (okR) {
            typeG("BSAVE"); tapG(g850::Machine::GK_RETURN); machine.run(8000 * 30000);
            long long samples = periph.tape.samples();
            check(samples > 200000, "ROM BSAVE writes PWM tape (>200000 samples)");
            periph.tape.stop(); periph.tape.eject();
            typeG("NEW"); tapG(g850::Machine::GK_RETURN); machine.run(8000 * 800);
            uint8_t before[144 * 48], after[144 * 48];
            machine.pixels(before);
            bool okL = periph.tape.loadWav(wf, &err);
            check(okL, "ROM tape: loadWav recorded file");
            if (okL) periph.tape.play();
            typeG("BLOAD"); tapG(g850::Machine::GK_RETURN); machine.run(8000 * 30000);
            long long posAtEnd = periph.tape.position();
            periph.tape.stop(); periph.tape.eject();
            remove(wf);
            typeG("LIST"); tapG(g850::Machine::GK_RETURN); machine.run(8000 * 1500);
            machine.pixels(after);
            int d2 = 0;
            for (int i = 0; i < 144 * 48; i++) d2 += (before[i] != after[i]);
            check(posAtEnd > 400000 && d2 > 30, "ROM BLOAD loads tape (tape advanced + LIST changed LCD)");
        }
    }
    // PC-1211 (Tiny Basic, no CPU ROM) smoke test with the optional character ROM
    {
        std::string dir;
        std::string rp = g_romSlots.count("g850v") ? g_romSlots["g850v"] : std::string();
        size_t sl = rp.find_last_of('/');
        if (sl != std::string::npos) dir = rp.substr(0, sl + 1);
        std::string cr = dir + "char-1211.rom";
        FILE *f = fopen(cr.c_str(), "rb");
        if (f) {
            fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
            std::vector<uint8_t> rom((size_t)n);
            if (n > 0) { size_t got = fread(rom.data(), 1, (size_t)n, f); (void)got; }
            fclose(f);
            pz::Vm *v1211 = pz::createPc1211Vm();
            check(v1211->load(rom.data(), rom.size()), "PC-1211 char ROM (15340 B) loads");
            v1211->run((uint32_t)(v1211->clockHz() / 10));
            std::vector<uint8_t> p1((size_t)v1211->width() * v1211->height());
            v1211->pixels(p1.data());
            int onBoot = 0; for (uint8_t c : p1) onBoot += c;
            check(v1211->width() == 144 && v1211->height() == 7 && onBoot > 0, "PC-1211 boot shows '>' on 144x7 LCD");
            using G = g850::Machine;
            auto tap1 = [&](int gk) { v1211->key(gk, true); v1211->run((uint32_t)(v1211->clockHz() * 0.12)); v1211->key(gk, false); v1211->run((uint32_t)(v1211->clockHz() * 0.28)); };
            const char *cmd = "PRINT 1+2";
            for (const char *q = cmd; *q; q++) {
                int gk = 0;
                if (*q >= 'A' && *q <= 'Z') { static const int m[26] = {G::GK_A,G::GK_B,G::GK_C,G::GK_D,G::GK_E,G::GK_F,G::GK_G,G::GK_H,G::GK_I,G::GK_J,G::GK_K,G::GK_L,G::GK_M,G::GK_N,G::GK_O,G::GK_P,G::GK_Q,G::GK_R,G::GK_S,G::GK_T,G::GK_U,G::GK_V,G::GK_W,G::GK_X,G::GK_Y,G::GK_Z}; gk = m[*q - 'A']; }
                else if (*q >= '0' && *q <= '9') { static const int d[10] = {G::GK_0,G::GK_1,G::GK_2,G::GK_3,G::GK_4,G::GK_5,G::GK_6,G::GK_7,G::GK_8,G::GK_9}; gk = d[*q - '0']; }
                else if (*q == ' ') gk = G::GK_SPACE; else if (*q == '+') gk = G::GK_PLUS;
                if (gk) tap1(gk);
            }
            tap1(G::GK_RETURN); v1211->run((uint32_t)(v1211->clockHz() / 5));
            std::vector<uint8_t> p2(p1.size()); v1211->pixels(p2.data());
            int diff1 = 0; for (size_t i = 0; i < p1.size(); i++) diff1 += (p1[i] != p2[i]);
            check(diff1 > 10, "PC-1211 Tiny Basic PRINT 1+2 updates LCD");
            delete v1211;
        } else {
            printf("[selftest] SKIP  PC-1211 char-1211.rom not found next to G850V ROM\n");
        }
    }
    printf("[selftest] %s (%d failures)\n", fails ? "FAILED" : "ALL PASSED", fails);
    return fails ? 1 : 0;
}

static int openKeyboard(const std::string &forcePath) {
    if (!forcePath.empty()) return open(forcePath.c_str(), O_RDONLY | O_NONBLOCK);
    const char *p = "/dev/input/by-path/platform-3f804000.i2c-event";
    int fd = open(p, O_RDONLY | O_NONBLOCK);
    if (fd >= 0) return fd;
    DIR *d = opendir("/dev/input");
    if (!d) return -1;
    struct dirent *de;
    while ((de = readdir(d))) {
        if (strncmp(de->d_name, "event", 5) != 0) continue;
        std::string path = std::string("/dev/input/") + de->d_name;
        int f = open(path.c_str(), O_RDONLY | O_NONBLOCK);
        if (f < 0) continue;
        uint8_t keys[(KEY_MAX + 8) / 8] = {0};
        if (ioctl(f, EVIOCGBIT(EV_KEY, sizeof keys), keys) >= 0) {
            auto has = [&](int k) { return (keys[k / 8] >> (k % 8)) & 1; };
            if (has(KEY_A) && has(KEY_ENTER) && has(KEY_SPACE)) { closedir(d); return f; }
        }
        close(f);
    }
    closedir(d);
    return -1;
}

// ----------------------------------------------------------------- signals ----
static void onSignal(int) { g_running = false; }

// ----------------------------------------------------------------- main ----
static void parseArgs(int argc, char **argv) {
    g_confPath = homeDir() + "/.config/pockemul-zero/pockemul-zero.conf";
    const char *envconf = getenv("POCKEMUL_ZERO_CONF");
    if (envconf && *envconf) g_confPath = envconf;
    const char *envdata = getenv("POCKEMUL_ZERO_DATA");
    if (envdata && *envdata) g_dataDir = envdata;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto val = [&]() -> const char * { return (i + 1 < argc) ? argv[++i] : ""; };
        if (a == "--fb") g_fbArg = val();
        else if (a == "--out") g_outArg = val();
        else if (a == "--conf") g_confPath = val();
        else if (a == "--data-dir") g_dataDir = val();
        else if (a == "--rom") g_romPathArg = val();
        else if (a == "--machine") g_machineArg = val();
        else if (a == "--evdev") g_evdevArg = val();
        else if (a == "--run-ms") g_runMs = atoi(val());
        else if (a == "--no-rom") g_noRom = true;
        else if (a == "--selftest") g_selftest = true;
        else if (a == "--theme") g_themeArg = atoi(val());
        else if (a == "--plastic") g_plasticArg = atoi(val());
        else if (a == "--scale") g_scaleArg = atoi(val());
        else if (a == "--stripes") g_stripesArg = atoi(val());
        else if (a == "--grid") g_gridArg = atoi(val());
        else if (a == "--speed") g_speedArg = atoi(val());
        else if (a == "--menu") {
            std::string v = val();
            if (v == "root") g_menuArg = P_ROOT;
            else if (v == "rom" || v == "machine" || v == "mach") g_menuArg = P_MACH;
            else if (v == "mdetail") g_menuArg = P_MDETAIL;
            else if (v == "mconfirm") g_menuArg = P_MCONFIRM;
            else if (v == "mromhelp") g_menuArg = P_MROMHELP;
            else if (v == "theme") g_menuArg = P_THEME;
            else if (v == "display") g_menuArg = P_DISPLAY;
            else if (v == "keymap") g_menuArg = P_KEYMAP;
            else if (v == "speed") g_menuArg = P_SPEED;
            else if (v == "audio") g_menuArg = P_AUDIO;
            else if (v == "devices") { g_menuArg = P_DEVICES; scanTapes(); }
            else if (v == "paper") g_menuArg = P_PAPER;
            else if (v == "tapes") { g_menuArg = P_TAPES; scanTapes(); }
            else if (v == "system") g_menuArg = P_SYSTEM;
            else if (v == "about") g_menuArg = P_ABOUT;
            else if (v == "quit") g_menuArg = P_QUIT;
        } else if (a == "--sel") g_selArg = atoi(val());
        else if (a == "--tab") g_tabArg = atoi(val());
        else if (a == "--quit-sel") g_quitArg = atoi(val());
        else if (a == "--paused") st.paused = atoi(val()) != 0;
    }
    g_headless = (g_fbArg == "none");
}

int main(int argc, char **argv) {
    parseArgs(argc, argv);
    setvbuf(stdout, nullptr, _IOLBF, 0);

    loadConfig();
    if (g_themeArg >= 0) st.theme = ((g_themeArg % THEME_COUNT) + THEME_COUNT) % THEME_COUNT;
    if (g_plasticArg >= 0) st.plastic = ((g_plasticArg % PLASTIC_COUNT) + PLASTIC_COUNT) % PLASTIC_COUNT;
    if (g_scaleArg >= 0) st.scale = std::min(2, std::max(0, g_scaleArg));
    if (g_stripesArg >= 0) st.stripes = g_stripesArg != 0;
    if (g_gridArg >= 0) st.grid = g_gridArg != 0;
    if (g_speedArg >= 0) st.speedIdx = std::min(4, std::max(0, g_speedArg));

    rebuildBackground();

    scanRoms(!g_headless);

    // Machine: --machine > config machine= > g850v
    int mi = g_machineArg.empty() ? 0 : machineIndex(g_machineArg.c_str());
    if (mi < 0) {
        fprintf(stderr, "[machine] unknown id '%s', using g850v\n", g_machineArg.c_str());
        mi = 0;
    }
    curMachine = &MACHINES[mi];
    if (!g_noRom) {
        std::string rp = !g_romPathArg.empty() ? g_romPathArg : bestRomFor(*curMachine);
        if (!rp.empty()) {
            if (activateMachine(*curMachine, rp) == 0) {
                printf("[rom] loaded %s (%ld bytes, %d banks, hash %08X) machine=%s\n", rp.c_str(), loadedRomSize,
                       loadedRomBanks, (unsigned)loadedRomHash, curMachine->id);
                saveConfig();
            } else {
                fprintf(stderr, "[rom] failed to load %s for machine %s\n", rp.c_str(), curMachine->id);
            }
        }
    }
    // No ROM for the chosen machine: go straight to the ROM guide page
    if (!machineReady && !g_noRom && !g_selftest && !g_headless && g_menuArg < 0) {
        st.menu.open = true;
        st.menu.page = P_MROMHELP;
        st.machBack = P_MDETAIL;
        for (int i = 0; i < MACHINE_COUNT; i++) if (&MACHINES[i] == curMachine) st.menu.machPick = i;
    }

    if (g_selftest) return runSelfTest();

    if (g_menuArg >= 0) {
        st.menu.open = true;
        st.menu.page = g_menuArg;
        if (g_selArg >= 0) st.menu.sel = g_selArg;
        if (g_tabArg >= 0) st.menu.tab = g_tabArg;
        if (g_quitArg >= 0) st.menu.quitSel = g_quitArg;
        if (g_menuArg == P_THEME && g_selArg < 0) st.menu.sel = st.theme;
        if ((g_menuArg == P_MDETAIL || g_menuArg == P_MCONFIRM || g_menuArg == P_MROMHELP) && g_selArg >= 0) st.menu.machPick = st.menu.sel;
        if (g_menuArg == P_MACH && g_selArg < 0) {
            for (int i = 0; i < MACHINE_COUNT; i++) if (&MACHINES[i] == curMachine) st.menu.sel = i;
            st.menu.machPick = st.menu.sel;
        }
    }

    if (g_headless) {
        if (machineReady && vm && g_runMs > 0) {
            vm->run((uint32_t)((double)g_runMs * (vm->clockHz() / 1000.0) * SPEEDS[st.speedIdx]));
        }
        st.fps = 30;
        draw();
        if (g_outArg.empty()) { fprintf(stderr, "headless: --out required\n"); return 2; }
        bool ok = writeImage(g_outArg.c_str(), fb, W, H);
        printf("[headless] wrote %s (%s)\n", g_outArg.c_str(), ok ? "ok" : "FAILED");
        return ok ? 0 : 1;
    }

    if (openFramebuffer(g_fbArg) != 0) {
        fprintf(stderr, "cannot open framebuffer, exiting\n");
        return 1;
    }
    evFd = openKeyboard(g_evdevArg);
    if (evFd < 0) fprintf(stderr, "[input] keyboard device not found (continuing without input)\n");
    else printf("[input] keyboard fd=%d\n", evFd);
    signal(SIGINT, onSignal);
    signal(SIGTERM, onSignal);
    signal(SIGHUP, onSignal);

    memset(downMap, 0, sizeof downMap);

    long long lastFrame = nowMs();
    long long lastEmu = lastFrame;
    double accCycles = 0;
    long long fpsWindowStart = lastFrame;
    int fpsFrames = 0;
    double fpsValue = 0;

    draw();
    presentFb();

    while (g_running) {
        long long now = nowMs();
        pollInput();
        now = nowMs();

        if (machineReady && vm && !st.paused && !st.menu.open) {
            double elapsed = (double)(now - lastEmu);
            if (elapsed < 0) elapsed = 0;
            if (elapsed > 100) elapsed = 100;
            accCycles += elapsed * (vm->clockHz() / 1000.0) * SPEEDS[st.speedIdx];
        }
        lastEmu = now;
        if (machineReady && vm && !st.paused && !st.menu.open) {
            uint32_t todo = (uint32_t)accCycles;
            accCycles -= todo;
            while (todo > 0) {
                uint32_t chunk = todo > 40000 ? 40000 : todo;
                vm->run(chunk);
                todo -= chunk;
                if (!g_running) break;
            }
        } else {
            accCycles = 0;
        }

        if (now - lastFrame >= 33) {
            fpsFrames++;
            if (now - fpsWindowStart >= 1000) {
                fpsValue = fpsFrames * 1000.0 / (double)(now - fpsWindowStart);
                fpsWindowStart = now;
                fpsFrames = 0;
                st.fps = fpsValue;
            }
            draw();
            presentFb();
            lastFrame = now;
        }

        // sleep until next event or frame
        long long waitMs = 33 - (nowMs() - lastFrame);
        if (waitMs < 1) waitMs = 1;
        if (evFd >= 0) {
            struct timeval tv;
            tv.tv_sec = waitMs / 1000;
            tv.tv_usec = (waitMs % 1000) * 1000;
            fd_set fds;
            FD_ZERO(&fds);
            FD_SET(evFd, &fds);
            select(evFd + 1, &fds, nullptr, nullptr, &tv);
        } else {
            usleep(waitMs * 1000);
        }
    }

    saveConfig();
    if (fbMem) munmap(fbMem, fbMemLen);
    if (fbFd >= 0) close(fbFd);
    if (evFd >= 0) close(evFd);
    printf("[pockemul-zero] exit\n");
    return 0;
}