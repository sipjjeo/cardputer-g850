#pragma GCC optimize ("O3")
#define Z80_PAGED 1
// PC-G850 系・PC-E200 系・PC-G815 系の本体（g800 の機種の部分を移したもの。g850.h の説明を参照）。
//
// g800 との違い
//   - メモリ: g800 は ROM の頁を 0xC000 に写していた。ここでは 16KB ごとの頁の表で指す（写さない）
//   - 時間: 通算のサイクル数で数える。run() は 1ms ごとに区切り、区切りごとにキー・タイマの割り込みを入れ、液晶の濃さを数える
//   - 液晶の走査：実機と同じく 1 行ずつ順に選び、選ばれた時刻の点・消を行ごとに数える（pixels_scan。実機に近い残像に使う）
//   - 電源 OFF 中に BREAK（ON）で boot() する
//   - boot() は RAM の先頭を写さず、ポートや液晶も代わりに初期化しない。ROM の起動処理（93ADh → 頁 1 の C000h）を通す
//   - 表示シンボルは表示開始ラインだけずらした段から読む（ROM が 790Dh だけずらして書くため）
//   - 表示 RAM の 1 段は 166 列（145 列目より右に書いても次の段に重ならない）
//   - 11 ピンは、ブザーと、ソフトウェアの SIO（COM:）の相手（sio.h。どの系統も。1 ビットの長さは系統で違う）を持つ。UART（COM1:）、プリンタ、カセットは持たない
//   - E200・G815 は g800 と同じく、起動のたびに RAM の先頭 64 バイトへ ROM ファイルの base を写し、ポートと液晶を初期化して 0000h から動かす
//
// Copyright 2011~2017 maruhiro All rights reserved.  （g800。この移植も同じ条件で配る）
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are met:
//
// 1. Redistributions of source code must retain the above copyright notice,
//    this list of conditions and the following disclaimer.
//
// 2. Redistributions in binary form must reproduce the above copyright notice,
//    this list of conditions and the following disclaimer in the documentation
//    and/or other materials provided with the distribution.
//
// THIS SOFTWARE IS PROVIDED ``AS IS'' AND ANY EXPRESS OR IMPLIED WARRANTIES,
// INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND
// FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE
// REGENTS OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
// SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
// PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS;
// OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
// WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR
// OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF
// ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
#include "g850.h"
#include <algorithm>

