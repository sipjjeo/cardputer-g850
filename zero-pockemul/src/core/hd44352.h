// hd44352.h - Hitachi HD44352A01 LCD controller, 8-bit host port (nibble protocol)
// Ported from the reference CASIO PB-1000 emulator lcd.pas (P. Piatek) semantics:
//   every byte written through the HD61700 LCD instructions is transferred as two
//   nibbles (low nibble first) through a nibble state machine; `sync()` (LcdSync)
//   is issued at the start of every STL/LDL instruction by the CPU core.
#pragma once
#include <cstdint>
#include <cstring>
#include <cstddef>
typedef uint8_t UINT8;
typedef uint16_t UINT16;
typedef uint32_t UINT32;

class CHD44352 {
public:
    CHD44352();
    bool init(const char *charsetPath);
    bool loadCharset(const uint8_t *data, size_t n);
    void Reset();
    UINT8 data_read();
    void data_write(UINT8 data);
    void control_write(UINT8 data);
    void sync();
    void render(uint8_t *out) const;
    static UINT8 compute_newval(UINT8 type, UINT8 oldval, UINT8 newval);

    uint32_t on_timer_rate;

    // state (exposed read-only for debug dumps)
    uint8_t control_lines;
    uint8_t char_width;
    uint8_t visible;
    uint8_t cursor_mode;
    uint16_t cursor_x[2];
    uint16_t cursor_y[2];
    uint8_t cursor_lcd[2];
    uint8_t nb[2][768];       // LCD data RAM (nibbles), HD44352A01 addressing
    uint8_t cur_nib[2][16];   // cursor patterns (nibbles)
    uint8_t custom[4][16];    // user characters $FC..$FF (nibbles)
    uint8_t charset[0x800];   // glyph ROM (each char = 8 bytes = 16 nibbles)

    uint8_t par[6];
    uint8_t state;
    uint8_t data_byte;
    uint16_t index;
    uint8_t cur_offset[2];
    uint8_t cur_col[2];
    uint8_t cur_page_bit[2];
    uint8_t cur_row[2];
    uint8_t getCharNib(uint8_t code, int pos) const;

private:
    uint8_t xfer(uint8_t data);
    void lcdInitState();
};
