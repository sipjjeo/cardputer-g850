// pockemul-zero peripherals: CE-126P printer and CE-152 cassette deck (Qt-free ports of PockEmul).
// See periph.h for provenance. GPL-2.0-or-later.
#include "periph.h"
#include <cstring>
#include <cstdlib>
#include <algorithm>

namespace g850 {

static bool readAt(FILE *f, long off, void *buf, size_t n) {
    if (fseek(f, off, SEEK_SET) != 0) return false;
    return fread(buf, 1, n, f) == n;
}
static bool writeAt(FILE *f, long off, const void *buf, size_t n) {
    if (fseek(f, off, SEEK_SET) != 0) return false;
    return fwrite(buf, 1, n, f) == n;
}
static uint32_t le32(const uint8_t *p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
static uint16_t le16(const uint8_t *p) { return uint16_t(p[0] | (p[1] << 8)); }
static void putLe32(uint8_t *p, uint32_t v) {
    p[0] = v & 0xff; p[1] = (v >> 8) & 0xff; p[2] = (v >> 16) & 0xff; p[3] = (v >> 24) & 0xff;
}
static void putLe16(uint8_t *p, uint16_t v) { p[0] = v & 0xff; p[1] = (v >> 8) & 0xff; }
static std::string baseName(const std::string &p) {
    size_t s = p.find_last_of('/');
    return s == std::string::npos ? p : p.substr(s + 1);
}
static void setErr(std::string *err, const char *m) { if (err) *err = m; }

// ================================================================ CE-152 =====
const char *Ce152::modeName() const {
    switch (mode_) {
    case EJECT: return "EJECT";
    case LOAD: return "STOP";
    case PLAY: return "PLAY";
    case RECORD: return "REC";
    }
    return "?";
}

void Ce152::finishRecord() {
    if (mode_ != RECORD || !fd_) return;
    fflush(fd_);
    long end = ftell(fd_);
    if (end >= 44) {
        uint8_t b4[4], b40[4];
        putLe32(b4, uint32_t(end - 8));
        putLe32(b40, uint32_t(end - 44));
        writeAt(fd_, 4, b4, 4);
        writeAt(fd_, 40, b40, 4);
    }
    dataSamples_ = end > 44 ? end - 44 : 0;
    fflush(fd_);
}

bool Ce152::loadWav(const std::string &path, std::string *err) {
    eject();
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) { setErr(err, "CANNOT OPEN"); return false; }
    uint8_t hdr[12];
    if (fread(hdr, 1, 12, f) != 12 || memcmp(hdr, "RIFF", 4) != 0 || memcmp(hdr + 8, "WAVE", 4) != 0) {
        fclose(f); setErr(err, "NOT A WAV FILE"); return false;
    }
    bool gotFmt = false, gotData = false;
    uint16_t fmtTag = 0, ch = 0, bits = 0;
    uint32_t freq = 0, blockAlign = 0;
    long dataOff = 0, dataLen = 0;
    for (int guard = 0; guard < 64; guard++) {
        uint8_t ch4[8];
        if (fread(ch4, 1, 8, f) != 8) break;
        uint32_t sz = le32(ch4 + 4);
        if (memcmp(ch4, "fmt ", 4) == 0 && sz >= 16) {
            uint8_t fmt[16];
            if (fread(fmt, 1, 16, f) != 16) break;
            fmtTag = le16(fmt); ch = le16(fmt + 2); freq = le32(fmt + 4);
            blockAlign = le16(fmt + 12); bits = le16(fmt + 14);
            if (sz > 16) fseek(f, long(sz - 16), SEEK_CUR);
            gotFmt = true;
        } else if (memcmp(ch4, "data", 4) == 0) {
            dataOff = ftell(f);
            fseek(f, 0, SEEK_END);
            long end = ftell(f);
            dataLen = long(sz);
            if (dataLen <= 0 || dataOff + dataLen > end) dataLen = end - dataOff;
            gotData = true;
            break;
        } else {
            fseek(f, long((sz + 1) & ~1u), SEEK_CUR);
        }
    }
    if (!gotFmt || !gotData || dataLen <= 0) { fclose(f); setErr(err, "WAV MISSING fmt/data"); return false; }
    if (fmtTag != 1) { fclose(f); setErr(err, "NOT PCM WAV"); return false; }
    if (ch != 1) { fclose(f); setErr(err, "NEEDS MONO WAV"); return false; }
    if (bits != 8) { fclose(f); setErr(err, "NEEDS 8-BIT WAV"); return false; }
    if (freq < 4000 || freq > 48000) { fclose(f); setErr(err, "WAV FREQ 4K-48K"); return false; }
    if (blockAlign != 0 && blockAlign != 1) { fclose(f); setErr(err, "BAD BLOCK ALIGN"); return false; }
    fd_ = f;
    freq_ = freq;
    dataOffset_ = dataOff;
    dataSamples_ = dataLen;
    posSamples_ = 0;
    firstNs_ = 0;
    counter_ = 0;
    counterDiv100_ = 0;
    lastVal_ = 0;
    name_ = baseName(path);
    path_ = path;
    mode_ = LOAD;
    fseek(fd_, dataOffset_, SEEK_SET);
    return true;
}

bool Ce152::recordWav(const std::string &path, std::string *err) {
    eject();
    FILE *f = fopen(path.c_str(), "wb");
    if (!f) { setErr(err, "CANNOT CREATE"); return false; }
    // 44-byte canonical header: RIFF/WAVE fmt 16, PCM, mono, 16000 Hz, 8 bit, data(0).
    uint8_t h[44];
    memcpy(h, "RIFF", 4); putLe32(h + 4, 36); memcpy(h + 8, "WAVEfmt ", 8);
    putLe32(h + 16, 16); putLe16(h + 20, 1); putLe16(h + 22, 1);
    putLe32(h + 24, 16000); putLe32(h + 28, 16000); putLe16(h + 32, 1); putLe16(h + 34, 8);
    memcpy(h + 36, "data", 4); putLe32(h + 40, 0);
    fwrite(h, 1, 44, f);
    fflush(f);
    fd_ = f;
    freq_ = 16000;
    dataOffset_ = 44;
    dataSamples_ = 0;
    posSamples_ = 0;
    firstNs_ = 0;
    counter_ = 0;
    counterDiv100_ = 0;
    lastVal_ = 0;
    name_ = baseName(path);
    path_ = path;
    mode_ = RECORD;
    return true;
}

void Ce152::play() {
    if (mode_ == LOAD || mode_ == PLAY) {
        mode_ = PLAY;
        firstNs_ = 0;
    }
}

void Ce152::stop() {
    if (mode_ == RECORD) finishRecord();
    if (fd_) {
        fseek(fd_, dataOffset_, SEEK_SET);
        posSamples_ = 0;
    }
    firstNs_ = 0;
    lastVal_ = 0;
    if (mode_ == PLAY || mode_ == RECORD) mode_ = LOAD;
}

void Ce152::eject() {
    if (mode_ == RECORD) finishRecord();
    if (fd_) fclose(fd_);
    fd_ = nullptr;
    mode_ = EJECT;
    name_.clear();
    path_.clear();
    freq_ = 0;
    dataOffset_ = 0;
    dataSamples_ = 0;
    posSamples_ = 0;
    firstNs_ = 0;
    counter_ = 0;
    lastVal_ = 0;
}

// PockEmul Cce152::GetWav(): thresholded sample stream (sample > 0x10 => high).
bool Ce152::getWav(uint64_t ns) {
    if (mode_ != PLAY || !fd_) return false;
    if (firstNs_ == 0) {
        counter_ = 1;
        counterDiv100_ = 0;
        firstNs_ = ns;
    }
    const uint64_t wait = 1000000000ULL / freq_;
    int guard = 0;
    while (ns - firstNs_ >= wait) {
        int ch = fgetc(fd_);
        if (ch != EOF) {
            lastVal_ = ch;
            posSamples_++;
            counter_++;
        } else {
            lastVal_ = 0;
        }
        firstNs_ += wait;
        if (++guard > 200000) { firstNs_ = ns; break; }
    }
    return lastVal_ > 0x10;
}

// PockEmul Cce152::SetWav(): sample the pocket XOUT line into the WAV file at its sample rate.
bool Ce152::setWav(uint64_t ns, bool bit) {
    if (mode_ != RECORD || !fd_) return false;
    if (firstNs_ == 0) {
        counter_ = 1;
        counterDiv100_ = 0;
        firstNs_ = ns;
    }
    const uint64_t wait = 1000000000ULL / freq_;
    int guard = 0;
    while (ns - firstNs_ >= wait) {
        fputc(bit ? 0xFF : 0x00, fd_);
        posSamples_++;
        dataSamples_++;
        counter_++;
        firstNs_ += wait;
        if (++guard > 200000) { firstNs_ = ns; break; }
    }
    return true;
}

void Ce152::tick(uint64_t ns) {
    if (pin_rmt) {
        setWav(ns, pin_out);
        pin_in = getWav(ns);
    }
}

// ================================================================ CE-126P ====
void Ce126::printer(int d) {
    if (ctrlChar_ && d == 0x20) {
        ctrlChar_ = false;
        refresh(d);
    } else if (d == 0x0f || d == 0x0e || d == 0x03) {
        ctrlChar_ = true;
    } else {
        refresh(d);
    }
}

void Ce126::refresh(int d) {
    text.push_back(char(d & 0xff));
    printed_++;
    if (d == 0x0d) {
        paperTop += 10;
        paperX = 0;
    } else {
        paperX++;
    }
}

void Ce126::tick(uint64_t ns) {
    // Get_Connector(): pocket pins already latched by Peripherals::pocketPins().
    // Tape jack routing (Cce126::run): RMT = rmtSwitch ? SEL1 : true; OUT = MT_OUT1; MT_IN <- jack IN.
    jack_rmt = rmt_switch ? in_sel1 : true;
    jack_out = in_mt_out1;
    out_mt_in = jack_in;
    out_d_in = false;

    const bool mtOut1 = in_mt_out1;
    const bool busy = in_busy;
    const bool dOut = in_d_out;
    bool bit;

    switch (step_) {
    case 0: // INIT_MODE
        if (mtOut1) {
            timer9Ns_ = ns;
            step_ = 1;
            t_ = 0; c_ = 0;
        }
        break;
    case 1:
        if (mtOut1) {
            if (ms9(ns) > 15) {
                step_ = 2;
                out_ack = true;
            }
        } else {
            step_ = 0;
        }
        break;
    case 2:
        if (busy) {
            bit = dOut;
            t_ >>= 1;
            if (bit) t_ |= 0x80;
            c_ = (c_ + 1) & 7;
            if (c_ == 0) {
                out_ack = false;
                deviceCode_ = t_;
                if (t_ == 0x0f) {
                    step_ = 4;
                } else {
                    step_ = 6;
                    timer9Ns_ = ns;
                }
                t_ = 0; c_ = 0;
            } else {
                out_ack = false;
                step_ = 3;
                timer9Ns_ = ns;
            }
        } else if (ms9(ns) > 500) {
            step_ = 0;
        }
        break;
    case 3:
        if (ms9(ns) > 2) {
            step_ = 2;
            out_ack = true;
        }
        break;
    case 4:
        if (!busy) {
            out_ack = true;
            step_ = 5;
            timer9Ns_ = ns;
            t_ = 0; c_ = 0;
        }
        break;
    case 5:
        if (ms9(ns) > 9) {
            out_ack = false;
            step_ = 0;
            timer9Ns_ = ns;
        }
        break;
    case 6:
        if (ms9(ns) > 2) {
            out_ack = false;
            step_ = 0;
        }
        break;
    default:
        step_ = 0;
        break;
    }

    if (step_ == 0) { // INIT_MODE (PockEmul's BASIC_MODE path is #if 0)
        switch (deviceCode_) {
        case 0x00: case 0xff: case 0x0f: case 0x20: case 0x21: case 0x45:
            if (busy == prevBusy_ && !prevBusy_ && mtOut1 == prevMtOut1_ && !prevMtOut1_ && out_ack &&
                ms9(ns) > 2) {
                timer9Ns_ = ns;
                out_ack = false;
            }
            if (in_sel1) { t_ = 0; c_ = 0; }
            if (busy != prevBusy_) {
                prevBusy_ = busy;
                if (out_ack) {
                    out_ack = false;
                } else {
                    out_ack = true;
                    timer9Ns_ = ns;
                }
                if (busy) {
                    bit = dOut;
                    t_ >>= 1;
                    if (bit) t_ |= 0x80;
                    c_ = (c_ + 1) & 7;
                    if (c_ == 0) {
                        printer(t_);
                        t_ = 0; c_ = 0;
                    }
                }
            }
            prevBusy_ = busy;
            prevMtOut1_ = mtOut1;
            break;
        default:
            break;
        }
    }
}

void Ce126::reset() {
    step_ = 0; t_ = 0; c_ = 0; deviceCode_ = 0;
    timer9Ns_ = 0; prevBusy_ = false; prevMtOut1_ = false; ctrlChar_ = false;
    out_ack = false; out_mt_in = false; out_d_in = false;
    clearPaper();
}

// ============================================================= Peripherals ===
void Peripherals::reset() { printer.reset(); }

void Peripherals::pocketPins(bool mt_out1, bool d_out, bool busy, bool sel1) {
    printer.in_mt_out1 = mt_out1;
    printer.in_d_out = d_out;
    printer.in_busy = busy;
    printer.in_sel1 = sel1;
}

int Peripherals::pinValues() const {
    // Cconnector::values bit (pin-1):
    //  3 BUSY, 4 D_OUT, 5 MT_IN, 6 MT_OUT1, 7 D_IN, 8 ACK, 9 SEL2, 10 SEL1
    int v = 0;
    if (printer.in_busy) v |= 1 << 3;
    if (printer.in_d_out) v |= 1 << 4;
    if (printer.out_mt_in) v |= 1 << 5;
    if (printer.in_mt_out1) v |= 1 << 6;
    if (printer.out_d_in) v |= 1 << 7;
    if (printer.out_ack) v |= 1 << 8;
    if (printer.in_sel1) v |= 1 << 10;
    return v;
}

void Peripherals::tick(uint64_t ns) {
    // PockEmul cascade: G850V -> CE-126P -> (tape jack) -> CE-152.
    printer.tick(ns);
    tape.pin_rmt = printer.jack_rmt;
    tape.pin_out = printer.jack_out;
    tape.tick(ns);
    printer.jack_in = tape.pin_in;
    printer.out_mt_in = printer.jack_in;
}

} // namespace g850