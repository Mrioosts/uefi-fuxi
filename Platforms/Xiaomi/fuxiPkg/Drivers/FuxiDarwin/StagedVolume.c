// SPDX-License-Identifier: BSD-2-Clause-Patent
// Read-only boot media inside the image delivered by ABL.
#include <Uefi.h>
#include <Guid/FileInfo.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Protocol/SimpleFileSystem.h>
#include <Protocol/UniXNULoader.h>
#include <Protocol/Timer.h>
#include <PiDxe.h>
#include <Guid/DxeServices.h>
#include <Pi/PiDxeCis.h>
#include "Layout.h"

typedef struct {
  EFI_FILE_PROTOCOL Protocol;
  CONST CHAR16 *Path;
  CONST VOID *Bytes;
  UINTN Size;
  UINTN Position;
} STAGED_FILE;

STATIC STAGED_FILE Files[] = {
  { {0}, L"\\kernel.macho", (VOID *)(UINTN)KERNEL_PA, KERNEL_BYTES, 0 },
  { {0}, L"\\kernel.macho.adt", (VOID *)(UINTN)ADT_PA, ADT_BYTES, 0 }
};
STATIC EFI_FILE_PROTOCOL Root;
STATIC EFI_SIMPLE_FILE_SYSTEM_PROTOCOL Volume;
STATIC EFI_STATUS EFIAPI Close(EFI_FILE_PROTOCOL *This) { return EFI_SUCCESS; }
STATIC EFI_STATUS EFIAPI Open(EFI_FILE_PROTOCOL *This, EFI_FILE_PROTOCOL **Out,
                               CHAR16 *Name, UINT64 Mode, UINT64 Attributes) {
  if (Mode != EFI_FILE_MODE_READ) return EFI_WRITE_PROTECTED;
  for (UINTN I=0; I<ARRAY_SIZE(Files); ++I) {
    if (StrCmp(Name, Files[I].Path)==0) {
      Files[I].Position=0;
      *Out=&Files[I].Protocol;
      return EFI_SUCCESS;
    }
  }
  return EFI_NOT_FOUND;
}
STATIC EFI_STATUS EFIAPI Read(EFI_FILE_PROTOCOL *This, UINTN *Count, VOID *Buffer) {
  STAGED_FILE *File=(STAGED_FILE *)This;
  *Count=MIN(*Count,File->Size-File->Position);
  CopyMem(Buffer,(CONST UINT8 *)File->Bytes+File->Position,*Count);
  File->Position+=*Count;
  return EFI_SUCCESS;
}
STATIC EFI_STATUS EFIAPI Info(EFI_FILE_PROTOCOL *This, EFI_GUID *Type, UINTN *Size, VOID *Buffer) {
  STAGED_FILE *File=(STAGED_FILE *)This;
  UINTN Need=SIZE_OF_EFI_FILE_INFO+StrSize(File->Path+1);
  if (!CompareGuid(Type,&gEfiFileInfoGuid)) return EFI_UNSUPPORTED;
  if (*Size<Need) { *Size=Need; return EFI_BUFFER_TOO_SMALL; }
  EFI_FILE_INFO *Entry=Buffer;
  ZeroMem(Entry,Need);
  Entry->Size=Need;
  Entry->PhysicalSize=Entry->FileSize=File->Size;
  Entry->Attribute=EFI_FILE_READ_ONLY;
  CopyMem(Entry->FileName,File->Path+1,StrSize(File->Path+1));
  *Size=Need;
  return EFI_SUCCESS;
}
STATIC EFI_STATUS EFIAPI OpenVolume(EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *This, EFI_FILE_PROTOCOL **Out) {
  *Out=&Root;
  return EFI_SUCCESS;
}
// Only this file can be borrowed; all other inputs retain DarwinBoot's normal pool ownership.
BOOLEAN FuxiBorrow(EFI_FILE_PROTOCOL *File, UINTN Size, VOID **Bytes) {
  if (File!=&Files[0].Protocol || Size!=Files[0].Size) return FALSE;
  *Bytes=(VOID *)Files[0].Bytes;
  return TRUE;
}
VOID FuxiRelease(VOID *Buffer) {
  if (Buffer!=Files[0].Bytes) FreePool(Buffer);
}
EFI_STATUS EFIAPI DarwinBootEntry(EFI_HANDLE Image, EFI_SYSTEM_TABLE *St);
EFI_STATUS EFIAPI StartFuxi(EFI_HANDLE Image, EFI_SYSTEM_TABLE *St) {
  volatile UINT64 *Record=(VOID *)(UINTN)0xa8390800;
  EFI_GUID DxeGuid=DXE_SERVICES_TABLE_GUID;
  EFI_DXE_SERVICES *Ds=NULL;
  EFI_GCD_MEMORY_SPACE_DESCRIPTOR D;
  EFI_HANDLE Media=NULL;
  UNIXNU_LOADER_PROTOCOL *Loader;
  UNIXNU_LOADER_BOOT_REQUEST Request={0};
  Print(L"FUXI: fdt=0x%lx size=%lu gate=%lu\n",Record[0],Record[1],Record[4]);
  if (Record[3]!=0x4655545245463031ULL || Record[4]!=0) return EFI_ACCESS_DENIED;
#ifdef FUXI_PROBE_BASE
  VOID FuxiReportBootState (VOID);
  if (*(volatile UINT32 *)(UINTN)MODE_PA == 1) FuxiReportBootState ();
#endif
  EFI_TIMER_ARCH_PROTOCOL *Timer;
  EFI_GUID TimerGuid=EFI_TIMER_ARCH_PROTOCOL_GUID;
  UINT64 Period;
  EFI_STATUS TimerStatus=gBS->LocateProtocol(&TimerGuid,NULL,(VOID **)&Timer);
  if (EFI_ERROR(TimerStatus)) return TimerStatus;
  TimerStatus=Timer->GetTimerPeriod(Timer,&Period);
  if (EFI_ERROR(TimerStatus) || Period==0) return EFI_NOT_READY;
  Print(L"FUXI: architectural timer period=%lu (100 ns)\n",Period);
  EFI_STATUS S=EfiGetSystemConfigurationTable(&DxeGuid,(VOID **)&Ds);
  if (EFI_ERROR(S)) return S;
  S=Ds->GetMemorySpaceDescriptor(BANK_PA,&D);
  if (EFI_ERROR(S)) return S;
  if (D.GcdMemoryType!=EfiGcdMemoryTypeNonExistent || D.BaseAddress>BANK_PA ||
      D.Length<BANK_BYTES || BANK_PA-D.BaseAddress>D.Length-BANK_BYTES) return EFI_ACCESS_DENIED;
  S=Ds->AddMemorySpace(EfiGcdMemoryTypeSystemMemory,BANK_PA,BANK_BYTES,EFI_MEMORY_WB);
  if (EFI_ERROR(S)) return S;
  Root.Open=Open;
  Root.Close=Close;
  for (UINTN I=0; I<ARRAY_SIZE(Files); ++I) {
    Files[I].Protocol.Close=Close; Files[I].Protocol.GetInfo=Info; Files[I].Protocol.Read=Read;
  }
  Volume.Revision=EFI_SIMPLE_FILE_SYSTEM_PROTOCOL_REVISION;
  Volume.OpenVolume=OpenVolume;
  S=gBS->InstallProtocolInterface(&Media,&gEfiSimpleFileSystemProtocolGuid,EFI_NATIVE_INTERFACE,&Volume);
  if (EFI_ERROR(S)) return S;
  S=DarwinBootEntry(Image,St);
  if (!EFI_ERROR(S)) S=gBS->LocateProtocol(&gUniXNULoaderProtocolGuid,NULL,(VOID **)&Loader);
  if (!EFI_ERROR(S)) {
    Request.Volume=Media;
    Request.KernelPath=Files[0].Path;
    Request.BootArgs=L"-v serial=3 cpus=1 use_contiguous_hint=0";
    Print(L"FUXI: DarwinBoot opening kernel.macho (%lu bytes)\n",(UINT64)Files[0].Size);
    S=Loader->Boot(Loader,&Request);
  }
  // FuxiShell's caller immediately captures the transcript and resets.
  Print(L"FUXI: loader returned %r\n",S);
  gBS->UninstallProtocolInterface(Media,&gEfiSimpleFileSystemProtocolGuid,&Volume);
  if (!EFI_ERROR(gBS->LocateProtocol(&gUniXNULoaderProtocolGuid,NULL,(VOID **)&Loader)))
    gBS->UninstallProtocolInterface(Image,&gUniXNULoaderProtocolGuid,Loader);
  return S;
}
