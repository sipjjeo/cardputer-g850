#ifndef Z80_Z80_H_
#define Z80_Z80_H_

#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>

typedef struct z80 z80;
struct z80 {
  uint8_t (*read_byte)(void*, uint16_t);
  void (*write_byte)(void*, uint16_t, uint8_t);
  uint8_t (*port_in)(z80*, uint8_t);
  void (*port_out)(z80*, uint8_t, uint8_t);
  void* userdata;

  unsigned long cyc; // cycle count (t-states)

  uint16_t pc, sp, ix, iy; // special purpose registers
  uint16_t mem_ptr; // "wz" register
  uint8_t a, b, c, d, e, h, l; // main registers
  uint8_t a_, b_, c_, d_, e_, h_, l_, f_; // alternate registers
  uint8_t i, r; // interrupt vector, memory refresh

  // flags: sign, zero, yf, half-carry, xf, parity/overflow, negative, carry
  // [PokeComG850] ビットフィールドをやめた（1 ビット書くたびに読み・変更・書きになり、フラグの多い命令で遅かった）
  bool sf, zf, yf, hf, xf, pf, nf, cf;

  uint8_t iff_delay;
  uint8_t interrupt_mode;
  uint8_t int_data;
  bool iff1, iff2;
  bool halted;
  bool int_pending, nmi_pending;
};

void z80_init(z80* const z);
void z80_step(z80* const z);
// [PokeComG850] z80_step の前半（命令）と後半（割り込みの受け付け）。
void z80_exec_one(z80* const z);
void z80_take_interrupts(z80* const z);
// [PokeComG850] z->cyc が until に届くか HALT になるまで命令を続ける（z80_step を繰り返すのと同じ。呼ぶ側のループを
// なくす）
void z80_run(z80* const z, unsigned long until);
void z80_debug_output(z80* const z);
void z80_gen_nmi(z80* const z);
void z80_gen_int(z80* const z, uint8_t data);

#endif // Z80_Z80_H_
