// Evaluate the ABL handoff before publishing the optional identity mapping.
#include <Library/BaseMemoryLib.h>
#include <Library/BaseLib.h>
#include <Library/FdtLib.h>
#include "ApprovedFdt.h"

#define RECORD ((volatile UINT64 *)(UINTN)0xa8390800)
#define LIVE ((CONST VOID *)(UINTN)0xaa400000)
#define REF ((CONST VOID *)(UINTN)0xaa500000)
#define HIGH_BASE 0x900000000ULL
#define HIGH_END 0x940200000ULL

STATIC BOOLEAN SameProp(INT32 Live, INT32 Ref, CONST CHAR8 *Name) {
  INT32 A, B;
  CONST VOID *P=FdtGetProp(LIVE,Live,Name,&A), *Q=FdtGetProp(REF,Ref,Name,&B);
  return P && Q && A>0 && A==B && CompareMem(P,Q,A)==0;
}
STATIC BOOLEAN ReadAddress(INT32 Node, CONST CHAR8 *Name, UINT64 *Address, BOOLEAN *Present) {
  INT32 Len=0;
  CONST UINT8 *P=FdtGetProp(LIVE,Node,Name,&Len);
  *Address=0;
  *Present=(P!=NULL);
  if (!P) return Len==-1;
  if (Len!=4 && Len!=8) return FALSE;
  for (INT32 I=0;I<Len;++I) *Address=(*Address<<8)|P[I];
  return TRUE;
}
STATIC BOOLEAN Telemetry(CONST CHAR8 *P, UINTN N, CONST CHAR8 *Prefix, BOOLEAN Hex) {
  UINTN K=AsciiStrLen(Prefix);
  if (N<=K || N-K>16 || CompareMem(P,Prefix,K)) return FALSE;
  for (;K<N;++K) {
    if (P[K]>='0' && P[K]<='9') continue;
    if (Hex && ((P[K]>='a' && P[K]<='f') || (P[K]>='A' && P[K]<='F'))) continue;
    return FALSE;
  }
  return TRUE;
}
STATIC BOOLEAN SameArgs(INT32 Ch) {
  INT32 L,R;
  CONST CHAR8 *A=FdtGetProp(LIVE,Ch,"bootargs",&L), *B=FdtGetProp(REF,FdtPathOffset(REF,"/chosen"),"bootargs",&R);
  if (!A || !B || L<1 || R<1 || A[L-1] || B[R-1]) return FALSE;
  INT32 I=0,J=0;
  while (I<L-1 || J<R-1) {
    while (I<L-1 && A[I]==' ') ++I;
    while (J<R-1 && B[J]==' ') ++J;
    INT32 X=I,Y=J;
    while (I<L-1 && A[I]!=' ') ++I;
    while (J<R-1 && B[J]!=' ') ++J;
    UINTN N=I-X,M=J-Y;
    if (N==M && !CompareMem(A+X,B+Y,N)) continue;
    if (Telemetry(A+X,N,"hwid.build_adc=",FALSE) && Telemetry(B+Y,M,"hwid.build_adc=",FALSE)) continue;
    if (Telemetry(A+X,N,"hwid.project_adc=",FALSE) && Telemetry(B+Y,M,"hwid.project_adc=",FALSE)) continue;
    if (Telemetry(A+X,N,"bootinfo.pureason=0x",TRUE) && Telemetry(B+Y,M,"bootinfo.pureason=0x",TRUE)) continue;
    return FALSE;
  }
  return TRUE;
}
STATIC UINTN CheckBank(VOID) {
  if (RECORD[3]!=0x4655545245463031ULL || RECORD[0]>=HIGH_BASE || RECORD[0]+RECORD[1]>HIGH_BASE) return 1;
  if (FdtCheckHeader(LIVE)!=0 || FdtCheckHeader(REF)!=0 || FdtTotalSize(LIVE)!=RECORD[1] ||
      RECORD[1]>0x100000 || FdtGetNumberOfReserveMapEntries(LIVE)!=0) return 2;
  if (FdtAddressCells(LIVE,0)!=2 || FdtSizeCells(LIVE,0)!=2 ||
      !SameProp(0,0,"model") || !SameProp(0,0,"compatible") || !SameProp(0,0,"qcom,board-id")) return 3;
  INT32 M=FdtPathOffset(LIVE,"/memory"), R=FdtPathOffset(REF,"/memory");
  if (M<0 || R<0 || !SameProp(M,R,"reg") || !SameProp(M,R,"device_type")) return 4;
  INT32 Len;
  if (FdtGetProp(LIVE,M,"linux,usable-memory",&Len) || FdtGetProp(LIVE,M,"status",&Len)) return 5;
  UINT32 S=FdtSizeDtStrings(LIVE);
  if (S!=FdtSizeDtStrings(REF) || (UINT64)FdtOffsetDtStrings(LIVE)+S>RECORD[1] ||
      CompareMem((UINT8 *)LIVE+FdtOffsetDtStrings(LIVE),(UINT8 *)REF+FdtOffsetDtStrings(REF),S)!=0) return 6;
  M=FdtPathOffset(LIVE,"/reserved-memory"); R=FdtPathOffset(REF,"/reserved-memory");
  CONST VOID *P=M<0?NULL:FdtOffsetPointer(LIVE,M,RESERVED_SUBTREE_BYTES);
  CONST VOID *Q=R<0?NULL:FdtOffsetPointer(REF,R,RESERVED_SUBTREE_BYTES);
  if (!P || !Q || CompareMem(P,Q,RESERVED_SUBTREE_BYTES)!=0) return 7;
  INT32 Ch=FdtPathOffset(LIVE,"/chosen");
  if (Ch<0 || FdtGetProp(LIVE,Ch,"linux,usable-memory-range",&Len) ||
      FdtGetProp(LIVE,Ch,"linux,elfcorehdr",&Len) || FdtGetProp(LIVE,Ch,"linux,uefi-system-table",&Len)) return 8;
  UINT64 A,B;
  BOOLEAN HasA,HasB;
  if (!ReadAddress(Ch,"linux,initrd-start",&A,&HasA) || !ReadAddress(Ch,"linux,initrd-end",&B,&HasB) ||
      HasA!=HasB || (HasA && (A>B || (A<HIGH_END && B>HIGH_BASE)))) return 9;
  // The reference has already been checked for boot-time memory restrictions.
  if (!SameArgs(Ch)) return 10;
  if (!SameProp(FdtPathOffset(LIVE,"/soc/interrupt-controller@17100000"),FdtPathOffset(REF,"/soc/interrupt-controller@17100000"),"compatible")) return 11;
  if (!SameProp(FdtPathOffset(LIVE,"/soc/interrupt-controller@17100000"),FdtPathOffset(REF,"/soc/interrupt-controller@17100000"),"reg")) return 11;
  if (!SameProp(FdtPathOffset(LIVE,"/soc/interrupt-controller@17100000"),FdtPathOffset(REF,"/soc/interrupt-controller@17100000"),"redistributor-stride")) return 11;
  if (!SameProp(FdtPathOffset(LIVE,"/soc/interrupt-controller@17100000"),FdtPathOffset(REF,"/soc/interrupt-controller@17100000"),"#interrupt-cells")) return 11;
  if (!SameProp(FdtPathOffset(LIVE,"/soc"),FdtPathOffset(REF,"/soc"),"ranges")) return 12;
  if (!SameProp(FdtPathOffset(LIVE,"/soc"),FdtPathOffset(REF,"/soc"),"#address-cells")) return 12;
  if (!SameProp(FdtPathOffset(LIVE,"/soc"),FdtPathOffset(REF,"/soc"),"#size-cells")) return 12;
  if (!SameProp(FdtPathOffset(LIVE,"/soc/timer"),FdtPathOffset(REF,"/soc/timer"),"compatible")) return 11;
  if (!SameProp(FdtPathOffset(LIVE,"/soc/timer"),FdtPathOffset(REF,"/soc/timer"),"interrupts")) return 11;
  if (!SameProp(FdtPathOffset(LIVE,"/soc/timer"),FdtPathOffset(REF,"/soc/timer"),"clock-frequency")) return 11;
  return 0;
}
