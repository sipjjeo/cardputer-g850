// pockemul-zero core: common machine (VM) interface.
//
// One Vm instance == one emulated pocket computer. The UI shell drives the active
// machine only through this interface (load / run / key / pixels), so adding a
// machine family means adding one core .cpp + one row in the machine table.
#pragma once
#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <vector>

namespace pz {

class Vm {
public:
    virtual ~Vm() {}
    virtual const char *id() const = 0;
    // Parse the ROM image, reset the machine and cold boot it. false = ROM rejected.
    virtual bool load(const uint8_t *rom, size_t size) = 0;
    // Load from a ROM file path. Default reads the file and calls load();
    // machines with sibling ROM chips (PC-1600) override this.
    virtual bool loadFile(const char *path) {
        if (!path) return false;
        FILE *f = fopen(path, "rb");
        if (!f) return false;
        if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return false; }
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (sz <= 0 || sz > 8 * 1024 * 1024) { fclose(f); return false; }
        std::vector<uint8_t> buf((size_t)sz);
        size_t n = fread(buf.data(), 1, (size_t)sz, f);
        fclose(f);
        if (n != (size_t)sz) return false;
        return load(buf.data(), buf.size());
    }
    // Cold boot the already-loaded ROM again (re-run reset vector).
    virtual void reset() = 0;
    // Advance the CPU by roughly `cycles` clock cycles (clockHz() / 1000 per ms).
    virtual void run(uint32_t cycles) = 0;
    // Universal key codes == g850::Machine::GK_* numeric values. Machines map
    // the codes they have onto their own key matrix and ignore the rest.
    virtual void key(int gk, bool down) = 0;
    virtual void releaseKeys() = 0;
    // LCD framebuffer: width()*height() bytes, row-major, 1 = dark dot.
    virtual void pixels(uint8_t *out) const = 0;
    virtual int width() const = 0;
    virtual int height() const = 0;
    virtual int clockHz() const = 0;
    virtual int romBanks() const = 0;
    virtual uint32_t romHash() const = 0;
};

// Factory functions implemented in each core (g850 uses an adapter in main.cpp).
Vm *createX07Vm();
Vm *createPc1500Vm();
Vm *createPc1600Vm();
Vm *createE500Vm();
Vm *createPc1211Vm();
Vm *createPb1000Vm();

} // namespace pz