namespace g850 {
namespace {

constexpr int INTERRUPT_IA = 0x01, INTERRUPT_KON = 0x02, INTERRUPT_1S = 0x04;
constexpr int PIN11_OUT_FO1 = 0x01, PIN11_OUT_FO2 = 0x02, PIN11_OUT_BEEP = 0x40, PIN11_OUT_XOUT = 0x80;

// RAM の初期値（0x0000〜0x003f、g800 の base）。0x0000 の JP 0xBFF4 で ROM の起動へ
const uint8_t default_base[64] = {
    0xc3, 0xf4, 0xbf, 0x00, 0x00, 0x00, 0x00, 0x00, 0xc9, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xc9, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xc9, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xc9, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xc9, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xc9, 0x03, 0xbd, 0x00, 0x00, 0x00, 0x00, 0x00, 0xc9, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

// 表示シンボル：液晶の表示シンボルの列のビット（G850 は x=144 の行、E200 は表示 RAM の最後の列の 64 ビット）。
// 並びは両機種で同じ（C# の側の LcdGlass と同じ）。-1 はその機種に無い。E200 の値は g800（pocket_view.cpp の e200_ind）から
// G815 の値は g800（pocket_view.cpp の g815_ind）から
struct Sym { int g850, e200, g815; const char *name; };
const Sym symbols_[Machine::SymbolCount] = {
    {1, 30, 1, "RUN"}, {3, 29, 2, "PRO"}, {6, 27, 6, "TEXT"}, {11, 28, 3, "CASL"}, {16, 61, 5, "STAT"}, {21, 4, 36, "2ndF"},
    {26, 1, 35, "CAPS"}, {31, 2, 33, "KANA"}, {33, 3, 32, "SML"}, {23, 34, 40, "M"}, {36, 38, 44, "DE"}, {38, 37, 43, "G"},
    {40, 36, 42, "RAD"}, {42, 35, 34, "CONST"}, {44, 62, 39, "PRINT"}, {46, 0, 0, "BUSY"}, {47, 32, 48, "BATT"}, {-1, 33, 17, "E"},
};

constexpr uint32_t StateMagic = 0x35384750;          // "PG85"
constexpr uint32_t StateVersion = 4;                 // 2: ポート 15h、表示 RAM の 1 段を 166 列に。3: 機種の系統。4: G815 の左の制御部

} // namespace

extern "C" {
const uint8_t* z80_page[4] = {nullptr, nullptr, nullptr, nullptr};
uint8_t* z80_wpage[4] = {nullptr, nullptr, nullptr, nullptr};
}

void Machine::sync_z80_pages() {
    z80_page[0] = page_[0]; z80_page[1] = page_[1]; z80_page[2] = page_[2]; z80_page[3] = page_[3];
    z80_wpage[0] = ram_; z80_wpage[1] = ram_ + 0x4000; z80_wpage[2] = nullptr; z80_wpage[3] = nullptr;
}

const char *Machine::symbol_name(int i) { return i >= 0 && i < SymbolCount ? symbols_[i].name : ""; }

bool Machine::init(Kind kind, const uint8_t *rom, size_t size) {
    kind_ = kind;
    std::memcpy(base_, default_base, sizeof base_);
    size_t off = 0;
    if (size % 0x4000 == 64) off = 64;
    else if (size % 0x4000 != 0) return false;
    int banks = int((size - off) / 0x4000);
    if (banks < 1 || banks > 64) return false;
    rom_data_.assign(rom + off, rom + size);
    if (off) std::memcpy(base_, rom, 64);                // G850 は使わない（ハッシュにだけ入れる）。E200・G815 は boot() のたびに RAM の先頭へ写す
    ff_page_.assign(0x4000, 0xff);
    rom_banks_ = banks;
    for (int i = 0; i < rom_banks_; i++) rom_[i] = rom_data_.data() + size_t(i) * 0x4000;
    // E200・G815 は 4MHz（g800 と同じ）。G850 は 8MHz：g800 は 9MHz で数えていたが、実機の PC-G850VS の
    // ブザーの音を録音して比べると 8.03MHz だった。シリアルの 1 ビットのステート数（sio.h）も、8MHz で
    // 300〜9600 ボーになる（9MHz では 335〜10950 ボー）
    key_strobe_clear_ = kind == Kind::G850 ? 130 : 26;
    clock_ = kind == Kind::G850 ? 8000000 : 4000000;
    scan_cycles_ = uint64_t(ScanFrameStates) * clock_ / 8000000;
    scan_reset();
    sio_.states = kind == Kind::G850 ? Sio::G850States : Sio::E200States;   // 1 ビットのステートの数（sio.h）
    uint32_t h = 2166136261u;                        // FNV-1a（base と ROM の全部）
    auto mixin = [&h](const uint8_t *p, size_t n) { for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u; };
    mixin(base_, sizeof base_);
    mixin(rom_data_.data(), rom_data_.size());
    rom_hash_ = h;
    std::memset(ram_, 0, sizeof ram_);
    std::memset(vram_, 0, sizeof vram_);
    page_[0] = ram_;
    page_[1] = ram_ + 0x4000;
    page_[2] = rom_[0];
    page_[3] = rom_[0];
    sync_z80_pages();
    attach();
    return true;
}

// ---- Cardputer/MCU 移植：把外部（flash XIP）ROM 直接指到页表，不拷贝到 RAM ----
bool Machine::init_mapped(Kind kind, const uint8_t *rom, size_t size) {
    kind_ = kind;
    std::memcpy(base_, default_base, sizeof base_);
    size_t off = 0;
    if (size % 0x4000 == 64) off = 64;
    else if (size % 0x4000 != 0) return false;
    int banks = int((size - off) / 0x4000);
    if (banks < 1 || banks > 64) return false;
    if (off) std::memcpy(base_, rom, 64);
    const uint8_t *r = rom + off;
    ff_page_.assign(0x4000, 0xff);
    rom_banks_ = banks;
    for (int i = 0; i < rom_banks_; i++) rom_[i] = r + size_t(i) * 0x4000;
    key_strobe_clear_ = kind == Kind::G850 ? 130 : 26;
    clock_ = kind == Kind::G850 ? 8000000 : 4000000;
    scan_cycles_ = uint64_t(ScanFrameStates) * clock_ / 8000000;
    scan_reset();
    sio_.states = kind == Kind::G850 ? Sio::G850States : Sio::E200States;
    uint32_t h = 2166136261u;
    auto mixin = [&h](const uint8_t *p, size_t n) { for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u; };
    mixin(base_, sizeof base_);
    mixin(r, size_t(banks) * 0x4000);
    rom_hash_ = h;
    std::memset(ram_, 0, sizeof ram_);
    std::memset(vram_, 0, sizeof vram_);
    page_[0] = ram_;
    page_[1] = ram_ + 0x4000;
    page_[2] = rom_[0];
    page_[3] = rom_[0];
    sync_z80_pages();
    attach();
    return true;
}

void Machine::attach() {
    z_.read_byte = rb;
    z_.write_byte = wb;
    z_.port_in = pin;
    z_.port_out = pout;
    z_.userdata = this;
}

// ---- メモリと I/O（Z80 から）----
uint8_t Machine::rb(void *u, uint16_t a) {
    Machine *g = static_cast<Machine *>(u);
    if (!g->watch_.empty() && g->watch_[a]) g->watch_seen_ = a;   // 読み出しの監視（debug_run の間だけ印がある）
    return g->page_[a >> 14][a & 0x3fff];
}
void Machine::wb(void *u, uint16_t a, uint8_t v) {
    if (a < 0x8000) static_cast<Machine *>(u)->ram_[a] = v;
}
uint8_t Machine::pin(z80 *z, uint8_t port) {
    Machine *g = static_cast<Machine *>(z->userdata);
    g->sync_cycles();
    return uint8_t(g->inport(port));
}
void Machine::pout(z80 *z, uint8_t port, uint8_t v) {
    Machine *g = static_cast<Machine *>(z->userdata);
    g->sync_cycles();
    g->outport(port, v);
}

void Machine::sync_cycles() {
    cyc_ += uint32_t(z_.cyc - zcyc_);
    zcyc_ = z_.cyc;
}

void Machine::set_bank(int bank) {
    rom_bank_ = bank;
    page_[3] = (bank >= 0 && bank < rom_banks_) ? rom_[bank] : ff_page_.data();
    sync_z80_pages();
}

// 割り込み（IM 1 で許可されているときだけ。g800 の int1 と同じく、許可されていなければ捨てる）
void Machine::int1() {
    if (z_.interrupt_mode == 1 && z_.iff1 && z_.iff_delay == 0) z80_gen_int(&z_, 0xff);
}

// リセット。実機はリセット直後に 0000h から ROM の頁 0 が見え、8000h の JP 13ADh で 93ADh と同じ処理に入る
// （IM 1、DI、頁 1 を選び、ポート 15h のビット 6 を消し、頁 1 の FFFAh → C000h）。ここでは 93ADh から始める。
// C000h からは電池と RAM を調べ、液晶を初期化し（コントラストは 779Ch、範囲外なら既定）、RAM が壊れていれば
// 0000h〜003Fh を作り直し、「MEMORY CLEAR O.K.?」を聞く。g800 のように RAM の先頭を写したりポートを代わりに
// 初期化したりはしない。
void Machine::boot() {
    if (kind_ != Kind::G850) {
        // g800 の boot と同じ：RAM の先頭へ base（0000h の JP で ROM の起動へ）、ポートと液晶を初期化して 0000h から
        for (int i = 0; i < 64; i++) ram_[i] = base_[i];
        page_[0] = ram_;
        page_[1] = ram_ + 0x4000;
        page_[2] = rom_[0];
        set_bank(0);
        z80_init(&z_);
        attach();
        zcyc_ = z_.cyc;
        z_.sp = 0x7ff6;
        z_.interrupt_mode = 1;
        if (level_) { audio_until(cyc_); level_ = false; }
        key_strobe_ = key_strobe_last_ = 0;
        ex_bank_ = ram_bank_ = io_reset_ = 0;
        port15_ = 0;
        outport(0x11, 0);
        outport(0x12, 0);
        outport(0x14, 0);
        outport(0x15, 1);
        outport(0x16, 0xff);
        outport(0x17, 0x0f);
        outport(0x18, 0);
        outport(0x19, 0);
        outport(0x1b, 0);
        outport(0x1c, 1);
        timer_interval_cyc_ = uint64_t(388643) * clock_ / 1000000;
        timer_acc_ = 0;
        ram_[0x790d] = 0;
        lcd_x_ = lcd_y_ = lcd_x2_ = lcd_y2_ = lcd_top_ = lcd_trim_ = 0;
        lcd_disabled_ = eff_mirror_ = eff_black_ = eff_reverse_ = eff_dark_ = eff_white_ = false;
        outport(kind_ == Kind::E200 ? 0x58 : 0x50, 0xc0);
        return;
    }
    page_[0] = ram_;
    page_[1] = ram_ + 0x4000;
    page_[2] = rom_[0];
    set_bank(0);
    z80_init(&z_);
    attach();
    zcyc_ = z_.cyc;
    z_.pc = 0x93ad;
    ex_bank_ = ram_bank_ = io_reset_ = 0;
    port15_ = 0x40;
    interrupt_type_ = interrupt_mask_ = 0;
    timer_ = 0;
    timer_interval_cyc_ = uint64_t(388643) * clock_ / 1000000;
    timer_acc_ = 0;
    key_strobe_ = key_strobe_last_ = 0;
    pin11_out_ = 0;
    sio_.reset();
    if (level_) { audio_until(cyc_); level_ = false; }
    lcd_x_ = lcd_y_ = lcd_top_ = lcd_trim_ = 0;
    lcd_disabled_ = eff_mirror_ = eff_black_ = eff_reverse_ = eff_dark_ = eff_white_ = false;
}

// ---- 実行 ----
// 1ms ごとに区切る。区切りの終わりにキーとタイマの割り込みを入れ、液晶を数える
void Machine::run(uint32_t cycles) {
    const uint32_t step = clock_ / 1000;
    while (cycles > 0) {
        uint32_t n = std::min(cycles, step);
        slice(n);
        cycles -= n;
    }
    sio_.tx_poll(cyc_);                              // 最後に送ったバイトも、時間が過ぎていればバイトにする
    audio_until(cyc_);
}

void Machine::slice(uint32_t cycles) {
    uint64_t target = cyc_ + cycles;
    while (cyc_ < target) {
        if (z_.halted) { cyc_ = target; break; }   // HALT 中（OFF も）は割り込みまで時間だけ進める
        z80_run(&z_, z_.cyc + uint32_t(target - cyc_));
        sync_cycles();
    }
    slice_tail(cycles);
}

// 1 ミリ秒の区切りの終わり：キー・タイマの割り込み、液晶の濃さを数える
void Machine::slice_tail(uint32_t cycles, bool debugging) {
    // キーの割り込みは、受け付けられるまで残す（キーが押されたままで、マスクされていない間）。
    // 区切りの終わりで一度だけ渡して捨てると、ROM の DI のあいだに押されたキーが読まれず、4 MHz の機種でときどき
    // 打ったキーが抜けた（行番号の数字が抜けて別の行を上書きするなど）
    if (int_ia_) {
        bool down = false;
        for (int i = 0; i < 10; i++) if (key_matrix_[i]) down = true;
        if (!(interrupt_mask_ & INTERRUPT_IA) || !down) int_ia_ = int_ia_told_ = false;
        else {
            // 要因のビットは 1 回だけ立てる（待っているあいだに OUT (16h) で消されても、立て直さない）
            if (!int_ia_told_) { interrupt_type_ |= INTERRUPT_IA; int_ia_told_ = true; }
            if (z_.interrupt_mode == 1 && z_.iff1 && z_.iff_delay == 0) { int1(); int_ia_ = int_ia_told_ = false; }
        }
    }
    if (int_kon_) {
        if (interrupt_mask_ & INTERRUPT_KON) { interrupt_type_ |= INTERRUPT_KON; int1(); }
        int_kon_ = false;
    }
    timer_acc_ += cycles;
    if (timer_interval_cyc_ && timer_acc_ >= timer_interval_cyc_) {
        timer_acc_ %= timer_interval_cyc_;
        if (interrupt_mask_ & INTERRUPT_1S) {
            timer_ ^= 0x01;
            interrupt_type_ |= INTERRUPT_1S;
            int1();
        }
    }
    // HALT 中に受け付けられる割り込みは、ここで受け付ける。実機は HALT の次の命令より先に割り込みの処理へ入り、
    // 戻り先は HALT の次（halted を消すだけだと、次の命令を 1 つ実行してから受け付けていた。EI・HALT・DI では受け付けない）。
    // デバッガで動かしているときは、呼び出しの記録にも入れる（step_one と同じ）
    if (z_.int_pending && z_.iff1 && z_.halted) {
        const uint16_t pc = z_.pc, sp = z_.sp;
        z80_take_interrupts(&z_);
        sync_cycles();
        if (debugging && uint16_t(sp - 2) == z_.sp && z_.pc != pc) frames_.push_back({pc, z_.pc, z_.sp, 1});
    }
#ifndef G850_MCU
    sample_acc_ += cycles;
    if (sample_acc_ >= clock_ / 1000) { sample_acc_ = 0; sample(); }
    scan_until(cyc_);
#endif
}

// 液晶の走査：行 0 から順に、1 周 scan_cycles_ ステートで 1 行ずつ選ぶ。cyc までに選ばれた行を、今の表示で数える。
// 表示が変わるのはポートに書いたときだけなので、書く前（outport）と区切りの終わりに呼べば、選ばれた時刻の表示で数えられる
#ifndef G850_MCU
void Machine::scan_until(uint64_t cyc) {
    const int rows = height();
    if (cyc > scan_next_ + 4 * scan_cycles_) {       // 状態の読み込みなどで時間が飛んだら、追いかけずにそこから
        scan_frame_ = cyc; scan_row_ = 0; scan_next_ = cyc;
    }
    while (scan_next_ <= cyc) {
        const int y = scan_row_;
        uint8_t *last = scan_last_ + y * Width;
        if (scan_count_[y] < 60000) {
            scan_count_[y]++;
            uint16_t *lit = scan_lit_ + y * Width;
            for (int x = 0; x < Width; x++) { last[x] = dot(x, y) ? 1 : 0; lit[x] += last[x]; }
        }
        if (++scan_row_ >= rows) { scan_row_ = 0; scan_frame_ += scan_cycles_; }
        scan_next_ = scan_frame_ + scan_cycles_ * uint64_t(scan_row_) / uint64_t(rows);
    }
}

void Machine::scan_reset() {
    std::memset(scan_lit_, 0, sizeof scan_lit_);
    std::memset(scan_count_, 0, sizeof scan_count_);
    scan_frame_ = scan_next_ = cyc_;
    scan_row_ = 0;
}

void Machine::sample() {
    if (samples_ >= 60000) return;
    samples_++;
    const int h = height();
    for (int y = 0; y < h; y++)
        for (int x = 0; x < Width; x++)
            if (dot(x, y)) lit_[y * Width + x]++;
}
#else
void Machine::scan_until(uint64_t cyc) { (void)cyc; }
void Machine::scan_reset() { scan_frame_ = scan_next_ = cyc_; scan_row_ = 0; }
void Machine::sample() {}
#endif

// ---- キー ----
void Machine::key_press(int k) {
    if (k >= GK_OFF && k <= GK_CLS) {
        int i = k - 1;
        if (key_matrix_[i / 8] & (1 << (i % 8))) return;
        int_ia_ = true; int_ia_told_ = false;   // 新しく押されたキーは、要因のビットを立て直す
        key_matrix_[i / 8] |= 1 << (i % 8);
    } else if (k == GK_BREAK) {
        if (key_break_) return;
        int_kon_ = true;
        key_break_ |= 0x80;
    } else if (k == GK_SHIFT) {
        key_shift_ |= 0x01;
    }
}

void Machine::key_release(int k) {
    if (k >= GK_OFF && k <= GK_CLS) {
        int i = k - 1;
        key_matrix_[i / 8] &= ~(1 << (i % 8));
    } else if (k == GK_BREAK) {
        key_break_ &= ~0x80;
    } else if (k == GK_SHIFT) {
        key_shift_ &= ~0x01;
    }
}

void Machine::key(int code, bool down) {
    if (code < 1 || code >= GK_COUNT) return;
    if (down && code == GK_BREAK && !down_[GK_BREAK] && off()) boot();   // 電源 OFF 中の ON
    if (down && !down_[code]) key_press(code);
    else if (!down && down_[code]) key_release(code);
    down_[code] = down;
}

void Machine::release_keys() {
    for (int k = 1; k < GK_COUNT; k++) if (down_[k]) key(k, false);
}

// ---- ブザー ----
void Machine::audio_until(uint64_t cyc) {
    if (cyc <= audio_cyc_) return;
    audio_phase_ += (cyc - audio_cyc_) * 48000u;
    audio_cyc_ = cyc;
    while (audio_phase_ >= clock_) {
        audio_phase_ -= clock_;
        int next = (aw_ + 1) % AudioLen;
        if (next == ar_) continue;                 // 満杯なら捨てる
        audio_[aw_] = level_;
        aw_ = next;
    }
}

int Machine::audio(uint8_t *levels, int max) {
    int n = 0;
    while (n < max && ar_ != aw_) { levels[n++] = audio_[ar_]; ar_ = (ar_ + 1) % AudioLen; }
    return n;
}

// ---- 液晶 ----
bool Machine::dot(int x, int y) const {
    if (lcd_disabled_) return false;               // 表示 OFF（G850 は 24h、E200・G815 は 3Eh。電源 OFF で ROM が送る）
    if (kind_ == Kind::G815) {
        // G815 の液晶は 144x32 のドットが行間・字間なしに並ぶ（表示 RAM の 1 段 145 列の 0〜143 がそのまま）
        if (x >= Width || y >= 32) return false;
        return (vram_[(y / 8) * G815VramWidth + x] >> (y % 8)) & 1;
    }
    if (kind_ == Kind::E200) {
        // 字は 6x8 の升の左上 5x7 に置く（升の右 1 列・下 1 行は字の間で、ドットが無い）。表示 RAM は字ごとに 5 列
        int col = x / 6, xx = x % 6, row = y / 8, yy = y % 8;
        if (xx == 5 || yy == 7 || col >= 24 || row >= 4) return false;
        return (vram_[row * E200VramWidth + col * 5 + xx] >> yy) & 1;
    }
    if (eff_black_) return true;
    if (eff_white_) return false;
    int row = ((y + lcd_top_) / 8) % 8, mask = 1 << ((y + lcd_top_) % 8);
    return bool(vram_[row * VramWidth + x] & mask) != eff_reverse_;
}

void Machine::pixels(uint8_t *out) const {
#ifdef G850_MCU
    const int Height = height();
    if (lcd_disabled_) { std::memset(out, 0, size_t(Width * Height)); return; }
    if (eff_black_)   { std::memset(out, 1, size_t(Width * Height)); return; }
    if (eff_white_)   { std::memset(out, 0, size_t(Width * Height)); return; }
    const bool rev = eff_reverse_;
    for (int y = 0; y < Height; y++) {
        const int row = ((y + lcd_top_) / 8) % 8;
        const uint8_t bit = uint8_t(1 << ((y + lcd_top_) % 8));
        const uint8_t *vr = &vram_[row * VramWidth];
        uint8_t *o = out + y * Width;
        for (int x = 0; x < Width; x++) o[x] = ((vr[x] & bit) != 0) != rev;
    }
#else
    const int Height = height();
    for (int y = 0; y < Height; y++)
        for (int x = 0; x < Width; x++) out[y * Width + x] = dot(x, y);
#endif
}

#ifndef G850_MCU
void Machine::pixels_duty(uint8_t *out) {
    const int Height = height();
    if (samples_ == 0) {
        for (int y = 0; y < Height; y++)
            for (int x = 0; x < Width; x++) out[y * Width + x] = dot(x, y) ? 255 : 0;
        return;
    }
    for (int i = 0; i < Width * Height; i++) out[i] = uint8_t(lit_[i] * 255u / samples_);
    std::memset(lit_, 0, sizeof lit_);
    samples_ = 0;
}

void Machine::pixels_scan(uint8_t *out) {
    const int Height = height();
    for (int y = 0; y < Height; y++) {
        const uint32_t n = scan_count_[y];
        for (int x = 0; x < Width; x++) {
            const int i = y * Width + x;
            out[i] = n ? uint8_t(scan_lit_[i] * 255u / n) : uint8_t(scan_last_[i] ? 255 : 0);
        }
    }
    std::memset(scan_lit_, 0, sizeof scan_lit_);
    std::memset(scan_count_, 0, sizeof scan_count_);
}
#else
void Machine::pixels_duty(uint8_t *out) { pixels(out); }
void Machine::pixels_scan(uint8_t *out) { pixels(out); }
#endif

uint32_t Machine::symbols() const {
    uint32_t bits = 0;
    if (lcd_disabled_) return 0;
    if (kind_ != Kind::G850) {
        const int w = kind_ == Kind::E200 ? E200VramWidth : G815VramWidth;
        for (int i = 0; i < SymbolCount; i++) {
            int y = kind_ == Kind::E200 ? symbols_[i].e200 : symbols_[i].g815;
            if (y >= 0 && ((vram_[(y / 8) * w + w - 1] >> (y % 8)) & 1)) bits |= 1u << i;
        }
        return bits;
    }
    for (int i = 0; i < SymbolCount; i++) {
        if (symbols_[i].g850 < 0) continue;
        // シンボルも画面の行と同じく表示開始ラインだけずれる（ROM は 790Dh だけずらした段に書く）
        int y = (symbols_[i].g850 + lcd_top_) % 64;
        bool on = (vram_[(y / 8) * VramWidth + SymbolColumn] >> (y % 8)) & 1;
        if (eff_black_) on = true;
        if (eff_white_) on = false;
        if (on) bits |= 1u << i;
    }
    return bits;
}

void Machine::out40(int x) {
    switch (x & 0xf0) {
    case 0x00: lcd_x_ = (lcd_x_ & 0xf0) | (x & 0x0f); break;
    case 0x10: lcd_x_ = ((x << 4) & 0xf0) | (lcd_x_ & 0x0f); break;
    case 0x20:
        if (x == 0x24) lcd_disabled_ = true;
        else if (x == 0x25) lcd_disabled_ = false;
        break;
    case 0x30: timer_interval_cyc_ = uint64_t(16192) * ((x & 0x0f) + 1) * clock_ / 1000000; break;
    case 0x40: case 0x50: case 0x60: case 0x70: lcd_top_ = x - 0x40; break;
    case 0x80: case 0x90: lcd_contrast_ = x - 0x80; break;
    case 0xa0:
        switch (x) {
        case 0xa0: eff_mirror_ = false; break;
        case 0xa1: eff_mirror_ = true; break;
        case 0xa4: eff_black_ = false; break;
        case 0xa5: eff_black_ = true; eff_white_ = false; break;
        case 0xa6: eff_reverse_ = false; break;
        case 0xa7: eff_reverse_ = true; break;
        case 0xa8: eff_dark_ = true; break;
        case 0xa9: eff_dark_ = false; break;
        case 0xae: eff_white_ = true; eff_black_ = false; break;
        case 0xaf: eff_white_ = false; break;
        }
        break;
    case 0xb0: lcd_y_ = x & 0x0f; break;
    case 0xc0: lcd_trim_ = x & 0x0f; break;
    case 0xe0: if (x == 0xe2) lcd_contrast_ = 0; break;
    default: break;
    }
}

// ---- E200 の液晶（g800 の e200_off・out58_e200 と同じ）----
// 液晶の制御部は 60 列 × 8 段。段 0〜3 が字の行 0〜3 の左半分、段 4〜7 が右半分を右から逆に受け持つ。
// 列 3Ch は表示シンボル。表示開始の段（begin）が変わると、表示 RAM を並べ直す
int Machine::e200_off(int x, int row, int begin) const {
    row = (row - begin + 8) % 8;
    if (x == 0x3c) return row * E200VramWidth + (E200VramWidth - 1);
    if (row < 4) return row * E200VramWidth + x;
    return (row - 4) * E200VramWidth + (E200VramWidth - x - 2);
}

void Machine::out58(int v) {
    switch (v & 0xc0) {
    // 3Eh = 表示 OFF、3Fh = 表示 ON（ROM は電源 OFF で 3Eh を送る。ON は起動で戻る）
    case 0x00: if ((v & 0x3e) == 0x3e) lcd_disabled_ = !(v & 1); break;
    case 0x40: lcd_x_ = v & 0x3f; break;
    case 0x80: lcd_y_ = v & 0x07; break;
    case 0xc0: {
        uint8_t tmp[sizeof vram_];
        std::memcpy(tmp, vram_, sizeof vram_);
        int prev = lcd_begin_;
        lcd_begin_ = (v >> 3) & 0x07;
        for (int row = 0; row < 8; row++)
            for (int x = 0; x < 0x3d; x++) vram_[e200_off(x, row, lcd_begin_)] = tmp[e200_off(x, row, prev)];
        break;
    }
    }
}

int Machine::inport_e200(int a) {
    switch (a) {
    case 0x51: case 0x59: return 0;
    case 0x57: case 0x5b:
        // 読み出しは 1 列前の値を返して列を進める。列 0 の空読みも列を進める（進めないと列 0 が読めない）
        if (lcd_x_ == 0) { lcd_x_++; return 0; }
        if (lcd_x_ < 0x3d && lcd_y_ < 8) return vram_[e200_off(lcd_x_++ - 1, lcd_y_, lcd_begin_)];
        return 0;
    }
    return -1;
}

bool Machine::outport_e200(int a, int v) {
    switch (a) {
    case 0x50: case 0x58: out58(v); return true;
    case 0x56: case 0x5a:
        if (lcd_x_ < 0x3d && lcd_y_ < 8) vram_[e200_off(lcd_x_++, lcd_y_, lcd_begin_)] = uint8_t(v);
        return true;
    }
    return false;
}

// ---- G815 の液晶（g800 の g815_off・out50_g815 と同じ）----
// 制御部は左右に 2 つ。左（ポート 54h・56h・57h）は列 0〜3Bh、右（58h・5Ah・5Bh）は列 3Ch〜48h と表示シンボルの列 7Bh。
// 50h・52h は両方へ。並び方は E200 と同じく、段 4〜7 が右半分を逆に受け持つ
int Machine::g815_off(int x, int row, int begin) const {
    row = (row - begin + 8) % 8;
    if (x == 0x7b) return row * G815VramWidth + (G815VramWidth - 1);
    if (row < 4) return row * G815VramWidth + x;
    return (row - 4) * G815VramWidth + (G815VramWidth - x - 2);
}

void Machine::out50(int v) {
    switch (v & 0xc0) {
    case 0x00: if ((v & 0x3e) == 0x3e) lcd_disabled_ = !(v & 1); break;   // 表示 OFF・ON（out58 と同じ）
    case 0x40: lcd_x2_ = lcd_x_ = v & 0x3f; break;
    case 0x80: lcd_y2_ = lcd_y_ = v & 0x07; break;
    case 0xc0: {
        int prev = lcd_begin_;
        lcd_begin_ = (v >> 3) & 0x07;
        uint8_t tmp[sizeof vram_];
        std::memcpy(tmp, vram_, sizeof vram_);
        for (int row = 0; row < 8; row++)
            for (int x = 0; x < 0x49; x++) vram_[g815_off(x, row, lcd_begin_)] = tmp[g815_off(x, row, prev)];
        break;
    }
    }
}

int Machine::inport_g815(int a) {
    switch (a) {
    case 0x51: case 0x55: case 0x59: return 0;
    case 0x57:
        // 列 0 の空読みも列を進める（inport_e200 と同じ）
        if (lcd_x2_ == 0) { lcd_x2_++; return 0; }
        if (lcd_x2_ - 1 < 0x3c && lcd_y2_ < 8) return vram_[g815_off(lcd_x2_++ - 1, lcd_y2_, lcd_begin_)];
        return 0;
    case 0x5b:
        if (lcd_x_ == 0) { lcd_x_++; return 0; }
        if (0x3c + lcd_x_ - 1 < 0x49 && lcd_y_ < 8) return vram_[g815_off(0x3c + lcd_x_++ - 1, lcd_y_, lcd_begin_)];
        return 0;
    }
    return -1;
}

bool Machine::outport_g815(int a, int v) {
    switch (a) {
    case 0x50: out50(v); return true;
    case 0x54:
        switch (v & 0xc0) {
        case 0x40: lcd_x2_ = v & 0x3f; break;
        case 0x80: lcd_y2_ = v & 0x07; break;
        case 0xc0: out50(v); break;
        }
        return true;
    case 0x58:
        switch (v & 0xc0) {
        case 0x40: lcd_x_ = v & 0x3f; break;
        case 0x80: lcd_y_ = v & 0x07; break;
        case 0xc0: out50(v); break;
        }
        return true;
    case 0x52: case 0x56: case 0x5a:
        if (a != 0x5a && lcd_x2_ < 0x3c && lcd_y2_ < 8) vram_[g815_off(lcd_x2_++, lcd_y2_, lcd_begin_)] = uint8_t(v);
        if (a != 0x56 && (0x3c + lcd_x_ < 0x49 || 0x3c + lcd_x_ == 0x7b) && lcd_y_ < 8)
            vram_[g815_off(0x3c + lcd_x_++, lcd_y_, lcd_begin_)] = uint8_t(v);
        return true;
    }
    return false;
}

// ---- ポート ----
int Machine::inport(int a) {
    if (kind_ == Kind::E200 || kind_ == Kind::G815) {
        int v = kind_ == Kind::E200 ? inport_e200(a) : inport_g815(a);
        if (v >= 0) return v;
        if (a == 0x15) return 0;
    } else if (a >= 0x40 && a <= 0x5f) {
        if (!(a & 1)) return 0;
        if (lcd_x_ == 0) { lcd_x_++; return 0x10; }
        if (lcd_y_ >= 8) return 0xff;
        if (lcd_x_ < VramWidth - 1) return vram_[lcd_y_ * VramWidth + lcd_x_++ - 1];
        return 0xff;
    }
    if (kind_ == Kind::G850) {
        if (a == 0x69) return rom_bank_;
        if (a >= 0x60 && a <= 0x6f) return 0;      // 11 ピンなど（未対応）
    }
    switch (a) {
    case 0x10: {
        if (cyc_ - key_strobe_last_cyc_ > key_strobe_clear_) key_strobe_ = key_strobe_last_;
        int key = 0;
        for (int i = 0; i < 10; i++) if (key_strobe_ & (1 << i)) key |= key_matrix_[i];
        key_strobe_ = key_strobe_last_;
        return key;
    }
    case 0x11: case 0x12: return 0;
    case 0x13: return (key_strobe_ & 0x08) ? key_shift_ : 0;
    case 0x14: return timer_;
    case 0x15: return port15_;
    case 0x16: return interrupt_type_;
    case 0x17: return interrupt_mask_;
    case 0x18: return pin11_out_;
    case 0x19: return ((ex_bank_ & 0x07) << 4) | (rom_bank_ & 0x0f);
    case 0x1a: return 0;
    case 0x1b: return ram_bank_;
    case 0x1c: return 0;
    case 0x1d: return 0x08;                         // 電池は十分
    case 0x1e: return 0;
    case 0x1f: {
        // The SIO's other end: CTS (bit 1) up while the machine holds DTR (18h bit 1) up, RXD (bit 2) as
        // sio.h makes it, while RTS and DTR are up and XOUT down (18h = 03h, as SIORXON leaves it).
        // The same pins are the CE-126P's ACK and BUSY: the ROM looks for a printer with XOUT up and DOUT
        // (= DTR) down (§23.5.1), and finds none so, as with nothing on the pins.
        // SIO の相手：DTR（18h の bit 1）が上がっている間 CTS（bit 1）を上げる。RXD（bit 2）は、RTS と DTR が上がり XOUT が
        // 下がっているとき（18h = 03h。SIORXON の値）に sio.h が出す。同じピンは CE-126P の ACK・BUSY でもあり、
        // ROM は XOUT を上げ DOUT（= DTR）を下げてプリンタを探すので、何もつないでいないときと同じに「ない」となる。
        int v = key_break_ | pin11_in_;
        if (sio_.connected) {
            if (pin11_out_ & PIN11_OUT_FO2) v |= 0x02;
            if (sio_.rx_level(cyc_, (pin11_out_ & (PIN11_OUT_FO1 | PIN11_OUT_FO2 | PIN11_OUT_XOUT)) == (PIN11_OUT_FO1 | PIN11_OUT_FO2), ram_)) v |= 0x04;
        }
        return v;
    }
    }
    return 0x78;
}

void Machine::outport(int a, int v) {
    scan_until(cyc_);                                // 走査が今までに通った行は、書き換える前の表示で数える
    if (kind_ == Kind::E200) {
        if (outport_e200(a, v)) return;
    } else if (kind_ == Kind::G815) {
        if (outport_g815(a, v)) return;
    } else if (a >= 0x40 && a <= 0x5f) {
        if (!(a & 1)) out40(v);
        else if (lcd_x_ < VramWidth && lcd_y_ < 8) vram_[lcd_y_ * VramWidth + lcd_x_++] = uint8_t(v);
        return;
    }
    if (kind_ == Kind::G850 && a == 0x69) { set_bank(v); return; }
    switch (a) {
    case 0x11:
        if (cyc_ - key_strobe_last_cyc_ > key_strobe_clear_) key_strobe_ = 0;
        // 11h（行 0〜7）と 12h（行 8・9）は別のラッチ。片方を書いても、もう片方の行は残す
        key_strobe_last_ = (key_strobe_last_ & 0x300) | v;
        key_strobe_ |= key_strobe_last_;
        key_strobe_last_cyc_ = cyc_;
        if (v & 0x10) interrupt_type_ |= INTERRUPT_IA;
        break;
    case 0x12:
        if (cyc_ - key_strobe_last_cyc_ > key_strobe_clear_) key_strobe_ = 0;
        key_strobe_last_ = (key_strobe_last_ & 0xff) | ((v & 0x03) << 8);
        key_strobe_ |= key_strobe_last_;
        key_strobe_last_cyc_ = cyc_;
        break;
    case 0x14: timer_ = 0; break;
    case 0x15: port15_ = v; break;
    case 0x16: interrupt_type_ &= ~v & 0x0f; break;
    case 0x17: interrupt_mask_ = v; break;
    case 0x18: {
        pin11_out_ = v & (PIN11_OUT_FO1 | PIN11_OUT_FO2 | PIN11_OUT_BEEP | PIN11_OUT_XOUT);
        bool lv = (pin11_out_ & (PIN11_OUT_BEEP | PIN11_OUT_XOUT)) != 0;
        if (lv != level_) { audio_until(cyc_); level_ = lv; }
        sio_.tx_level((v & PIN11_OUT_XOUT) != 0, cyc_, ram_);   // TXD（sio.h）
        break;
    }
    case 0x19:
        if (rom_banks_ > 0) set_bank((v & 0x0f) % rom_banks_);
        ex_bank_ = (v & 0x70) >> 4;
        break;
    case 0x1b: ram_bank_ = v & 0x04; break;
    case 0x1c: io_reset_ = v; break;
    default: break;
    }
}

// ---- デバッガ ----
// 0 A, 1 F, 2 BC, 3 DE, 4 HL, 5 IX, 6 IY, 7 SP, 8 PC, 9 AF', 10 BC', 11 DE', 12 HL', 13 I, 14 R, 15 IFF1, 16 IM, 17 HALT, 18 ROM の頁
uint32_t Machine::reg(int id) const {
    const z80 &z = z_;
    uint8_t f = uint8_t((z.sf << 7) | (z.zf << 6) | (z.yf << 5) | (z.hf << 4) | (z.xf << 3) | (z.pf << 2) | (z.nf << 1) | z.cf);
    switch (id) {
    case 0: return z.a;
    case 1: return f;
    case 2: return (z.b << 8) | z.c;
    case 3: return (z.d << 8) | z.e;
    case 4: return (z.h << 8) | z.l;
    case 5: return z.ix;
    case 6: return z.iy;
    case 7: return z.sp;
    case 8: return z.pc;
    case 9: return (z.a_ << 8) | z.f_;
    case 10: return (z.b_ << 8) | z.c_;
    case 11: return (z.d_ << 8) | z.e_;
    case 12: return (z.h_ << 8) | z.l_;
    case 13: return z.i;
    case 14: return z.r;
    case 15: return z.iff1;
    case 16: return z.interrupt_mode;
    case 17: return z.halted;
    case 18: return uint32_t(rom_bank_);
    default: return 0;
    }
}

// レジスタに書く（番号は reg と同じ。15 以降は書かない）
void Machine::set_reg(int id, uint32_t v) {
    z80 &z = z_;
    switch (id) {
    case 0: z.a = uint8_t(v); break;
    case 1:
        z.sf = (v >> 7) & 1; z.zf = (v >> 6) & 1; z.yf = (v >> 5) & 1; z.hf = (v >> 4) & 1;
        z.xf = (v >> 3) & 1; z.pf = (v >> 2) & 1; z.nf = (v >> 1) & 1; z.cf = v & 1;
        break;
    case 2: z.b = uint8_t(v >> 8); z.c = uint8_t(v); break;
    case 3: z.d = uint8_t(v >> 8); z.e = uint8_t(v); break;
    case 4: z.h = uint8_t(v >> 8); z.l = uint8_t(v); break;
    case 5: z.ix = uint16_t(v); break;
    case 6: z.iy = uint16_t(v); break;
    case 7: z.sp = uint16_t(v); break;
    case 8: z.pc = uint16_t(v); break;
    case 9: z.a_ = uint8_t(v >> 8); z.f_ = uint8_t(v); break;
    case 10: z.b_ = uint8_t(v >> 8); z.c_ = uint8_t(v); break;
    case 11: z.d_ = uint8_t(v >> 8); z.e_ = uint8_t(v); break;
    case 12: z.h_ = uint8_t(v >> 8); z.l_ = uint8_t(v); break;
    case 13: z.i = uint8_t(v); break;
    case 14: z.r = uint8_t(v); break;
    default: break;
    }
}

// ---- デバッガ：ブレークポイント、1 命令、呼び出しの記録、読み出しの監視 ----
void Machine::set_breakpoints(const uint32_t *list, int count) {
    if (!list || count <= 0) { breaks_.clear(); breaks_.shrink_to_fit(); return; }
    breaks_.assign(0x10000, 0);
    for (int i = 0; i < count; i++) breaks_[list[i] & 0xffff] = 1;
}
void Machine::watch_reads(const uint32_t *list, int count, int after) {
    read_hit_ = watch_seen_ = -1;
    watch_after_ = after < 0 ? -1 : (after & 0xffff);
    if (!list || count <= 0) { watch_.clear(); watch_.shrink_to_fit(); return; }
    watch_.assign(0x10000, 0);
    for (int i = 0; i < count; i++) watch_[list[i] & 0xffff] = 1;
}

// 1 命令を実行し、呼び出しの記録を付ける。CALL・RST は積んだ戻り先が次の命令の番地のとき、割り込みは受け付けで
// SP が 2 減って PC が変わったとき、新しい記録にする。SP が記録の SP より上に戻ったら（RET など）、その記録を外す。
void Machine::step_one() {
    const uint16_t pc = z_.pc, sp = z_.sp;
    const uint8_t op = peek(pc);
    z80_exec_one(&z_);
    sync_cycles();
    while (!frames_.empty() && z_.sp > frames_.back().sp) frames_.pop_back();
    if (uint16_t(sp - 2) == z_.sp) {
        const uint16_t pushed = uint16_t(peek(z_.sp) | (peek(uint16_t(z_.sp + 1)) << 8));
        const bool call = (op == 0xcd || (op & 0xc7) == 0xc4) && pushed == uint16_t(pc + 3);
        const bool rst = (op & 0xc7) == 0xc7 && pushed == uint16_t(pc + 1);
        if (call || rst) frames_.push_back({pc, z_.pc, z_.sp, 0});
    }
    const uint16_t pc2 = z_.pc, sp2 = z_.sp;
    z80_take_interrupts(&z_);
    sync_cycles();
    if (uint16_t(sp2 - 2) == z_.sp && z_.pc != pc2) frames_.push_back({pc2, z_.pc, z_.sp, 1});
}

void Machine::debug_step() {
    if (z_.halted) {
        // HALT 中は、1 ミリ秒の区切りまで時間を進める（割り込みで起きる）。
        uint64_t end = debug_end_ > cyc_ ? debug_end_ : cyc_ + clock_ / 1000;
        cyc_ = end;
        debug_end_ = 0;
        slice_tail(clock_ / 1000, true);
        audio_until(cyc_);
        return;
    }
    debug_run(1, true, -1);
}

int Machine::debug_run(uint32_t cycles, bool resume, int depth) {
    const uint32_t len = clock_ / 1000;
    const uint64_t until = cyc_ + cycles;
    bool first = true;
    const uint16_t start = z_.pc;                  // 続行のときに飛ばすのは、止まっていた所のブレークポイントだけ
    int result = 0;
    read_hit_ = watch_seen_ = -1;
    while (cyc_ < until && result == 0) {
        if (debug_end_ <= cyc_ || debug_end_ > cyc_ + len) debug_end_ = cyc_ + len;
        const uint64_t target = std::min<uint64_t>(debug_end_, until);
        while (cyc_ < target) {
            if (z_.halted) { cyc_ = target; break; }
            if (!(first && resume && z_.pc == start) && !breaks_.empty() && breaks_[z_.pc]) { result = 2; break; }
            first = false;
            step_one();
            if (watch_seen_ >= 0) {
                const int seen = watch_seen_;
                watch_seen_ = -1;
                if (watch_after_ < 0 || z_.pc == watch_after_) { read_hit_ = seen; result = 4; break; }
            }
            if (depth >= 0 && int(frames_.size()) < depth) { result = 3; break; }
        }
        if (cyc_ >= debug_end_) slice_tail(len, true);
    }
    sio_.tx_poll(cyc_);
    audio_until(cyc_);
    return result;
}

bool Machine::debug_call(uint16_t entry, uint16_t ret) {
    if (off()) return false;
    z_.sp = uint16_t(z_.sp - 2);
    if (z_.sp < 0x8000) { ram_[z_.sp] = uint8_t(ret); ram_[uint16_t(z_.sp + 1) & 0x7fff] = uint8_t(ret >> 8); }
    z_.pc = entry;
    z_.halted = false;
    frames_.push_back({ret, entry, z_.sp, 0});
    return true;
}

// ---- 状態の保存 ----
struct Machine::StateIo {
    uint8_t *w;
    const uint8_t *r;
    size_t at, cap;
    bool ok;
    bool timeless = false;                         // 時間だけの欄（サイクル数など）を 0 で書く（比べる用）
    template <class T> void io(T &v) {
        if (at + sizeof v > cap) { ok = false; return; }
        if (w) std::memcpy(w + at, &v, sizeof v);
        else if (r) std::memcpy(&v, r + at, sizeof v);
        at += sizeof v;
    }
    // 時間とともに進むだけの欄。timeless なら 0 を書く（並びは io と同じ）
    template <class T> void time(T &v) {
        if (!(timeless && w)) { io(v); return; }
        T zero{};
        io(zero);
    }
};

void Machine::state_all(StateIo &s) {
    uint32_t magic = StateMagic, ver = StateVersion, hash = rom_hash_, kind = uint32_t(kind_);
    s.io(magic); s.io(ver); s.io(hash); s.io(kind);
    if (s.r && (magic != StateMagic || ver != StateVersion || hash != rom_hash_ || kind != uint32_t(kind_))) { s.ok = false; return; }
    z80 &z = z_;
    uint64_t zc = z.cyc;
    s.time(zc); z.cyc = (unsigned long)zc;
    s.io(z.pc); s.io(z.sp); s.io(z.ix); s.io(z.iy); s.io(z.mem_ptr);
    s.io(z.a); s.io(z.b); s.io(z.c); s.io(z.d); s.io(z.e); s.io(z.h); s.io(z.l);
    s.io(z.a_); s.io(z.b_); s.io(z.c_); s.io(z.d_); s.io(z.e_); s.io(z.h_); s.io(z.l_); s.io(z.f_);
    s.io(z.i); s.io(z.r);
    s.io(z.sf); s.io(z.zf); s.io(z.yf); s.io(z.hf); s.io(z.xf); s.io(z.pf); s.io(z.nf); s.io(z.cf);
    s.io(z.iff_delay); s.io(z.interrupt_mode); s.io(z.int_data);
    s.io(z.iff1); s.io(z.iff2); s.io(z.halted); s.io(z.int_pending); s.io(z.nmi_pending);
    s.time(cyc_);
    s.io(rom_bank_); s.io(ex_bank_); s.io(ram_bank_); s.io(io_reset_); s.io(port15_);
    s.io(interrupt_type_); s.io(interrupt_mask_);
    s.time(timer_); s.io(timer_interval_cyc_); s.time(timer_acc_);   // timer_ は 1 秒ごとに反転するだけ（電源 OFF 中も）
    s.io(key_strobe_); s.io(key_strobe_last_); s.time(key_strobe_last_cyc_);
    s.io(pin11_out_); s.io(pin11_in_); s.io(level_);
    s.io(lcd_x_); s.io(lcd_y_); s.io(lcd_x2_); s.io(lcd_y2_); s.io(lcd_begin_); s.io(lcd_top_); s.io(lcd_contrast_); s.io(lcd_trim_);
    s.io(lcd_disabled_); s.io(eff_mirror_); s.io(eff_black_); s.io(eff_reverse_); s.io(eff_dark_); s.io(eff_white_);
    s.io(vram_);
    s.io(ram_);
}

size_t Machine::state_size() const {
    StateIo s{nullptr, nullptr, 0, SIZE_MAX, true};
    const_cast<Machine *>(this)->state_all(s);
    return s.at;
}

size_t Machine::state_save(uint8_t *dst, bool timeless) const {
    StateIo s{dst, nullptr, 0, state_size(), true};
    s.timeless = timeless;
    const_cast<Machine *>(this)->state_all(s);
    return s.ok ? s.at : 0;
}

bool Machine::state_load(const uint8_t *src, size_t n) {
    if (!src || n != state_size()) return false;
    uint32_t magic = 0, ver = 0, h = 0;
    std::memcpy(&magic, src, 4); std::memcpy(&ver, src + 4, 4); std::memcpy(&h, src + 8, 4);
    if (magic != StateMagic || ver != StateVersion || h != rom_hash_) return false;
    StateIo s{nullptr, src, 0, n, true};
    state_all(s);
    // 液晶の列・段などを、ポートの処理が前提にする範囲に収める（壊れた・作られた状態ファイルで、表示 RAM の外を読み書きしないように）。
    // サイクル数が大きすぎると区切りの終わりが桁あふれして進まなくなるので、0 からにする
    lcd_x_ &= 0xff; lcd_x2_ &= 0xff; lcd_y_ &= 0x0f; lcd_y2_ &= 0x0f;
    lcd_begin_ &= 0x07; lcd_top_ &= 0x3f;
    if (cyc_ >= (uint64_t(1) << 62)) cyc_ = key_strobe_last_cyc_ = 0;
    if (z_.interrupt_mode > 2) z_.interrupt_mode = 2;   // z80.c は 3 以上で割り込みのたびに stderr へ書く
    attach();
    zcyc_ = z_.cyc;
    page_[0] = ram_;
    page_[1] = ram_ + 0x4000;
    page_[2] = rom_[0];
    set_bank(rom_bank_);
    std::memset(key_matrix_, 0, sizeof key_matrix_);
    key_break_ = key_shift_ = 0;
    std::memset(down_, 0, sizeof down_);
    int_ia_ = int_ia_told_ = int_kon_ = false;
    // SIO は状態に入れない（つないだまま）。途中の 1 文字の時刻は前の時間のものなので消す。
    // 消さないと、前の時刻に戻った状態では rx_next が未来に残り、時間が追いつくまで受信が止まる
    sio_.reset();
    sio_.rx_read = cyc_;
    audio_cyc_ = cyc_;
    audio_phase_ = 0;
    aw_ = ar_ = 0;
#ifndef G850_MCU
    std::memset(lit_, 0, sizeof lit_);
#endif
    samples_ = 0;
    scan_reset();
    return s.ok;
}

} // namespace g850
