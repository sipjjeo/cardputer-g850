// pockemul-zero peripherals: Qt-free ports of PockEmul's CE-126P printer and CE-152 cassette.
//
// Derived from PockEmul (https://github.com/matsumo/PockEmul, GPL-2.0-or-later):
//   src/machine/sharp/Ce126.cpp/.h  (Cce126: SSIO printer protocol, tape jack pass-through, paper text buffer)
//   src/machine/sharp/ce152.cpp/.h  (Cce152: WAV-tape deck; 16 kHz 8-bit mono recording, 5-48 kHz playback)
//   resources/ext/ce126ptable.bmp   (5x7 printer glyph ROM, see ce126_font.h)
//
// All timing is expressed in nanoseconds since machine power-on (cycle * 125 ns @ 8 MHz).
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include "g850.h"

namespace g850 {

// ------------------------------------------------------------------ CE-152 ----
// Digital cassette deck. Writes raw 8-bit unsigned samples of the pocket's XOUT line at 16 kHz
// while RECORD, and replays 8-bit mono PCM WAV samples as a thresholded bit stream while PLAY.
class Ce152 {
public:
    enum Mode { EJECT = 0, LOAD, PLAY, RECORD };
    Ce152() = default;
    ~Ce152() { eject(); }

    // --- jack pins (shared with CE-126P tape connector) ---
    bool pin_rmt = false;   // pin 3: remote/motor (true = deck runs)
    bool pin_out = false;   // pin 2: signal from pocket (XOUT) -> deck "line in"
    bool pin_in = false;    // pin 1: signal to pocket (XIN) <- deck output

    // --- controls ---
    bool loadWav(const std::string &path, std::string *err = nullptr);     // -> LOAD (rewound)
    bool recordWav(const std::string &path, std::string *err = nullptr);   // -> RECORD at 16 kHz
    void play();                                                           // LOAD -> PLAY
    void stop();                                                           // -> LOAD (rewound; finalizes RECORD)
    void eject();                                                          // close file -> EJECT
    void tick(uint64_t ns);

    Mode mode() const { return mode_; }
    bool hasTape() const { return fd_ != nullptr; }
    const std::string &name() const { return name_; }
    const std::string &path() const { return path_; }
    uint32_t freq() const { return freq_; }
    const char *modeName() const;
    long long samples() const { return dataSamples_; }   // total data samples in file
    long long position() const { return posSamples_; }   // current sample position
    unsigned long long counter() const { return counter_; }
    int lastSample() const { return lastVal_; }

private:
    Mode mode_ = EJECT;
    FILE *fd_ = nullptr;
    std::string name_, path_;
    uint32_t freq_ = 0;
    long dataOffset_ = 0;
    long long dataSamples_ = 0, posSamples_ = 0;
    uint64_t firstNs_ = 0;
    unsigned long long counter_ = 0, counterDiv100_ = 0;
    int lastVal_ = 0;
    bool getWav(uint64_t ns);
    bool setWav(uint64_t ns, bool bit);
    void finishRecord();
};

// ------------------------------------------------------------------ CE-126P ---
// Printer + cassette interface box. Speaks the G850V SSIO printer handshake on its 11-pin
// connector, renders received bytes to a text buffer (CE-126P glyph ROM), and passes the
// XOUT/XIN lines through to the CE-152 tape jack.
class Ce126 {
public:
    explicit Ce126(Ce152 *tape = nullptr) : tape_(tape) {}

    // Pocket-side 11-pin connector inputs (G850V 3IO mode).
    bool in_mt_out1 = false;   // pin 7  XOUT
    bool in_d_out = false;     // pin 5  DOUT
    bool in_busy = false;      // pin 4  BUSY
    bool in_sel1 = false;      // pin 11 EX2
    // Pocket-side 11-pin connector outputs.
    bool out_ack = false;      // pin 9  ACK
    bool out_mt_in = false;    // pin 6  XIN
    bool out_d_in = false;     // pin 8  DIN

    // Tape jack (3 pins) towards CE-152.
    bool jack_rmt = true;      // pin 3 (RMT)
    bool jack_out = false;     // pin 2 (OUT -> tape line in)
    bool jack_in = false;      // pin 1 (IN <- tape output)

    bool rmt_switch = false;   // CE-126P RMT switch (false = tape jack enabled, as PockEmul default)
    void setTape(Ce152 *t) { tape_ = t; }

    // Paper: PockEmul Cce126::TextBuffer + top/posX layout (207x1000 virtual paper, 7x10 cell).
    std::string text;
    int paperTop = 10, paperX = 0;

    void tick(uint64_t ns);
    void reset();
    void feed() { printer(0x0d); }            // K_PFEED
    void clearPaper() { text.clear(); paperTop = 10; paperX = 0; ctrlChar_ = false; }

    int step() const { return step_; }
    int deviceCode() const { return deviceCode_; }
    unsigned long bytesPrinted() const { return printed_; }

private:
    Ce152 *tape_ = nullptr;
    int step_ = 0, t_ = 0, c_ = 0;
    int deviceCode_ = 0;
    uint64_t timer9Ns_ = 0;
    bool prevBusy_ = false, prevMtOut1_ = false, ctrlChar_ = false;
    unsigned long printed_ = 0;
    uint64_t ms9(uint64_t ns) const { return (ns - timer9Ns_) / 1000000ULL; }
    void printer(int d);
    void refresh(int d);
};

// ------------------------------------------------------------- Peripherals ----
// Owns a CE-126P and its CE-152 deck and exposes the PocketBus interface used by Machine.
class Peripherals : public PocketBus {
public:
    Ce152 tape;
    Ce126 printer;
    Peripherals() : printer(&tape) {}

    void pocketPins(bool mt_out1, bool d_out, bool busy, bool sel1) override;
    int pinValues() const override;
    void tick(uint64_t ns) override;
    void reset();
};

} // namespace g850