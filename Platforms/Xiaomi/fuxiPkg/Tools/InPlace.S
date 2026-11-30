// SPDX-License-Identifier: BSD-2-Clause-Patent
// Linux arm64 Image containing the fuxi firmware volume in place.
.text
.global _Head
_Head:
  adr x1, _Payload
  b _Start
  .quad 0, IMAGE_BYTES, 0xa, 0, 0, 0
  .ascii "ARM\x64"
  .long 0
_Start:
  ldr x5, =FD_BASE
  cmp x1, x5
  b.ne _Reject
  cbz x0, _Reject
  tst x0, #7
  b.ne _Reject
  ldr w2, [x0]
  rev w2, w2
  ldr w3, =0xd00dfeed
  cmp w2, w3
  b.ne _Reject
  ldr w2, [x0,#4]
  rev w2, w2
  cmp w2, #40
  b.lo _Reject
  cmp w2, #0x200, lsl #12
  b.hi _Reject
  adds x2, x0, x2
  b.cs _Reject
  adr x3, _Head
  cmp x2, x3
  b.ls _Check
  ldr x4, =IMAGE_BYTES
  add x3, x3, x4
  cmp x0, x3
  b.lo _Reject
_Check:
  mov x7, x1
  ldr x8, =FD_SIZE
  add x8, x8, x1
  ldr w9, =0x811c9dc5
  ldr w10, =0x01000193
1:ldrb w11,[x7],#1
  eor w9,w9,w11
  mul w9,w9,w10
  cmp x7,x8
  b.lo 1b
  ldr w11, =FD_CHECKSUM
  cmp w9,w11
  b.ne _Reject
  // Publish the FD bytes before entering the FV reset vector.
  dsb sy
  mrs x9,ctr_el0
  ubfx x9,x9,#16,#4
  mov x10,#4
  lsl x9,x10,x9
  sub x10,x9,#1
  bic x7,x5,x10
2:dc cvac,x7
  add x7,x7,x9
  cmp x7,x8
  b.lo 2b
  dsb sy
  ic iallu
  dsb sy
  isb
  br x5
_Reject:
  ldr w0,=0x84000009
  smc #0
3:wfe
  b 3b
.ltorg
.org 4096
_Payload:
