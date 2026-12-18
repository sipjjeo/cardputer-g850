// SPDX-License-Identifier: GPL-2.0-or-later
// The other end of the 11-pin SIO of the PC-G850 series (and of the PC-E200 series, PC-G813 and
// PC-G815, see bit_states) (the ROM's own serial, COM:), as a PC on a
// cable would be: what the ROM sends on TXD is cut into bytes, and bytes given to it are put on RXD.
//
// The ROM makes the serial in software, bit by bit on ports 18h and 1Fh (pc-g850_tools
// docs/analysis/23_SIO.md §23.1.1, §23.3): TXD is 18h bit 7, RTS 18h bit 0, DTR 18h bit 1; RXD is
// 1Fh bit 2 and CTS 1Fh bit 1. The pins are RS-232C's logic: a 1 on the port is a 0 (space) on the
// line, and a 1 on CTS or RTS means ready. A byte is a start bit, 7 or 8 data bits from the lowest,
// a parity bit if set, and one or two stop bits, as the settings at 78EDh (the speed, one bit of
// bits 0-5 for 300 to 9600) and 78EEh (bit 7 eight bits, bit 6 parity, bit 5 even, bit 4 two stop
// bits) say (§23.2.2). A bit takes the ROM's waiting loop as many states as §23.3.5 counted
// (822 at 9600 up to 26,885 at 300): states, not time, so the CPU's clock does not matter.
//
// Sending (the machine's TXD): the edges written to 18h are kept from a start bit on, and the byte
// is read in the middle of each bit once the frame has gone by; a line held at space is a break,
// not a byte. Receiving (the machine's RXD): a byte waiting starts when the ROM waits for one -
// RTS and DTR up (it raises them while it receives, §23.3.3, §23.3.4) and 1Fh read again and again -
// and the level on RXD then follows from the states gone by since. One bit's time of mark goes
// between bytes. The machine decides when to read 1Fh: g850.cpp passes the pins and raises CTS while
// DTR is up (the same pins are the CE-126P's, whose search keeps DTR down and so finds nothing).
// Only the software SIO (COM:, TEXT's Sio, the monitor's R and W) is here; COM1: (the UART at
// 70h-74h) is not.
//
// 11 ピンの SIO（ROM のソフトウェアの SIO、COM:）の相手（ケーブルの先の PC）。ROM が TXD に出すものをバイトに切り、
// 渡したバイトを RXD に出す。ポート 18h・1Fh のビット、論理（ポートの 1 が線の 0）、1 文字の形、78EDh・78EEh の設定、
// 1 ビットのステートの数は、解析資料 23 章のとおり（ステートで数えるので、CPU のクロックによらない）。
// 送信は、スタートビットからの 18h の変化を残し、各ビットの真ん中の値を読む（スペースのままならブレークでバイトにしない）。受信は、
// ROM が待っているとき（RTS と DTR が上がり、1Fh を読み続けている）にバイトを始め、そこからのステートで RXD の値を決める。
// バイトの間は 1 ビット分のマーク。CTS は DTR が上がっている間だけ上げる（g850.cpp。CE-126P を探す処理は DTR を下げるので、何も見つけない）。
// UART の COM1:（70h〜74h）は持たない。PC-E200 系・PC-G813・PC-G815 も同じ形で、1 ビットのステートの数だけが違う（bit_states）。
#pragma once
#include <algorithm>
#include <cstdint>
#include <deque>
#include <vector>

namespace g850 {

struct Sio {
    static constexpr size_t MaxQueue = 0x40000;
    bool connected = false;
    std::deque<uint8_t> input;      // PC → 本体（まだ送っていないバイト）
    std::deque<uint8_t> output;     // 本体 → PC（受け取ったバイト）
    uint32_t framing_errors = 0;

    // 送信（本体の TXD）の解読
    bool tx_space = false, tx_frame = false;
    uint64_t tx_start = 0;
    uint32_t tx_bit = 0;
    int tx_data = 8, tx_parity = 0, tx_stop = 1;
    std::vector<std::pair<uint64_t, bool>> tx_edges;

    // 受信（本体の RXD）の生成
    bool rx_frame = false;
    uint64_t rx_start = 0, rx_next = 0;
    uint32_t rx_bit = 0;
    int rx_bits = 10;               // スタート + データ + パリティ + ストップ
    uint16_t rx_pattern = 0;        // ビットごとの線の値（1 = スペース = ポートの 1）。LSB がスタートビット
    uint64_t rx_read = 0;           // 最後に 1Fh を読んだサイクル
    static constexpr uint64_t PollStates = 400;   // これより短い間隔の読みを「待っている」とみる

