// hd44352.cpp - Hitachi HD44352A01 LCD controller (nibble protocol on 8-bit host port)
// Reference: CASIO PB-1000 emulator lcd.pas (P. Piatek). HD44352A01 variant.
#include "hd44352.h"
#include <cstdio>
#include <cstdlib>

namespace {
const uint16_t kOnTable[16] = {
    8192, 4, 8, 16, 32, 64, 128, 256, 512, 1024, 2048, 2048, 4096, 4096, 4096, 4096
};

inline uint8_t nexus(uint8_t x, uint8_t y, uint8_t kind)
{
    switch (kind & 7) {
    case 0: x = (uint8_t)(~x) & y; break;
    case 1: x ^= y; break;
    case 2: case 6: x = 0; break;
    case 3: x &= (uint8_t)~y; break;
    case 4: x = y; break;
    case 5: x |= y; break;
    default: break;
    }
    return x & 0x0f;
}
} // namespace

CHD44352::CHD44352()
{
    memset(charset, 0, sizeof charset);
    on_timer_rate = 8192;
    Reset();
}

bool CHD44352::loadCharset(const uint8_t *data, size_t n)
{
    Reset();
    memset(charset, 0, sizeof charset);
    if (!data || n < 0x800) return false;
    memcpy(charset, data, 0x800);
    return true;
}

bool CHD44352::init(const char *charsetPath)
{
    if (!charsetPath) return false;
    FILE *f = fopen(charsetPath, "rb");
    if (!f) return false;
    uint8_t buf[0x800];
    size_t n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    if (n != sizeof buf) return false;
    return loadCharset(buf, n);
}

void CHD44352::lcdInitState()
{
    memset(nb, 0, sizeof nb);
    memset(par, 0, sizeof par);
    state = 0;
    index = 0;
    on_timer_rate = 8192;
    char_width = 8;
    visible = 0;
    for (int j = 0; j < 2; j++) {
        memset(cur_nib[j], 0, sizeof cur_nib[j]);
        cur_offset[j] = 0;
        cur_page_bit[j] = 0;
        cur_col[j] = 0;
        cur_row[j] = 0;
    }
    cursor_mode = 0;
    data_byte = 0;
}

void CHD44352::Reset()
{
    lcdInitState();
    control_lines = 0;
}

void CHD44352::control_write(UINT8 data)
{
    control_lines = data;
}

void CHD44352::sync()
{
    state = 0;
}

UINT8 CHD44352::compute_newval(UINT8 type, UINT8 oldval, UINT8 newval)
{
    return nexus(oldval, newval, type);
}

UINT8 CHD44352::getCharNib(uint8_t code, int pos) const
{
    if (code >= 0xFC) return custom[code & 3][pos & 15];
    uint8_t b = charset[(unsigned)code * 8u + (unsigned)(pos >> 1)];
    return (pos & 1) ? (b & 0x0f) : (b >> 4);
}

