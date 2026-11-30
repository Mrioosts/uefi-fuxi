// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <AsmMacroLib.h>

ASM_FUNC(DarwinCurrentEl)
  mrs x0, CurrentEL
  ret

// x0=PA, x1=size: write back and drop the data cache lines of a mapped range.
ASM_FUNC(DarwinFlush)
  cbz x1, 2f
  add x1, x0, x1
  mrs x2, ctr_el0
  ubfx x2, x2, #16, #4
  mov x3, #4
  lsl x2, x3, x2
  sub x3, x2, #1
  bic x0, x0, x3
1:
  dc civac, x0
  add x0, x0, x2
  cmp x0, x1
  b.lo 1b
  dsb sy
2:
  ret

// x0=boot_args PA, x1=entry PA, x2=owned PA, x3=owned size, x4=frame buffer
// PA (0 for none), x5=its size in bytes. EL1 only.
ASM_FUNC(DarwinEnter)
  msr daifset, #15
  .Lstart_text:
  movz x14,#0x0b00
  movk x14,#0xa839,lsl #16
  ldr w13,[x14]
  mov w16,w13
  and w13,w13,#0xff
  mrs x15,cntvct_el0
  cmp w13,#1
  b.eq .Lcapture
  // Paint the top 1/16 of the framebuffer green (BGRA 0xFF00FF00)
  // before cache maintenance, MMU shutdown and the branch to the kernel.
  cbz x4, 2f
  lsr x9, x5, #4
  bic x9, x9, #7
  mov w10, #0xFF00
  movk w10, #0xFF00, lsl #16
  mov x11, x4
3:
  stp w10, w10, [x11], #8
  subs x9, x9, #8
  b.hi 3b
  dsb sy
2:
  add x5, x2, x3
  mrs x6, ctr_el0
  ubfx x6, x6, #16, #4
  mov x7, #4
  lsl x6, x7, x6
  sub x7, x6, #1
  bic x4, x2, x7
  dsb sy
1:
  dc civac, x4
  add x4, x4, x6
  cmp x4, x5
  b.lo 1b
  dsb sy
  ic iallu
  dsb sy
  isb
  // The PE image and the reporter state reside outside the kernel window.
  // Use the active cache-line size and only publish the selected intervals.
  tbz w16,#8,4f
  adr x7,.Lstart_text
  adr x8,.Lend_text
  sub x9,x6,#1
  bic x7,x7,x9
3:dc cvac,x7
  add x7,x7,x6
  cmp x7,x8
  b.lo 3b
  dsb sy
4:tbz w16,#9,6f
  movz x7,#0xa838,lsl #16
  movz x8,#0xa839,lsl #16
  movk x8,#0x1000
5:dc cvac,x7
  add x7,x7,x6
  cmp x7,x8
  b.lo 5b
  dsb sy
6:cmp w13,#2
  b.eq .Lcapture
  mrs x4, sctlr_el1
  bic x4, x4, #1
  bic x4, x4, #4
  bic x4, x4, #0x1000
  msr sctlr_el1, x4
  isb
  tlbi vmalle1
  dsb sy
  isb
  cmp w13,#3
  b.eq .Lcapture
  br x1
.Lcapture:
  movz x10,#0x0a00
  movk x10,#0xa839,lsl #16
  stp x0,x1,[x10]
  mrs x11,sctlr_el1
  stp x13,x11,[x10,#16]
  mrs x11,cntvct_el0
  sub x11,x11,x15
  mrs x12,cntfrq_el0
  stp x11,x12,[x10,#32]
  ldr w11,[x1]
  mov x12,#0x1bd4
  ldr w12,[x1,x12]
  stp x11,x12,[x10,#48]
  dsb sy
  adr x11,.Lstart_text
  str x11,[x10,#64]
  cmp w13,#3
  b.eq .Lbare
  at s1e1r,x11
  isb
  mrs x12,par_el1
  str x12,[x10,#72]
  movz x0,#0x5048
  movk x0,#0x4658,lsl #16
  movz x10,#0x00a8
  movk x10,#0xa838,lsl #16
  ldr x10,[x10]
  br x10
.Lbare:
  movz x0,#0xa838,lsl #16
  movz x1,#0x5048
  movk x1,#0x4658,lsl #16
  movz x9,#0x8000
  movk x9,#0xa834,lsl #16
  br x9
.Lend_text:
