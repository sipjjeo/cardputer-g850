// PC-G850 系（PC-G850 / G850S / G850V / G850VS）、PC-E200 系（PC-E200 / E220）、PC-G815 系（PC-G813 / G815）の本体。
// Z80・ROM の頁・RAM 32KB・液晶（G850 は 144x48、E200 は 5x7 の字の升 24x4 を 144x32 に置く、G815 は 144x32 のドット）・キー・タイマ・ブザー。
//
// g800（SHARP PC-E200/G815/G850 エミュレータ、maruhiro 氏、BSD-2-Clause）の機種の部分を C++ に移し、
// G850 と E200 の部分にして、液晶の濃さ・デバッガ・状態保存の口を足した。CPU は superzazu/z80（MIT）。
// 実機の ROM が要る（g800 の IOCS エミュレーションは持たない）。
//
// ROM ファイル: [64 バイトの RAM 初期値（g800 の base）] + 16KB の頁 × n（頁 0 が 0x8000、頁 n が 0xC000 の切り替え）
// 先頭の 64 バイトは読み飛ばす（RAM の 0000h〜003Fh は ROM の起動処理が作る）。
#pragma once
#include <cstdint>
#include <cstring>
#include <vector>
extern "C" {
#include "z80.h"
}
#include "sio.h"

namespace g850 {

/// 機種の系統（g800 の G800Kind）。
enum class Kind : int { G850 = 0, E200 = 1, G815 = 2 };

class Machine {
public:
    static constexpr int RamSize = 0x8000;
    static constexpr int Width = 144, MaxHeight = 48;
    static constexpr int SymbolCount = 18;
    static constexpr int VramWidth = 166;            // G850 の表示 RAM の 1 段の列数（0〜143 が画面、144 が表示シンボル、145〜165 は見えない）
    static constexpr int SymbolColumn = 144;
    static constexpr int E200VramWidth = 24 * 5 + 1; // E200 の 1 段（字 24 個 × 5 列と、表示シンボルの列）
    static constexpr int G815VramWidth = 24 * 6 + 1; // G815 の 1 段（字 24 個 × 6 列と、表示シンボルの列）

    // キー番号（g800 の GKEY_*。1〜0x50 が行列、0x51 BREAK、0x52 SHIFT）
    enum : int {
        GK_OFF = 0x01, GK_Q, GK_W, GK_E, GK_R, GK_T, GK_Y, GK_U, GK_A, GK_S, GK_D, GK_F, GK_G, GK_H, GK_J, GK_K,
        GK_Z, GK_X, GK_C, GK_V, GK_B, GK_N, GK_M, GK_COMMA, GK_BASIC, GK_TEXT, GK_CAPS, GK_KANA, GK_TAB, GK_SPACE,
        GK_DOWN, GK_UP, GK_LEFT, GK_RIGHT, GK_ANS, GK_0, GK_PERIOD, GK_EQUAL, GK_PLUS, GK_RETURN, GK_L, GK_SEMICOLON,
        GK_CONST, GK_1, GK_2, GK_3, GK_MINUS, GK_MPLUS, GK_I, GK_O, GK_INSERT, GK_4, GK_5, GK_6, GK_ASTER, GK_RCM,
        GK_P, GK_BACKSPACE, GK_PI, GK_7, GK_8, GK_9, GK_SLASH, GK_RKAKKO, GK_NPR, GK_DEG, GK_SQR, GK_SQU, GK_HAT,
        GK_LKAKKO, GK_RCP, GK_MDF, GK_2NDF, GK_SIN, GK_COS, GK_LN, GK_LOG, GK_TAN, GK_FE, GK_CLS, GK_BREAK,
        GK_SHIFT, GK_COUNT
    };

