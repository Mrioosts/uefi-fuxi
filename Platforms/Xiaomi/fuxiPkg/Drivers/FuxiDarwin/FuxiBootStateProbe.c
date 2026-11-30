// SPDX-License-Identifier: BSD-2-Clause-Patent
// Diagnostic only. Report the provenance of each observation separately.
#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/FdtLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Protocol/EFIVerifiedBoot.h>
#include "Layout.h"

STATIC BOOLEAN
ReadAddress (CONST VOID *Fdt, INT32 Node, CONST CHAR8 *Name, UINT64 *Value)
{
  INT32 Length;
  CONST UINT8 *Data = FdtGetProp (Fdt, Node, Name, &Length);
  if (Data == NULL || (Length != 4 && Length != 8)) return FALSE;
  *Value = 0;
  for (INT32 I = 0; I < Length; ++I) *Value = (*Value << 8) | Data[I];
  return TRUE;
}

STATIC BOOLEAN
Space (UINT8 C)
{
  return C == ' ' || C == '\t' || C == '\r';
}

STATIC VOID
ReportField (CONST UINT8 *Data, UINTN Size, CONST CHAR8 *Key,
             CONST CHAR8 *CONST *Values, UINTN Count)
{
  UINTN KeySize = AsciiStrLen (Key);
  CONST CHAR8 *Result = "absent";
  BOOLEAN Seen = FALSE;
  for (UINTN Pos = 0; Pos < Size;) {
    UINTN Start = Pos;
    while (Pos < Size && Data[Pos] != '\n' && Data[Pos] != 0) ++Pos;
    UINTN End = Pos++;
    while (Start < End && Space (Data[Start])) ++Start;
    if (End - Start <= KeySize || CompareMem (Data + Start, Key, KeySize) != 0) continue;
    Start += KeySize;
    while (Start < End && Space (Data[Start])) ++Start;
    if (Start == End || Data[Start++] != '=') continue;
    if (Seen) { Result = "duplicate"; break; }
    Seen = TRUE;
    while (Start < End && Space (Data[Start])) ++Start;
    while (Start < End && Space (Data[End - 1])) --End;
    if (End - Start >= 2 && Data[Start] == '"' && Data[End - 1] == '"') { ++Start; --End; }
    Result = "unrecognized";
    for (UINTN I = 0; I < Count; ++I) {
      if (End - Start == AsciiStrLen (Values[I]) &&
          CompareMem (Data + Start, Values[I], End - Start) == 0) Result = Values[I];
    }
  }
  Print (L"FUXI: bootconfig %a=%a\n", Key, Result);
}

STATIC VOID
ReportBootconfig (VOID)
{
  CONST VOID *Fdt = (CONST VOID *)(UINTN)0xaa400000; // Board's gated copy.
  INT32 Chosen = FdtPathOffset (Fdt, "/chosen");
  UINT64 Start, End;
  if (Chosen < 0 || !ReadAddress (Fdt, Chosen, "linux,initrd-start", &Start) ||
      !ReadAddress (Fdt, Chosen, "linux,initrd-end", &End) ||
      Start > FUXI_PROBE_BASE || End < FUXI_PROBE_BASE + 20 || End > FUXI_PROBE_LIMIT) {
    Print (L"FUXI: bootconfig outside qualified window\n");
    return;
  }
  // Linux accepts up to three trailing alignment bytes after the magic.
  for (UINTN Pad = 0; Pad < 4 && End - FUXI_PROBE_BASE >= 20 + Pad; ++Pad) {
    CONST UINT8 *Magic = (CONST UINT8 *)(UINTN)(End - Pad - 12);
    if (CompareMem (Magic, "#BOOTCONFIG\n", 12) != 0) continue;
    UINT32 Size = ReadUnaligned32 ((CONST UINT32 *)(Magic - 8));
    UINT32 Expected = ReadUnaligned32 ((CONST UINT32 *)(Magic - 4));
    if (Size == 0 || Size > (UINTN)(Magic - 8) - FUXI_PROBE_BASE) break;
    CONST UINT8 *Data = Magic - 8 - Size;
    UINT32 Sum = 0;
    for (UINT32 I = 0; I < Size; ++I) Sum += Data[I];
    if (Sum != Expected) break;
    Print (L"FUXI: bootconfig trailer ok bytes=%u\n", Size);
    STATIC CONST CHAR8 *CONST Colors[] = {"green", "orange", "yellow", "red"};
    STATIC CONST CHAR8 *CONST Locks[] = {"locked", "unlocked"};
    STATIC CONST CHAR8 *CONST Bits[] = {"0", "1"};
    ReportField (Data, Size, "androidboot.verifiedbootstate", Colors, ARRAY_SIZE (Colors));
    ReportField (Data, Size, "androidboot.vbmeta.device_state", Locks, ARRAY_SIZE (Locks));
    ReportField (Data, Size, "androidboot.flash.locked", Bits, ARRAY_SIZE (Bits));
    return;
  }
  Print (L"FUXI: bootconfig trailer missing or invalid\n");
}

VOID
FuxiReportBootState (VOID)
{
  QCOM_VERIFIEDBOOT_PROTOCOL *Vb = NULL;
  EFI_STATUS Status = gBS->LocateProtocol (&gEfiQcomVerifiedBootProtocolGuid, NULL, (VOID **)&Vb);
  Print (L"FUXI: secondary UEFI VerifiedBoot locate=%r\n", Status);
  if (Status == EFI_SUCCESS && Vb != NULL) {
    Print (L"FUXI: VerifiedBoot revision=0x%lx\n", Vb->Revision);
    if (Vb->Revision == QCOM_VERIFIEDBOOT_PROTOCOL_REVISION) {
      if (Vb->VBGetBootState != NULL) {
        boot_state_t State = BOOT_STATE_MAX;
        Status = Vb->VBGetBootState (Vb, &State);
        Print (L"FUXI: VBGetBootState status=%r\n", Status);
        if (Status == EFI_SUCCESS && (UINT32)State <= (UINT32)RED) {
          STATIC CONST CHAR8 *CONST Colors[] = {"green", "orange", "yellow", "red"};
          Print (L"FUXI: VerifiedBoot color=%a\n", Colors[State]);
        }
      }
      if (Vb->VBIsDeviceSecure != NULL) {
        BOOLEAN Secure = 0xff;
        Status = Vb->VBIsDeviceSecure (Vb, &Secure);
        Print (L"FUXI: VBIsDeviceSecure status=%r\n", Status);
        if (Status == EFI_SUCCESS && Secure <= 1)
          Print (L"FUXI: VerifiedBoot device-secure=%u\n", (UINT32)Secure);
      }
    }
  }
  ReportBootconfig ();
}
