// SPDX-License-Identifier: BSD-2-Clause-Patent
// Only included by the fuxi HOB bring-up target.
#define FUXI_HOB_BASE  0xA8350000ULL
#define FUXI_HOB_SIZE  0x10000ULL
#define FUXI_HOB_TOP   (FUXI_HOB_BASE + FUXI_HOB_SIZE)
#define FUXI_GUARD     0xA5A5A5A5A5A5A5A5ULL

STATIC __attribute__((noinline, noreturn)) VOID
FuxiHobReset (UINTN Seconds)
{
  UINT64 Frequency, Start, Now;
  __asm__ volatile ("mrs %0, cntfrq_el0" : "=r" (Frequency));
  __asm__ volatile ("isb\n mrs %0, cntvct_el0" : "=r" (Start));
  do {
    __asm__ volatile ("isb\n mrs %0, cntvct_el0" : "=r" (Now));
  } while ((Now - Start) < Frequency * Seconds);
  __asm__ volatile ("dsb sy\n movz w0, #9\n movk w0, #0x8400, lsl #16\n smc #0" ::: "x0", "memory");
  for (;;) {
    __asm__ volatile ("wfe");
  }
}

STATIC __attribute__((noinline, noreturn)) VOID
FuxiCheckInitialHobs (CONST volatile EFI_HOB_HANDOFF_INFO_TABLE *Hob)
{
  CONST volatile EFI_HOB_GENERIC_HEADER *End =
    (CONST volatile EFI_HOB_GENERIC_HEADER *)(UINTN)(FUXI_HOB_BASE + sizeof (*Hob));
  UINTN Stack;
  UINTN Seconds = *(CONST volatile UINT64 *)(UINTN)(FUXI_HOB_BASE - 16);
  __asm__ volatile ("mov %0, sp" : "=r" (Stack));
  if ((UINTN)Hob != FUXI_HOB_BASE || (Seconds != 3 && Seconds != 15) ||
      Stack <= 0xA8304000 || Stack > 0xA8344000 || (Stack & 15) != 0 ||
      Hob->Header.HobType != EFI_HOB_TYPE_HANDOFF || Hob->Header.HobLength != sizeof (*Hob) ||
      Hob->Header.Reserved != 0 || Hob->Version != EFI_HOB_HANDOFF_TABLE_VERSION ||
      Hob->BootMode != BOOT_WITH_FULL_CONFIGURATION ||
      Hob->EfiMemoryBottom != FUXI_HOB_BASE || Hob->EfiMemoryTop != FUXI_HOB_TOP ||
      Hob->EfiFreeMemoryTop != FUXI_HOB_TOP || Hob->EfiEndOfHobList != (UINTN)End ||
      Hob->EfiFreeMemoryBottom != (UINTN)(End + 1) ||
      End->HobType != EFI_HOB_TYPE_END_OF_HOB_LIST || End->HobLength != sizeof (*End) ||
      End->Reserved != 0 || *(CONST volatile UINT64 *)(UINTN)(End+1) != FUXI_GUARD ||
      *(CONST volatile UINT64 *)(UINTN)(FUXI_HOB_BASE-8) != FUXI_GUARD ||
      *(CONST volatile UINT64 *)(UINTN)FUXI_HOB_TOP != FUXI_GUARD) {
    Seconds = 1;
  }
  FuxiHobReset (Seconds);
}