    /// ROM を受け取る（中身は写して持つ）。形が違えば false。
    bool init(Kind kind, const uint8_t *rom, size_t size);
    bool init_mapped(Kind kind, const uint8_t *rom, size_t size);
    uint32_t rom_hash() const { return rom_hash_; }
    Kind kind() const { return kind_; }
    /// 液晶のドットの行数（G850 は 48、E200・G815 は 32）。幅はどれも Width。
    int height() const { return kind_ == Kind::G850 ? 48 : 32; }
    /// 電源を入れる・RESET ボタン。CPU をリセットし、ROM の起動処理（頁 0 の 93ADh → 頁 1 の C000h）から動かす。
    /// RAM は残る。ROM が RAM を調べ、要れば先頭 64 バイトを作り直し、「MEMORY CLEAR O.K.?」を聞く。
    void boot();
    /// cycles ステートだけ進める。
    void run(uint32_t cycles);
    void key(int code, bool down);
    void release_keys();
    bool off() const { return z_.halted && !z_.iff1; }
    uint64_t cycles() const { return cyc_; }
    uint32_t clock_hz() const { return clock_; }
    int rom_banks() const { return rom_banks_; }
    uint8_t *ram() { return ram_; }
    /// 48kHz のブザーの出力（1 = H）を取り出す。
    int audio(uint8_t *levels, int max);
    /// 液晶の Width x height() のドット（1 = 点灯）。E200 は字の升の間（6 列目・8 行目）が 0、G815 は全部のドット。
    void pixels(uint8_t *out) const;
    /// 前の呼び出しから点いていた時間の割合（0〜255）。
    void pixels_duty(uint8_t *out);
    /// 前の呼び出しから、液晶の走査で行が選ばれたときに点いていた割合（0〜255）。その間に選ばれなかった行は、
    /// 最後に選ばれたときの点・消。実機の液晶は 1 行ずつ順に選び、選ばれたときの点・消を次に選ばれるまで受ける。
    void pixels_scan(uint8_t *out);
    /// 表示シンボル（symbol_name の順のビット。機種に無いものは 0）。
    uint32_t symbols() const;
    /// 表示シンボルの名前（SymbolCount 個）。
    static const char *symbol_name(int i);

    // デバッガ
    uint32_t reg(int id) const;
    void set_reg(int id, uint32_t value);
    uint8_t peek(uint16_t a) const { return page_[a >> 14][a & 0x3fff]; }
    /// 呼び出しの記録 1 つ（呼んだ番地、飛び先、積んだあとの SP、割り込みなら 1）。
    struct Frame { uint32_t site, target, sp, interrupt; };
    /// ブレークポイント（count 個の番地。0 個で全部外す）。
    void set_breakpoints(const uint32_t *list, int count);
    /// run と同じに動かし、命令の前ごとにブレークポイントを見る（resume なら最初の命令では見ない）。depth が 0 以上なら、
    /// 呼び出しの記録がそれより少なくなったら止まる。0 サイクルを使った、2 ブレークポイント、3 depth に戻った、4 読み出しの監視。
    int debug_run(uint32_t cycles, bool resume, int depth);
    /// 1 命令（HALT 中なら NOP 1 つ分）。割り込みが来ていれば、その受け付けまで。
    void debug_step();
    const std::vector<Frame> &frames() const { return frames_; }
    void clear_frames() { frames_.clear(); }
    /// entry を呼ぶ：戻り先を SP に積み、HALT を解いて飛ぶ（新しい呼び出しの記録になる）。電源 OFF なら false。
    bool debug_call(uint16_t entry, uint16_t ret);
    void set_halt(bool on) { z_.halted = on; }
    /// 読み出しの監視（count 個の番地。0 個で外す）。after が 0 以上なら、読んだ命令のあとの PC がそこのときだけ止まる。
    void watch_reads(const uint32_t *list, int count, int after);
    /// 最後の debug_run を止めた読み出しの番地（なければ -1）。
    int read_hit() const { return read_hit_; }
    uint8_t rom_byte(int bank, int offset) const { return bank >= 0 && bank < rom_banks_ ? rom_[bank][offset & 0x3fff] : 0xff; }
    /// 11 ピンの SIO の相手（PC-G850 系だけ。sio.h）。状態ファイルには入れない（つなぎ直すもの）。
    Sio &sio() { return sio_; }
    int rom_bank() const { return rom_bank_; }

    // 状態（CPU・ポート・液晶）。RAM は別。init のあとに読む。機種・ROM・形が違えば false（何も変えない）
    size_t state_size() const;
    // timeless なら、時間とともに進むだけの欄（サイクル数、タイマーの端数）を 0 にする（変わったかを比べる用。読み込みには使わない）
    size_t state_save(uint8_t *dst, bool timeless = false) const;
    bool state_load(const uint8_t *src, size_t n);

private:
    Kind kind_ = Kind::G850;
    z80 z_{};
    uint64_t cyc_ = 0;
    unsigned long zcyc_ = 0;
    uint32_t clock_ = 8000000;
    uint8_t ram_[RamSize]{};
    uint8_t base_[64]{};
    std::vector<uint8_t> rom_data_;
    std::vector<uint8_t> ff_page_;
    const uint8_t *rom_[64] = {};
    int rom_banks_ = 0;
    uint32_t rom_hash_ = 0;
    const uint8_t *page_[4] = {};

    int rom_bank_ = 0, ex_bank_ = 0, ram_bank_ = 0, io_reset_ = 0;
    // ポート 15h（11 ピンの切り替えなど）。書いた値を読み返す。ビット 6 はリセットで立ち、ROM の起動処理が消す
    int port15_ = 0;
    int interrupt_type_ = 0, interrupt_mask_ = 0;
    int timer_ = 0;
    uint64_t timer_interval_cyc_ = 0, timer_acc_ = 0;
    int key_strobe_ = 0, key_strobe_last_ = 0;
    uint64_t key_strobe_last_cyc_ = 0;
    uint32_t key_strobe_clear_ = 130;
    int key_matrix_[10] = {};
    int key_break_ = 0, key_shift_ = 0;
    bool int_ia_ = false, int_ia_told_ = false, int_kon_ = false;   // int_ia_told_: 待っているキーの割り込みの要因ビットを立てたか
    int pin11_out_ = 0, pin11_in_ = 0;
    Sio sio_;
    int lcd_x2_ = 0, lcd_y2_ = 0;                    // G815 の左半分の制御部の列・段
    int lcd_x_ = 0, lcd_y_ = 0, lcd_begin_ = 0, lcd_top_ = 0, lcd_contrast_ = 0, lcd_trim_ = 0;
    bool lcd_disabled_ = false, eff_mirror_ = false, eff_black_ = false, eff_reverse_ = false, eff_dark_ = false, eff_white_ = false;
    uint8_t vram_[VramWidth * 9]{};
    bool down_[GK_COUNT] = {};
    // 液晶の濃さ（点いていた回数と、数えた回数）
#ifndef G850_MCU
    uint16_t lit_[Width * MaxHeight]{};
#endif
    uint32_t samples_ = 0;
    uint64_t sample_acc_ = 0;
    // 液晶の走査（行ごとに、選ばれたときに点いていた回数と、選ばれた回数）。PC-G850VS の実機を撮って測った
    // 1 周 49,725 ステート（8 MHz のとき。6.19 ms、48 行）。ほかの系統も同じ時間で 1 周する（未確認）
    static constexpr uint32_t ScanFrameStates = 49725;
#ifndef G850_MCU
    uint16_t scan_lit_[Width * MaxHeight]{};
    uint8_t scan_last_[Width * MaxHeight]{};
    uint16_t scan_count_[MaxHeight]{};
#endif
    uint64_t scan_frame_ = 0, scan_next_ = 0, scan_cycles_ = 49725;
    int scan_row_ = 0;
    void scan_until(uint64_t cyc);
    void scan_reset();
    // ブザー
    bool level_ = false;
    uint64_t audio_phase_ = 0, audio_cyc_ = 0;
#ifdef G850_MCU
    static constexpr int AudioLen = 4096;
#else
    static constexpr int AudioLen = 65536;
#endif
    std::vector<uint8_t> audio_ = std::vector<uint8_t>(AudioLen);
    int aw_ = 0, ar_ = 0;

    struct StateIo;
    void state_all(StateIo &s);
    void attach();
    void sync_z80_pages();
    static uint8_t rb(void *u, uint16_t a);
    static void wb(void *u, uint16_t a, uint8_t v);
    static uint8_t pin(z80 *z, uint8_t port);
    static void pout(z80 *z, uint8_t port, uint8_t v);
    void sync_cycles();
    void int1();
    void slice(uint32_t cycles);
    void slice_tail(uint32_t cycles, bool debugging = false);
    void step_one();
    // デバッガ（ブレークポイントと読み出しの監視は 64KB の番地ごとの印。空なら使わない）
    std::vector<uint8_t> breaks_, watch_;
    std::vector<Frame> frames_;
    int watch_after_ = -1, read_hit_ = -1, watch_seen_ = -1;
    uint64_t debug_end_ = 0;                         // debug_run の今の 1 ミリ秒の区切りの終わり
    void sample();
    bool dot(int x, int y) const;
    int inport(int a);
    void outport(int a, int v);
    void set_bank(int bank);
    void key_press(int k);
    void key_release(int k);
    void audio_until(uint64_t cyc);
    void out40(int v);
    // E200 の液晶（g800 の e200_off・out58_e200）
    int e200_off(int x, int row, int begin) const;
    void out58(int v);
    int inport_e200(int a);
    bool outport_e200(int a, int v);
    // G815 の液晶（g800 の g815_off・out50_g815。左右 2 つの制御部）
    int g815_off(int x, int row, int begin) const;
    void out50(int v);
    int inport_g815(int a);
    bool outport_g815(int a, int v);
};

} // namespace g850
