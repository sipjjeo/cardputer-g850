// pockemul-zero core: Qt-free port of PockEmul's LH5801 CPU (SHARP PC-1500 family).
// Derived from PockEmul src/cpu/lh5801.cpp/.h (GPL-2.0-or-later).
#pragma once
#include <cstdint>
#include <cstring>

#define SIZE_8  1
#define SIZE_16 2
#define SIZE_20 3
#define SIZE_24 4
#define MASK_4  0x0f
#define MASK_8  0xff
#define MASK_16 0xffff
#define MASK_20 0xfffff
#define MASK_24 0xffffff

// Host bridge: the machine implements memory + I/O and owns the global state counter.
struct LH5801Host {
    virtual ~LH5801Host() {}
    virtual uint8_t rd(uint32_t adr) = 0;
    virtual void wr(uint32_t adr, uint8_t data) = 0;
    virtual uint8_t in8(uint32_t port) = 0;
    uint64_t state = 0; // PockEmul pTIMER->state: monotonic clock-cycle counter (RAM refresh / timer)
};

typedef union {
    struct { uint8_t l, h; } b;
    uint16_t w;
} PAIR;

typedef struct {
    PAIR s, p, u, x, y;
    int tm; // 9 bit
    uint8_t t, a;
    bool bf, dp, pu, pv;
    uint16_t oldpc;
    bool irq_state;
    uint8_t IR0, IR1, IR2, HLT;
    bool idle;
} LH5801REG;

class CLH5801 {
public:
    explicit CLH5801(LH5801Host *host);
    virtual ~CLH5801() {}

    bool init(void);
    void step(void);
    void Reset(void);
    void internalReset(void);

    uint32_t get_PC(void) { return lh5801.p.w; }
    uint32_t get_mem(uint32_t adr, int size);
    void AddState(uint8_t n);
    uint8_t cpu_readop(uint32_t adr);

    LH5801REG lh5801;
    long ticks;
    bool resetFlag = false;
    bool Is_Timer_Reached = false;
    uint8_t imem[0x200];
    int imemsize = 0x200;
    int CallSubLevel = 0;
    unsigned long ill_op = 0;

    void RTN(void);
    void Set_C(void);
    void UnSet_C(void);
    void LDA(uint8_t data);

private:
    LH5801Host *m_host;
    uint64_t state() const { return m_host->state; }

    uint8_t cpu_readmem(uint32_t adr);
    void cpu_writemem(uint32_t adr, uint8_t data);
    uint8_t add_generic(int left, int right, int carry);
    uint16_t readop_word(void);
    void ADC(uint8_t data);
    void ADD_MEM(uint32_t addr, uint8_t data);
    void ADR(PAIR *reg);
    void SBC(uint8_t data);
    void CPA(uint8_t a, uint8_t b);
    uint8_t decimaladd_generic(int left, int right, int carry);
    void DCA(uint8_t data);
    void DCS(uint8_t data);
    void AND(uint8_t data);
    void AND_MEM(uint32_t addr, uint8_t data);
    void BIT(uint8_t a, uint8_t b);
    void EOR(uint8_t data);
    void ORA(uint8_t data);
    void ORA_MEM(uint32_t addr, uint8_t data);
    void LDE(PAIR *reg);
    void SDE(PAIR *reg);
    void LIN(PAIR *reg);
    void SIN(PAIR *reg);
    void DEC(uint8_t *adr);
    void INC(uint8_t *adr);
    void POP(void);
    void POP_WORD(PAIR *reg);
    void RTI(void);
    void PUSH(uint8_t data);
    void PUSH_WORD(uint16_t data);
    void JMP(uint32_t adr);
    void BRANCH_PLUS(int doit);
    void BRANCH_MINUS(int doit);
    void LOP(void);
    void SJP(void);
    void VECTOR(int doit, int nr);
    void AEX(void);
    void DRL(uint32_t adr);
    void DRR(uint32_t adr);
    void ROL(void);
    void ROR(void);
    void SHL(void);
    void SHR(void);
    void AM(int value);
    void ITA(void);
    void instruction_fd(void);
    void instruction(void);

    int64_t step_Previous_State;
    void TIMER_INC(void);
};