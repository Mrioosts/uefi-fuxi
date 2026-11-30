// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <Uefi.h>
#include <Protocol/SimpleTextIn.h>
#include <Protocol/SimpleTextOut.h>
#include <Protocol/FirmwareVolume2.h>
#include <Protocol/LoadedImage.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/DevicePathLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/ArmLib.h>

// This complete capture area is part of the ABL-loaded image.
#define CAPTURE ((volatile CAPTURE_DATA *)(UINTN)0xA8380100)
#define REPORT_TREE ((VOID *)(UINTN)0xA8380000)
#define REPORT_ENTRY ((VOID (*)(VOID *,UINTN))(UINTN)0xA8348000)
typedef struct {
  UINT32 Stage, Used, Overflow, Reserved;
  UINT64 Status;
  CHAR8 Text[65536];
} CAPTURE_DATA;
STATIC EFI_GUID ShellFile = {0x7c04a583,0x9e3e,0x4f1c,{0xad,0x65,0xe0,0x52,0x68,0xd0,0xb4,0xd1}};
STATIC EFI_SIMPLE_TEXT_OUTPUT_MODE Mode = {1,0,7,0,0,TRUE};
STATIC EFI_STATUS EFIAPI OutReset(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *This,BOOLEAN Extended) {return EFI_SUCCESS;}
STATIC EFI_STATUS EFIAPI OutString(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *This,CHAR16 *String) {
  while (*String) {
    CHAR16 Ch=*String++;
    if (CAPTURE->Used >= sizeof(CAPTURE->Text)-1) {CAPTURE->Overflow=1;return EFI_OUT_OF_RESOURCES;}
    CAPTURE->Text[CAPTURE->Used++]=Ch<128?(CHAR8)Ch:'?';
    if (Ch=='\r') Mode.CursorColumn=0;
    else if (Ch=='\n') Mode.CursorRow=(Mode.CursorRow+1)%100;
    else if (++Mode.CursorColumn>=160) {Mode.CursorColumn=0;Mode.CursorRow=(Mode.CursorRow+1)%100;}
  }
  return EFI_SUCCESS;
}
STATIC EFI_STATUS EFIAPI Test(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *This,CHAR16 *String) {return EFI_SUCCESS;}
STATIC EFI_STATUS EFIAPI Query(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *This,UINTN Number,UINTN *Cols,UINTN *Rows) {
  if(Number) return EFI_UNSUPPORTED;
  *Cols=160;*Rows=100;return EFI_SUCCESS;
}
STATIC EFI_STATUS EFIAPI SetMode(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *This,UINTN Number) {return Number==0?EFI_SUCCESS:EFI_UNSUPPORTED;}
STATIC EFI_STATUS EFIAPI Attr(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *This,UINTN Value) {Mode.Attribute=(INT32)Value;return EFI_SUCCESS;}
STATIC EFI_STATUS EFIAPI Clear(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *This) {Mode.CursorColumn=0;Mode.CursorRow=0;return EFI_SUCCESS;}
STATIC EFI_STATUS EFIAPI Cursor(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *This,UINTN Col,UINTN Row) {Mode.CursorColumn=(INT32)Col;Mode.CursorRow=(INT32)Row;return EFI_SUCCESS;}
STATIC EFI_STATUS EFIAPI Visible(EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL *This,BOOLEAN Value) {Mode.CursorVisible=Value;return EFI_SUCCESS;}
STATIC EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL Out = {OutReset,OutString,Test,Query,SetMode,Attr,Clear,Cursor,Visible,&Mode};
STATIC EFI_STATUS EFIAPI InReset(EFI_SIMPLE_TEXT_INPUT_PROTOCOL *This,BOOLEAN Extended) {return EFI_SUCCESS;}
STATIC EFI_STATUS EFIAPI ReadKey(EFI_SIMPLE_TEXT_INPUT_PROTOCOL *This,EFI_INPUT_KEY *Key) {return EFI_NOT_READY;}
STATIC VOID EFIAPI WaitKey(EFI_EVENT Event,VOID *Context) {}
STATIC EFI_SIMPLE_TEXT_INPUT_PROTOCOL In={InReset,ReadKey,NULL};

STATIC EFI_STATUS RunShell(EFI_HANDLE Parent) {
  EFI_HANDLE Console=NULL,Application=NULL,*Volumes=NULL;
  UINTN Count=0;
  EFI_LOADED_IMAGE_PROTOCOL *Loaded;
  MEDIA_FW_VOL_FILEPATH_DEVICE_PATH FileNode;
  STATIC CHAR16 Command[]=L"Shell.efi -nostartup -nomap -nointerrupt -exit memmap";
  EFI_STATUS S=gBS->CreateEvent(EVT_NOTIFY_WAIT,TPL_CALLBACK,WaitKey,NULL,&In.WaitForKey);
  if(EFI_ERROR(S)) return S;
  S=gBS->InstallMultipleProtocolInterfaces(&Console,&gEfiSimpleTextInProtocolGuid,&In,&gEfiSimpleTextOutProtocolGuid,&Out,NULL);
  if(EFI_ERROR(S)) return S;
  gST->ConIn=&In;gST->ConsoleInHandle=Console;
  gST->ConOut=&Out;gST->ConsoleOutHandle=Console;gST->StdErr=&Out;gST->StandardErrorHandle=Console;
  gST->Hdr.CRC32=0;gBS->CalculateCrc32(gST,gST->Hdr.HeaderSize,&gST->Hdr.CRC32);
  S=gBS->LocateHandleBuffer(ByProtocol,&gEfiFirmwareVolume2ProtocolGuid,NULL,&Count,&Volumes);
  if(EFI_ERROR(S)) return S;
  FileNode.Header.Type=MEDIA_DEVICE_PATH;
  FileNode.Header.SubType=MEDIA_PIWG_FW_FILE_DP;
  SetDevicePathNodeLength(&FileNode.Header,sizeof(FileNode));
  CopyGuid(&FileNode.FvFileName,&ShellFile);
  S=EFI_NOT_FOUND;
  for(UINTN I=0;I<Count;I++) {
    EFI_DEVICE_PATH_PROTOCOL *Path=AppendDevicePathNode(DevicePathFromHandle(Volumes[I]),&FileNode.Header);
    if(!Path) continue;
    S=gBS->LoadImage(FALSE,Parent,Path,NULL,0,&Application);
    FreePool(Path);
    if(!EFI_ERROR(S)) break;
  }
  FreePool(Volumes);
  if(EFI_ERROR(S)) return S;
  S=gBS->HandleProtocol(Application,&gEfiLoadedImageProtocolGuid,(VOID **)&Loaded);
  if(EFI_ERROR(S)) return S;
  Loaded->LoadOptions=Command;Loaded->LoadOptionsSize=sizeof(Command);
  CAPTURE->Stage=0x31;
  return gBS->StartImage(Application,NULL,NULL);
}

EFI_STATUS EFIAPI StartConsole(EFI_HANDLE ImageHandle,EFI_SYSTEM_TABLE *SystemTable) {
  CAPTURE->Stage=0x30;
  EFI_STATUS S=RunShell(ImageHandle);
  CAPTURE->Status=S;
  CAPTURE->Stage=0x32;
  // The resident SEC routine remains executable across the MMU transition.
  ((VOID (*)(UINTN))(*(volatile UINTN *)(UINTN)0xa83800a8))(0x53484c4c);
  return EFI_DEVICE_ERROR;
}
