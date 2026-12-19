// hd61700.h - Qt-free port of PockEmul src/cpu/hd61700.cpp (Hitachi HD61700 CPU).
//
// The CPU core talks to the machine through Pb1000Host (memory, LCD controller,
// timer) exactly the way PockEmul's CHD61700 talks to Cpb1000 / CpcXXXX.
#pragma once
#include <cstdint>
#include <cstdio>

typedef uint32_t UINT32;
typedef uint16_t UINT16;
typedef uint8_t UINT8;
typedef uint8_t BYTE;
typedef uint16_t WORD;

#define CLEAR_LINE 0
#define SIZE_8 1

// Minimal Ctimer subset used by CHD61700::step() (PockEmul Inter.cpp).
struct PbTimer {
    uint64_t state = 0;
    uint64_t timerSate[10] = {};
    uint32_t freq = 910000; // Cpb1000::setfrequency(910000/1)
    void resetTimer(int id, uint64_t reste = 0) {
        if (id >= 0 && id < 10) timerSate[id] = state - reste;
    }
    uint64_t stElapsedId(int id) const { return state - timerSate[id]; }
    int msElapsedId(int id) const {
        return (int)((state - timerSate[id]) * 1000ULL / freq);
    }
    int msElapsed(uint64_t ref) const {
        return (int)((state - ref) * 1000ULL / freq);
    }
};

class Pb1000Host {
public:
    PbTimer timer;
    uint64_t lcd_on_timer_rate = 8192;
    virtual ~Pb1000Host() {}
    virtual uint8_t Get_PC(uint32_t adr) = 0;
    virtual uint32_t get_mem(uint32_t adr, int size) = 0;
    virtual void Set_8(uint32_t adr, uint8_t d) = 0;
    virtual uint16_t Get_16rPC(uint32_t adr) = 0;
    virtual void lcdDataWrite(uint8_t d) = 0;
    virtual uint8_t lcdDataRead() = 0;
    virtual void lcdControlWrite(uint8_t d) = 0;
    virtual void lcdSync() = 0;
    virtual void writePort(uint8_t d) = 0;
    virtual uint8_t readPort() = 0;
    virtual void setKey(uint16_t d) = 0;
    virtual uint16_t getKey() = 0;
};

// registers
enum
{
    HD61700_PC=1, HD61700_F, HD61700_SX, HD61700_SY, HD61700_SZ, HD61700_PE, HD61700_PD,
    HD61700_IB,  HD61700_UA, HD61700_IA, HD61700_IE, HD61700_TM, HD61700_IX,
    HD61700_IY,  HD61700_IZ, HD61700_US, HD61700_SS, HD61700_KY, HD61700_MAINREG
};

// input lines
#define HD61700_ON_INT      0
#define HD61700_TIMER_INT   1
#define HD61700_INT2        2
#define HD61700_KEY_INT     3
#define HD61700_INT1        4
#define HD61700_SW          5

class CHD61700
{
public:
    CHD61700(Pb1000Host *host);
    ~CHD61700();

    bool init(void);
    void step(void);
    void Reset(void);

    UINT32 get_PC(void);
    void Regs_Info(UINT8);
    UINT8 Get_PD(void);
    UINT8 Get_PE(void);
    void secTimer();
    void execute_set_input(int inputnum, int state);

    UINT8 m_reg8bit[8]; // 8bit register (pe, pd, ib, ua, ia, ie, tm, tm)
    Pb1000Host *pPC = nullptr;
    FILE *fp_log = nullptr;
    int CallSubLevel = 0;
    char Regs_String[1024] = {};

protected:
    void execute_run();
    void device_start();
    void device_reset();
    bool check_irqs(void);

    inline void  set_pc(UINT32 new_pc);
    inline UINT8 read_op();
    inline UINT8 mem_readbyte(UINT8 segment, UINT16 offset);
    inline void  mem_writebyte(UINT8 segment, UINT16 offset, UINT8 data);
    inline UINT32 make_18bit_addr(UINT8 segment, UINT16 offset);
    inline int   check_cond(UINT32 op);
    inline void  push(UINT16 &offset, UINT8 data);
    inline UINT8 pop(UINT16 &offset);
    inline UINT8 make_logic(UINT8 type, UINT8 d1, UINT8 d2);
    inline void  check_optional_jr(UINT8 arg);
    inline UINT8 get_sir_im8(UINT8 arg);
    inline UINT8 get_sir_im8(UINT8 arg, UINT8 arg1);
    inline int   get_sign_mreg(UINT8 op1);
    inline int   get_sign_im8(UINT8 op1);
    inline int   get_im_7(UINT8 data);
    inline UINT16 make_bcd_sub(UINT8 arg1, UINT8 arg2);
    inline UINT16 make_bcd_add(UINT8 arg1, UINT8 arg2);

    UINT32 m_ppc;
    UINT32 m_curpc;
    UINT16 m_pc;
    UINT8  m_flags;
    UINT32 m_fetch_addr;
    UINT8  m_regsir[3];        // 5bit register (sx, sy, sz)
    UINT16 m_reg16bit[8];      // 16bit register (ix, iy, iz, us, ss, ky)
    UINT8  m_regmain[0x20];    // main registers
    UINT8  m_irq_status;
    UINT8  m_state;
    UINT8  prev_ua;
    int    m_lines_status[6];
    int    m_icount;

    // flag definitions
    static const int FLAG_Z   = 0x80;
    static const int FLAG_C   = 0x40;
    static const int FLAG_LZ  = 0x20;
    static const int FLAG_UZ  = 0x10;
    static const int FLAG_SW  = 0x08;
    static const int FLAG_APO = 0x04;

    int pulseInterval;

    static const UINT16 irq_vector[];
};

#define CPU_FAST 0x01
#define CPU_SLP  0x02