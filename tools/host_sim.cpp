// Host-side reproduction harness for the G850 ROM keyboard behaviour.
#include "../src/core/g850.h"
#include <cstdio>
#include <cstring>
#include <vector>
#include <string>
using g850::Machine;

static const uint32_t HZ = 8000000;

static void runMs(Machine &m, int ms) { m.run((uint32_t)(HZ / 1000) * ms); }

static void tap(Machine &m, int k, int holdMs = 60, int gapMs = 60) {
    m.key(k, true); runMs(m, holdMs);
    m.key(k, false); runMs(m, gapMs);
}

static int keyFor(char c) {
    switch (c) {
    case 'Q': return Machine::GK_Q; case 'W': return Machine::GK_W; case 'E': return Machine::GK_E;
    case 'R': return Machine::GK_R; case 'T': return Machine::GK_T; case 'Y': return Machine::GK_Y;
    case 'U': return Machine::GK_U; case 'I': return Machine::GK_I; case 'O': return Machine::GK_O;
    case 'P': return Machine::GK_P; case 'A': return Machine::GK_A; case 'S': return Machine::GK_S;
    case 'D': return Machine::GK_D; case 'F': return Machine::GK_F; case 'G': return Machine::GK_G;
    case 'H': return Machine::GK_H; case 'J': return Machine::GK_J; case 'K': return Machine::GK_K;
    case 'L': return Machine::GK_L; case 'Z': return Machine::GK_Z; case 'X': return Machine::GK_X;
    case 'C': return Machine::GK_C; case 'V': return Machine::GK_V; case 'B': return Machine::GK_B;
    case 'N': return Machine::GK_N; case 'M': return Machine::GK_M;
    case '0': return Machine::GK_0; case '1': return Machine::GK_1; case '2': return Machine::GK_2;
    case '3': return Machine::GK_3; case '4': return Machine::GK_4; case '5': return Machine::GK_5;
    case '6': return Machine::GK_6; case '7': return Machine::GK_7; case '8': return Machine::GK_8;
    case '9': return Machine::GK_9;
    case ' ': return Machine::GK_SPACE; case '.': return Machine::GK_PERIOD; case ',': return Machine::GK_COMMA;
    case '+': return Machine::GK_PLUS; case '-': return Machine::GK_MINUS; case '*': return Machine::GK_ASTER;
    case '/': return Machine::GK_SLASH; case '=': return Machine::GK_EQUAL; case '(': return Machine::GK_LKAKKO;
    case ')': return Machine::GK_RKAKKO; case ';': return Machine::GK_SEMICOLON;
    case '\n': return Machine::GK_RETURN;
    }
    return 0;
}
static void type(Machine &m, const char *s) {
    for (; *s; s++) { int k = keyFor(*s); if (k) tap(m, k); }
}
static void dump(Machine &m, const char *tag) {
    static uint8_t px[144 * 48];
    m.pixels(px);
    printf("---- %s ---- sym=%08X pc=%04X\n", tag, (unsigned)m.symbols(), (unsigned)m.reg(8));
    for (int y = 0; y < 48; y++) {
        for (int x = 0; x < 144; x++) putchar(px[y * 144 + x] ? '#' : ' ');
        putchar('\n');
    }
}
int main(int argc, char **argv) {
    if (argc < 3) { printf("usage: host_sim <rom> <scenario>\n"); return 2; }
    FILE *f = fopen(argv[1], "rb"); if (!f) { printf("cannot open rom\n"); return 2; }
    std::vector<uint8_t> rom(1 << 20);
    size_t n = fread(rom.data(), 1, rom.size(), f); fclose(f);
    Machine m;
    if (!m.init(g850::Kind::G850, rom.data(), n)) { printf("init failed\n"); return 1; }
    m.boot(); runMs(m, 2000);
    tap(m, Machine::GK_Y); runMs(m, 500); tap(m, Machine::GK_SPACE); runMs(m, 1500); dump(m, "dismissed");
    std::string sc = argv[2];
    if (sc == "cls") {
        for (const char *p = "CLS\n"; *p; p++) {
            char tag[32]; snprintf(tag, sizeof tag, "typed %c", *p == '\n' ? '#' : *p);
            tap(m, keyFor(*p)); runMs(m, 300);
            dump(m, tag);
        }
        type(m, "ABC\n"); runMs(m, 300);
        dump(m, "after ABC<CR>");
        tap(m, Machine::GK_BREAK); runMs(m, 300);
        dump(m, "after BREAK");
        type(m, "PRINT 1\n"); runMs(m, 300);
        dump(m, "after PRINT 1");
    } else if (sc == "trace") {
        type(m, "CLS\n"); runMs(m, 300);
        dump(m, "error");
        for (int i = 0; i < 20; i++) { runMs(m, 2); printf("pc=%04X halted=%d iff1=%d im=%d\n", (unsigned)m.reg(8), 0, (unsigned)m.reg(15), (unsigned)m.reg(16)); }
        tap(m, Machine::GK_A); runMs(m, 200);
        for (int i = 0; i < 20; i++) { runMs(m, 2); printf("pc=%04X\n", (unsigned)m.reg(8)); }
        dump(m, "after A");
        tap(m, Machine::GK_SPACE); runMs(m, 200);
        dump(m, "after SPACE");
        tap(m, Machine::GK_BASIC); runMs(m, 300);
        dump(m, "after BASIC");    } else if (sc == "probe") {
        type(m, "CLS\n"); runMs(m, 400);
        static uint8_t before[144 * 48]; m.pixels(before);
        uint32_t h = 2166136261u; for (int i = 0; i < 144 * 48; i++) h = (h ^ before[i]) * 16777619u;
        printf("base hash=%08X\n", h);
        for (int k = 2; k < Machine::GK_COUNT; k++) {
            tap(m, k, 80, 120); runMs(m, 200);
            static uint8_t after[144 * 48]; m.pixels(after);
            uint32_t h2 = 2166136261u; for (int i = 0; i < 144 * 48; i++) h2 = (h2 ^ after[i]) * 16777619u;
            if (h2 != h) printf("key %d changed screen hash=%08X pc=%04X sym=%08X\n", k, h2, (unsigned)m.reg(8), (unsigned)m.symbols());
        }    } else if (sc == "left") {
        type(m, "CLS\n"); runMs(m, 400); dump(m, "error");
        tap(m, Machine::GK_LEFT); runMs(m, 300); dump(m, "after LEFT");
        type(m, "ABC\n"); runMs(m, 300); dump(m, "after ABC");
        tap(m, Machine::GK_SPACE); runMs(m, 300); dump(m, "after SPACE");
        tap(m, Machine::GK_RIGHT); runMs(m, 300); dump(m, "after RIGHT");
        type(m, "2+3\n"); runMs(m, 500); dump(m, "after 2+3");    } else if (sc == "seq") {
        type(m, "CLS\n"); runMs(m, 400); dump(m, "error");
        tap(m, Machine::GK_A); runMs(m, 200); tap(m, Machine::GK_B); runMs(m, 200); tap(m, Machine::GK_C); runMs(m, 200);
        dump(m, "after typing ABC (no enter)");
        tap(m, Machine::GK_RETURN); runMs(m, 300);
        dump(m, "after RETURN");
        tap(m, Machine::GK_LEFT); runMs(m, 200);
        dump(m, "after LEFT");
        tap(m, Machine::GK_RETURN); runMs(m, 300);
        dump(m, "after RETURN2");
        tap(m, Machine::GK_2NDF); runMs(m, 200); tap(m, Machine::GK_BASIC); runMs(m, 300);
        dump(m, "after 2ndF+BASIC");    } else if (sc == "recov") {
        for (int k = 0; k < 6; k++) {
            // fresh error each time is not trivial; instead just from error test one key then dump
            break;
        }
        type(m, "CLS\n"); runMs(m, 400); dump(m, "error");
        tap(m, Machine::GK_LEFT); runMs(m, 300); dump(m, "then LEFT");
        tap(m, Machine::GK_CLS); runMs(m, 400); dump(m, "then CLS key");
        type(m, "PRINT 1+2\n"); runMs(m, 500); dump(m, "then PRINT 1+2");
        tap(m, Machine::GK_BASIC); runMs(m, 400); dump(m, "then BASIC");
        tap(m, Machine::GK_BASIC); runMs(m, 400); dump(m, "then BASIC again");
        type(m, "CLS\n"); runMs(m, 400); dump(m, "CLS again");    } else if (sc == "beep") {
        type(m, "BEEP\n"); runMs(m, 400); dump(m, "BEEP<CR>");
        tap(m, Machine::GK_RETURN); runMs(m, 300); dump(m, "after RETURN");
        tap(m, Machine::GK_A); runMs(m, 200); dump(m, "after A");
        tap(m, Machine::GK_CLS); runMs(m, 400); dump(m, "after CLS key");
        type(m, "BEEP 3\n"); runMs(m, 600); dump(m, "BEEP 3");
    } else if (sc == "beep2") {
        type(m, "BEEP\n"); runMs(m, 400);
        tap(m, Machine::GK_LEFT); runMs(m, 300); dump(m, "after LEFT");
        type(m, "\n"); runMs(m, 300); dump(m, "after LEFT+CR");
    } else if (sc == "basic") {
        // RUN -> PRO via BASIC key, type 10 PRINT 123, back to RUN, RUN
        tap(m, Machine::GK_BASIC); runMs(m, 300);
        dump(m, "after BASIC key");
    }
    return 0;
}