    // The PC-E200 series, the PC-G813 and the PC-G815 have the same SIO (the same ports, bits and settings at
    // 78EDh-78EFh, read on their ROMs) but shorter waiting loops: one bit there is 10,249 states at 300 down
    // to 328 at 9600 (the start bit of FFh sent by the ROM's 1-character routine BFAFh, measured on the
    // E200, E220, G813 and G815 ROMs; the same on all four). Machine::init picks the table.
    // PC-E200 系・PC-G813・PC-G815 の SIO も同じ（ポート、ビット、78EDh〜78EFh の設定。ROM を読んで確かめた）だが、待ちのループが短い。
    // 1 ビットは 300 で 10,249、9600 で 328 ステート（ROM の 1 文字送るルーチン BFAFh が送る FFh のスタートビットを、E200・E220・G813・G815
    // の ROM で測った。4 つとも同じ）。表は Machine::init が選ぶ。
    static constexpr uint32_t G850States[6] = {26885, 13422, 6733, 3343, 1667, 822};
    static constexpr uint32_t E200States[6] = {10249, 5138, 2577, 1299, 659, 328};
    const uint32_t *states = G850States;
    // 1 ビットのステートの数（78EDh の bit 0〜5 = 300〜9600。解析資料 23 章 §23.3.5 の数えた値）。設定が読めなければ 1200。
    uint32_t bit_states(uint8_t baud) const {
        for (int i = 5; i >= 0; i--) if (baud & (1 << i)) return states[i];
        return states[2];
    }
    void reset() {
        tx_space = tx_frame = false; tx_edges.clear();
        rx_frame = false; rx_next = 0;
    }
    void connect(bool on) { reset(); connected = on; if (!on) input.clear(); }
    int send(const uint8_t *data, int length) {
        if (!connected || !data || length <= 0) return 0;
        int n = int(std::min<size_t>(size_t(length), MaxQueue - input.size()));
        for (int i = 0; i < n; i++) input.push_back(data[i]);
        return n;
    }
    int receive(uint8_t *data, int length) {
        if (!data || length <= 0) return 0;
        int n = int(std::min<size_t>(size_t(length), output.size()));
        for (int i = 0; i < n; i++) { data[i] = output.front(); output.pop_front(); }
        return n;
    }

    // ---- 本体が送る ----
    // 18h の bit 7 が変わった（space = ポートの 1）。ram は 78EDh・78EEh を読むため。
    void tx_level(bool space, uint64_t cyc, const uint8_t *ram) {
        tx_poll(cyc);
        if (!connected) { tx_space = space; return; }
        if (!tx_frame && space && !tx_space) {
            tx_frame = true; tx_start = cyc; tx_edges.clear();
            uint8_t form = ram[0x78ee];
            tx_bit = bit_states(ram[0x78ed]);
            tx_data = (form & 0x80) ? 8 : 7; tx_parity = (form & 0x40) ? 1 : 0; tx_stop = (form & 0x10) ? 2 : 1;
        }
        if (tx_frame) tx_edges.push_back({cyc, space});
        tx_space = space;
    }
    // フレームの時間が過ぎていれば、バイトに直す。
    void tx_poll(uint64_t cyc) {
        if (!tx_frame) return;
        uint64_t end = tx_start + uint64_t(tx_bit) * uint64_t(1 + tx_data + tx_parity) + tx_bit / 2;
        if (cyc < end) return;
        auto level = [&](uint64_t t) { bool v = true; for (auto &e : tx_edges) { if (e.first > t) break; v = e.second; } return v; };
        int byte = 0;
        for (int k = 0; k < tx_data; k++) if (!level(tx_start + uint64_t(tx_bit) * uint64_t(1 + k) + tx_bit / 2)) byte |= 1 << k;
        // The stop bit must be mark; a space there is no byte. Space all along is a break (the ROM holds
        // 18h bit 7 up for a while outside the SIO, seen as the RUN of a program starts); else it is
        // another speed or form, counted. A break ends when the line goes back to mark (tx_space).
        // ストップビットがスペースならバイトではない。ずっとスペースならブレーク（SIO の外でも ROM が 18h の bit 7 をしばらく上げる。
        // プログラムの RUN の始めで見た）で、数えない。そうでなければ速さか形の違いとして数える。
        if (level(end)) { if (byte != 0) framing_errors++; }
        else if (output.size() < MaxQueue) output.push_back(uint8_t(byte));
        tx_frame = false; tx_edges.clear();
    }

    // ---- 本体が受け取る ----
    // 1Fh を読んだときの RXD（1 = スペース）。rts は、受けられる印（18h が RTS と DTR を上げ XOUT を下げている）。
    bool rx_level(uint64_t cyc, bool rts, const uint8_t *ram) {
        if (!connected) return false;
        if (rx_frame) {
            uint64_t k = (cyc - rx_start) / rx_bit;
            if (k < uint64_t(rx_bits)) return (rx_pattern >> k) & 1;
            rx_frame = false; rx_next = rx_start + uint64_t(rx_bit) * uint64_t(rx_bits + 1);
        }
        // A byte begins when the ROM is waiting for one: RTS up and 1Fh read again and again in a
        // tight loop (a read on its own, such as a look at the BREAK key, would start it too early).
        // ROM が待っているとき（RTS が上がり、1Fh を短い間隔で読み続けている）にバイトを始める。1 回だけの読み（BREAK キーを見るなど）では始めない。
        bool polling = cyc - rx_read < PollStates;
        rx_read = cyc;
        if (input.empty() || !rts || cyc < rx_next || !polling) return false;
        uint8_t form = ram[0x78ee];
        rx_bit = bit_states(ram[0x78ed]);
        int data = (form & 0x80) ? 8 : 7, parity = (form & 0x40) ? 1 : 0, stop = (form & 0x10) ? 2 : 1;
        uint8_t b = input.front(); input.pop_front();
        uint16_t p = 1;                                   // スタートビット（スペース）
        int ones = 0;
        for (int k = 0; k < data; k++) { int bit = (b >> k) & 1; ones += bit; if (!bit) p |= uint16_t(1 << (1 + k)); }
        if (parity) {
            int bit = (form & 0x20) ? (ones & 1) : !(ones & 1);   // 偶数なら 1 の数を偶数に
            if (!bit) p |= uint16_t(1 << (1 + data));
        }
        rx_pattern = p; rx_bits = 1 + data + parity + stop;
        rx_frame = true; rx_start = cyc;
        return true;
    }
};

} // namespace g850
