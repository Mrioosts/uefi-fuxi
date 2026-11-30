/**
  Copyright (c) 2011-2017, ARM Limited. All rights reserved.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Library/PcdLib.h>
#include <Library/DebugLib.h>
#include <Library/PrePiLib.h>
#include <Library/DebugAgentLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/SerialPortLib.h>
#include <Library/PlatformSecLib.h>
#include <Library/PrePiHobListPointerLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/MemoryMapHelperLib.h>
#include <Library/TimerLib.h>
#include <Library/HobLib.h>

#include "Sec.h"
#ifdef FUXI_SHELL_EXPORT
STATIC VOID FuxiReport (UINTN Reason) {
  ArmDisableInterrupts ();
  WriteBackInvalidateDataCacheRange ((VOID *)(UINTN)0xa8380000, 0x11000);
  ArmDisableCachesAndMmu ();
  ((VOID(*)(VOID *, UINTN))(UINTN)0xa8348000)((VOID *)(UINTN)0xa8380000, Reason);
  CpuDeadLoop ();
}
VOID FuxiReportException (UINTN Type, UINTN Pc) {
  volatile UINT64 *Detail = (volatile UINT64 *)(UINTN)0xa83800b0;
  Detail[0]=Type;
  Detail[1]=Pc;
  __asm__ volatile ("mrs %0, esr_el1" : "=r"(Detail[2]));
  __asm__ volatile ("mrs %0, far_el1" : "=r"(Detail[3]));
  FuxiReport (0x455843);
}
STATIC __attribute__((noinline)) VOID FuxiStage (UINT32 Stage) {
  *(volatile UINTN *)(UINTN)0xa83800a8 = (UINTN)FuxiReport;
  *(volatile UINT32 *)(UINTN)0xa8380100 = Stage;
  if (*(volatile UINT32 *)(UINTN)0xa83800a0 == Stage) FuxiReport(Stage);
}
#define FUXI_STAGE(n) FuxiStage(n)
#else
#define FUXI_STAGE(n) do {} while (0)
#endif
#ifdef FUXI_HOB_CHECK
#include "FuxiHobDiagnostic.h"
#endif

// First argument (x0) of the previous stage, saved by ModuleEntryPoint.S
extern UINT64  gSecEntryArg0;

// The library constructors ProcessLibraryConstructorList () runs for this module, in its generated order, called one by one so the screen
// shows which one a stall is in (an entry here that the generated list lacks fails to link, which is the check).
// Helper.S: clean and invalidate every data cache level by set/way (see there).
extern VOID SecCleanInvalidateDataCacheAll (VOID);

extern RETURN_STATUS EFIAPI BaseDebugLibSerialPortConstructor (VOID);
extern RETURN_STATUS EFIAPI ExtractGuidedSectionLibConstructor (VOID);
extern RETURN_STATUS EFIAPI ArmMmuBaseLibConstructor (VOID);
extern RETURN_STATUS EFIAPI LzmaDecompressLibConstructor (VOID);

// Walks the HOB list with a bound, so a zero-length or runaway entry is reported instead of looping forever in the constructors and in
// the FV decompression that follow (both search the list).
STATIC
VOID
CheckHobList (VOID)
{
  EFI_PEI_HOB_POINTERS  Hob;
  UINTN                 Count = 0;

  Hob.Raw = GetHobList ();
  while (!END_OF_HOB_LIST (Hob)) {
    if (Hob.Header->HobLength < sizeof (EFI_HOB_GENERIC_HEADER) || Count >= 16384) {
      DEBUG ((EFI_D_ERROR, "SEC: HOB list broken at entry %u: type 0x%x length %u\n", (UINT32)Count, (UINT32)Hob.Header->HobType, (UINT32)Hob.Header->HobLength));
      return;
    }

    Count++;
    Hob.Raw = GET_NEXT_HOB (Hob);
  }

  DEBUG ((EFI_D_WARN, "SEC: HOB list ok, %u entries\n", (UINT32)Count));
}

#ifndef MDEPKG_NDEBUG
STATIC
VOID
ClearFrameBuffer (VOID)
{
  EFI_MEMORY_REGION_DESCRIPTOR FrameBufferRegion;

  // Locate "Display Reserved" Memory Region
  LocateMemoryRegionByName ("Display Reserved", &FrameBufferRegion);
  LocateMemoryRegionByName ("Display_Reserved", &FrameBufferRegion);

  // Clear Memory Region
  if (FrameBufferRegion.Address != 0 && FrameBufferRegion.Length != 0) {
    ZeroMem ((VOID *)FrameBufferRegion.Address, FrameBufferRegion.Length);
  }
}

STATIC
VOID
PrintFirmwareVersion (VOID)
{
  // Clear Frame Buffer
  ClearFrameBuffer ();

  // Print UEFI Version Message
  DEBUG ((EFI_D_WARN, "\n"));
  DEBUG ((EFI_D_WARN, "Project Silicium for %a %a\n",            FixedPcdGetPtr (PcdSmbiosSystemManufacturer), FixedPcdGetPtr (PcdSmbiosSystemModel)));
  DEBUG ((EFI_D_WARN, "Firmware Version %s Build at %a on %a\n", PcdGetPtr (PcdFirmwareVersionString), __TIME__, __DATE__));
  DEBUG ((EFI_D_WARN, "\n"));
}
#endif

STATIC
EFI_STATUS
InitializeMemory (VOID)
{
  EFI_STATUS                    Status;
  EFI_HOB_HANDOFF_INFO_TABLE   *HobList;
#ifdef FUXI_HOB_CHECK
  UINTN UefiMemoryBase = FUXI_HOB_BASE;
  UINTN UefiMemorySize = FUXI_HOB_SIZE;
#else
  EFI_MEMORY_REGION_DESCRIPTOR  UefiMemoryRegion;

  // Locate "DXE Heap" Memory Region
  LocateMemoryRegionByName ("DXE Heap", &UefiMemoryRegion);
  LocateMemoryRegionByName ("DXE_Heap", &UefiMemoryRegion);

  // Save UEFI Memory Details
  UINTN UefiMemoryBase = UefiMemoryRegion.Address;
  UINTN UefiMemorySize = UefiMemoryRegion.Length;

  // Verify UEFI Memory Base
  if (UefiMemoryBase == 0 && UefiMemorySize == 0) {
    DEBUG ((EFI_D_ERROR, "Failed to Locate \"DXE Heap\" Memory Region!\n"));
    return EFI_NOT_FOUND;
  }

#endif

  // Initialize HOB List
  HobList = HobConstructor ((VOID *)UefiMemoryBase, UefiMemorySize, (VOID *)UefiMemoryBase, (VOID *)(UefiMemoryBase + UefiMemorySize));
#ifdef FUXI_HOB_CHECK
  FuxiCheckInitialHobs (HobList);
#endif
  PrePeiSetHobList (HobList);
#ifdef FUXI_SHELL_EXPORT
  if (PrePeiGetHobList () != HobList || UefiMemoryBase != 0xa8400000 || UefiMemorySize != 0x02000000) {
    return EFI_DEVICE_ERROR;
  }
#endif
  FUXI_STAGE (4);

  // Initialize MMU & Memory HOBs
  Status = MemoryPeim (UefiMemoryBase, UefiMemorySize);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  FUXI_STAGE (5);
  // Build Stack HOB
  BuildStackHob (FixedPcdGet64 (PcdCPUCoresStackBase), FixedPcdGet32 (PcdCPUCorePrimaryStackSize));

  return EFI_SUCCESS;
}

STATIC
#if defined (FUXI_SEC_MAIN) || defined (FUXI_PLATFORM_RETURN)
__attribute__((noinline))
#endif
VOID
SecMain (VOID)
{
  EFI_STATUS Status;

#ifndef FUXI_SEC_MAIN
  PlatformInitialize ();
  FUXI_STAGE (2);
#endif
#if defined (FUXI_SEC_MAIN) || defined (FUXI_PLATFORM_RETURN)
  // The fixed USB report has one 64-bit data word. Both addresses must fit
  // in 32 bits on this board before packing the live PC and SP.
  __asm__ volatile (
    "adr x2, .\n"
    "mov x1, sp\n"
    "orr x3, x1, x2\n"
    "lsr x3, x3, #32\n"
    "cbnz x3, 1f\n"
    "orr x1, x1, x2, lsl #32\n"
    "adrp x0, gSecEntryArg0\n"
    "ldr x0, [x0, :lo12:gSecEntryArg0]\n"
#ifdef FUXI_PLATFORM_RETURN
    "movz x16, #0\n"
    "movk x16, #0xa835, lsl #16\n"
#else
    "movz x16, #0xc000\n"
    "movk x16, #0xa834, lsl #16\n"
#endif
    "br x16\n"
    "1: b 1b"
    );
  __builtin_unreachable ();
#endif

#ifndef MDEPKG_NDEBUG
  // Initialize Serial Port
  Status = SerialPortInitialize ();
  if (EFI_ERROR (Status)) {
    return;
  }

  // Print Firmware Version
  PrintFirmwareVersion ();

  // Initialize Debug Agent
  InitializeDebugAgent (DEBUG_AGENT_INIT_POSTMEM_SEC, NULL, NULL);
  SaveAndSetDebugTimerInterrupt (TRUE);
#endif

  // Initialize Memory
  Status = InitializeMemory ();
  if (EFI_ERROR (Status)) {
#ifdef FUXI_SHELL_EXPORT
    FuxiReport ((UINT32)Status | 0xe0000000U);
#endif
    return;
  }

  DEBUG ((EFI_D_WARN, "SEC: memory HOBs done\n"));

  // Build CPU HOB
  BuildCpuHob (ArmGetPhysicalAddressBits (), PcdGet8 (PcdPrePiCpuIoSize));

  // Set the Boot Mode
  SetBootMode (BOOT_WITH_DEFAULT_SETTINGS);

  // Initialize Platform HOBs
  Status = PlatformPeim ();
  DEBUG ((EFI_D_WARN, "SEC: platform HOBs done (%r)\n", Status));
  if (EFI_ERROR (Status)) {
    return;
  }

  // Pass on what the previous stage handed over in x0 (a DT address for a
  // Linux-style boot loader), so a DXE driver can use it.
  {
    UINT64  EntryArg = gSecEntryArg0;

    BuildGuidDataHob (&gSiliciumEntryArgHobGuid, &EntryArg, sizeof (EntryArg));
  }

  CheckHobList ();

  FUXI_STAGE (6);
  // Run Library Cconstructors
  DEBUG ((EFI_D_WARN, "SEC: constructor debug\n"));
  BaseDebugLibSerialPortConstructor ();
  DEBUG ((EFI_D_WARN, "SEC: constructor guided-section\n"));
  ExtractGuidedSectionLibConstructor ();
  DEBUG ((EFI_D_WARN, "SEC: constructor mmu\n"));
  ArmMmuBaseLibConstructor ();
  DEBUG ((EFI_D_WARN, "SEC: constructor lzma\n"));
  LzmaDecompressLibConstructor ();
  DEBUG ((EFI_D_WARN, "SEC: constructors done\n"));
  CheckHobList ();

  FUXI_STAGE (7);
  // Decompress all FVs
  Status = DecompressFirstFv ();
  DEBUG ((EFI_D_WARN, "SEC: FV decompressed (%r)\n", Status));
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "Failed to Decompress FV! Status = %r\n", Status));
    return;
  }

  FUXI_STAGE (8);
  // Load DXE Core
  DEBUG ((EFI_D_WARN, "SEC: loading DXE core\n"));
  Status = LoadDxeCoreFromFv (NULL, 0);
  if (EFI_ERROR (Status)) {
    DEBUG ((EFI_D_ERROR, "Failed to Load DXE Core! Status = %r\n", Status));
  }
}

VOID
SecEntry (VOID)
{
#if defined (FUXI_SEC_C_ENTRY)
  // The packer checks that MOV x1, SP is the first instruction at SecEntry.
  // x20 retains the original ABL device tree across the pre-C assembly.
  __asm__ volatile (
    "mov x1, sp\n"
    "mov x0, x20\n"
    "movz x16, #0x8000\n"
    "movk x16, #0xa834, lsl #16\n"
    "br x16"
    );
  __builtin_unreachable ();
#endif
  // The previous stage ran with its caches on. Clean and invalidate them before anything else: the UEFI writes its HOB tables and heap with
  // the MMU and caches off, and lines the previous stage left would hide those writes (or be written back over them) once the caches are on.
  SecCleanInvalidateDataCacheAll ();

  // Disable Data Cache
  ArmDisableDataCache ();

  // Invalidate Instruction Cache
  ArmInvalidateInstructionCache ();

  // Enable Instruction Cache
  ArmEnableInstructionCache ();

  // Write back and invalidate Stack & UEFI FD D-Cache. A plain invalidate would discard what the entry code just stored there
  // (live stack frames, gSecEntryArg0) if the previous stage left the data cache on.
  WriteBackInvalidateDataCacheRange ((VOID *)FixedPcdGet64 (PcdCPUCoresStackBase), FixedPcdGet32 (PcdCPUCorePrimaryStackSize));
  WriteBackInvalidateDataCacheRange ((VOID *)FixedPcdGet64 (PcdFdBaseAddress),     FixedPcdGet32 (PcdFdSize));

  // Verify Exception Vector Table
  ASSERT (((UINTN)SecVectorTable & ARM_VECTOR_TABLE_ALIGNMENT) == 0);

  // Enable new Exception Vector Table
  ArmWriteVBar ((UINTN)SecVectorTable);

  FUXI_STAGE (1);
  // Enter Main SEC Function
  SecMain ();
}