UINT8 CHD44352::xfer(UINT8 data)
{
    data &= 0x0f;
    if (!(control_lines & 0x80)) {          // unpowered
        lcdInitState();
        return 0x0f;
    }
    if (!(control_lines & 0x06)) {          // not selected (CE1/CE2)
        return 0x0f;
    }
    if (control_lines & 0x01) {
        // ---- command phase ----
        if (state < 6) par[state++] = data;
        switch (par[0]) {
        case 1: case 2: case 3:             // graphic input / output / char output
            if (state == 3) index = data;
            else if (state == 4) {
                index = (uint16_t)(index + ((data & 7) << 4));
                if (index >= 96) index -= 32;
                if (data > 7) index += 96;
            } else if (state == 5) {
                index = (uint16_t)(index + 192 * (data & 3));
            }
            break;
        case 4:                             // LCD visibility
            if (state == 2) visible = data & 1;
            break;
        case 6: case 7:                     // cursor definition by graphic / char
            index = 0;
            if (state == 3) cur_offset[par[1] & 1] = data;
            break;
        case 8:                             // scroll, char width
            if (state == 2) char_width = 8 - (data & 3);
            break;
        case 9:                             // cursor visibility
            if (state == 2) cursor_mode = data;
            break;
        case 11:                            // user char definition
            index = 0;
            break;
        case 13:                            // timer frequency
            if (state == 2) on_timer_rate = kOnTable[data & 15];
            break;
        case 14: {                          // cursor position
            int c = par[1] & 1;
            if (state == 3) cur_col[c] = data;
            else if (state == 4) {
                cur_col[c] = (uint8_t)(cur_col[c] + ((data & 7) << 4));
                cur_page_bit[c] = (data > 7) ? 1 : 0;
            } else if (state == 5) {
                cur_row[c] = data & 3;
            }
            break;
        }
        default: break;
        }
        return 0x0f;
    }

    // ---- data phase ----
    switch (par[0]) {
    case 1: {                               // graphic input (read)
        index %= 768;
        uint8_t res = 0x0f;
        if ((par[1] >> 1) == 7) res = nb[par[1] & 1][index];
        index++;
        return res;
    }
    case 2: {                               // graphic output
        index %= 768;
        uint8_t &cell = nb[par[1] & 1][index ^ 1];
        cell = nexus(cell, data, par[1] >> 1);
        index++;
        return 0x0f;
    }
    case 3: {                               // character output
        if ((state & 8) == 0) data_byte = data;
        else {
            data_byte = (uint8_t)((data_byte << 4) + data);
            int n = 2 * char_width;
            for (int i = 0; i < n; i++) {
                index %= 768;
                uint8_t &cell = nb[par[1] & 1][index];
                cell = nexus(cell, getCharNib(data_byte, i), par[1] >> 1);
                index++;
            }
        }
        state ^= 8;
        return 0x0f;
    }
    case 6: {                               // cursor graphic
        index &= 0x0f;
        cur_nib[par[1] & 1][index ^ 1] = data;
        index++;
        return 0x0f;
    }
    case 7: {                               // cursor char
        if ((state & 8) == 0) data_byte = data;
        else {
            data_byte = (uint8_t)((data_byte << 4) + data);
            for (int i = 0; i < 16; i++) cur_nib[par[1] & 1][i] = getCharNib(data_byte, i);
        }
        state ^= 8;
        return 0x0f;
    }
    case 11: {                              // user char
        int cc = 0xFC | (par[2] & 3);
        custom[cc & 3][(index & 0x0f) ^ 1] = data;
        index++;
        return 0x0f;
    }
    default:
        return 0x0f;
    }
}

void CHD44352::data_write(UINT8 data)
{
    xfer(data & 0x0f);
    xfer(data >> 4);
}

UINT8 CHD44352::data_read()
{
    uint8_t lo = xfer(0);
    uint8_t hi = xfer(0);
    uint8_t r = (uint8_t)(lo | (hi << 4));
    return r;
}


void CHD44352::render(uint8_t *out) const
{
    memset(out, 0, 192 * 32);
    if (!(control_lines & 0x80) || !visible) return;

    uint8_t img[2][768];
    memcpy(img, nb, sizeof img);

    if (cursor_mode & 1) {
        uint8_t m = (uint8_t)(cursor_mode >> 1);
        for (int j = 0; j < 2; j++) {
            int n = 768 * j + 192 * cur_row[j] + (cur_page_bit[j] ? 96 : 0) + cur_col[j];
            for (int i = 0; i < 2 * char_width; i++) {
                if (cur_col[j] + i > 95) break;
                int idx = n + i;
                if (idx < 0 || idx >= 1536) break;
                uint8_t src = cur_nib[j][(cur_offset[j] - cur_col[j] + i) & 0x0f];
                img[idx / 768][idx % 768] = nexus(img[idx / 768][idx % 768], src, m);
            }
        }
    }

    for (int a = 0; a < 2; a++) {
        for (int row = 0; row < 4; row++) {
            for (int col = 0; col < 96; col++) {
                for (int hc = 0; hc < 2; hc++) {
                    uint8_t d = img[a][row * 192 + col * 2 + hc];
                    int x = a * 96 + col;
                    for (int p = 0; p < 4; p++) {
                        if (d & 8) out[(row * 8 + hc * 4 + p) * 192 + x] = 1;
                        d = (uint8_t)((d << 1) & 0x0f);
                    }
                }
            }
        }
    }
}
