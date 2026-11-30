#!/usr/bin/env python3
"""Build the fuxi RAM-only DarwinBoot target from the qualified high-window target."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tomllib
import zlib

def replace(text, before, after):
    if text.count(before) != 1:
        raise ValueError(f"source changed: {before}")
    return text.replace(before, after)

def run(*args):
    subprocess.run(args, check=True)

def sha(data):
    return hashlib.sha256(data).hexdigest()

p = argparse.ArgumentParser()
for arg in ("core","device","kernel","approved-fdt","reporter","dest"):
    p.add_argument("--"+arg, type=Path, required=True)
p.add_argument("--chip-id",required=True,help="local board identity seed in hex")
p.add_argument("--probe-verified-boot", action="store_true",
               help="build only the read-only Verified Boot preflight image")
a=p.parse_args()
root=Path.cwd()
board=root/"Platforms/Xiaomi/fuxiPkg"
build=root/"Build/fuxiDarwin"
build.mkdir(exist_ok=True)
a.dest.mkdir(exist_ok=True,parents=True)
core=a.core.resolve()
sys.path.insert(0,str(core/"scripts"))
from unixnu.devicetree import generate, read_fdt, registers, physical
from unixnu.profiles import merge

kernel=a.kernel.read_bytes()
ref=a.approved_fdt.read_bytes()
# Each digest selects a captured ABL reference qualified by a physical window test.
qualified_fdt = {
    "94b4fd5f86e0d7a940da36bfe14170a5387c9d064981b2b9cdb3851ffb79545b": "OS3.0.309.0.WMCCNXM",
    "ca9c7ecad3de6675cf237826def0ba6e241c73f576607e48fb1d4ad276cdb99c": "OS3.0.310.0.WMCCNXM",
}
if sha(kernel)!="a1d464c404c148a42f3312fa14f685518b0950c1053af1459e31c9100b513490" or sha(ref) not in qualified_fdt:
    raise ValueError("require the qualified board DT and the 24A446 baseline kernel")
live=read_fdt(ref)
head,stage=0xa8000000,0xaa600000
end=stage+len(kernel)
if end%4096 or end>0xaffff000:
    raise ValueError("staging reaches the upper reservation")
bank,window,size=0x900000000,0x900004000,1<<30
bank_bytes=0x40200000
for start,stop in ((head,end),(bank,bank+bank_bytes)):
    ram=next(n for n in live.children if n.name=="memory")
    if not any(base<=start<stop<=base+n for base,n in registers(ram)):
        raise ValueError("outside physical DRAM")
    reserved=next(n for n in live.children if n.name=="reserved-memory")
    for node in reserved.children:
        if any(n and base<stop and start<base+n for base,n in registers(node)):
            raise ValueError(f"overlaps {node.name}")

# Project only owned RAM into the kernel's hardware view. Keep the original multi-bank tree for the gate.
device=a.device.resolve()
cfg=tomllib.loads((device/"board.toml").read_text())
profile=cfg["board"]["os_profile"]
cfg=merge(tomllib.loads((core/"profiles/os"/profile/"profile.toml").read_text()),cfg)
cfg["payload"]["adt"]["owned_memory_size"]=size
hw=build/"handoff.dtb"
dtsi=list((core/"out/feeds").glob("UniXNU-sm8550-common-*/dts/sm8550.dtsi"))
if len(dtsi)!=1: raise ValueError("need the selected SM8550 feed")
run("dtc","-q","-I","dts","-O","dtb","-i",dtsi[0].parent,"-o",hw,device/"dts/fuxi.dts")
run("fdtput","-t","x",hw,"/memory@80000000","reg","9","4000","0","40000000")
run("fdtput","-r",hw,"/cpus/cpu-map")
adt=generate(hw,cfg,unique_chip_id=a.chip_id)
if not (0<len(adt)<0x20000 and len(ref)<=0xd0000):
    raise ValueError("ADT or reference FDT exceeds its slot")
adt_pa=0xaa5d0000
(build/"kernel.macho.adt").write_bytes(adt)

source=core/"drivers/DarwinBoot/DarwinBootPkg/Driver"
driver=board/"Drivers/FuxiDarwin"
driver.mkdir(exist_ok=True)
for path in source.glob("*.h"):
    shutil.copyfile(path,driver/path.name)
entry=(source/"Entry.S").read_text()
entry=replace(entry,"ASM_FUNC(DarwinEnter)","ASM_FUNC(DarwinEnter)\n.Lfuxi_enter:")
entry=replace(entry,"  mrs x4, sctlr_el1","""  // The loaded DarwinBoot PE is outside the cleaned kernel window.
  // Publish its handoff instructions to PoC before turning off the caches.
  adr x7,.Lfuxi_enter
  adr x8,.Lfuxi_end
  sub x9,x6,#1
  bic x7,x7,x9
.Lfuxi_clean:
  dc cvac,x7
  add x7,x7,x6
  cmp x7,x8
  b.lo .Lfuxi_clean
  dsb sy
  mrs x4, sctlr_el1""")
entry=replace(entry,"  br x1","  br x1\n.Lfuxi_end:")
(driver/"Entry.S").write_text(entry)
template=Path(__file__).resolve().with_name("StagedVolume.c")
if not template.is_file():
    template=driver/"StagedVolume.c"
if template!=(driver/"StagedVolume.c").resolve():
    shutil.copyfile(template,driver/"StagedVolume.c")
(driver/"Layout.h").write_text(f"""#define KERNEL_PA {stage:#x}ULL
#define KERNEL_BYTES {len(kernel)}U
#define ADT_PA {adt_pa:#x}ULL
#define ADT_BYTES {len(adt)}U
#define BANK_PA {bank:#x}ULL
#define BANK_BYTES {bank_bytes:#x}ULL
#define WINDOW_PA {window:#x}ULL
#define WINDOW_BYTES {size:#x}ULL
#define MODE_PA 0xaa5ff000ULL
""")
if a.probe_verified_boot:
    # Limit the observation to the final 64 KiB of the known ramdisk address range.
    chosen = next(n for n in live.children if n.name == "chosen")
    rd_end = int.from_bytes(chosen.properties["linux,initrd-end"], "big")
    rd_start = int.from_bytes(chosen.properties["linux,initrd-start"], "big")
    limit = (rd_end + 4095) & -4096
    base = limit - 65536
    if not end <= rd_start <= base < rd_end <= limit <= 0xb8000000:
        raise ValueError("unqualified reference initrd tail")
    if not any(addr <= base and limit <= addr + n for addr, n in registers(ram)):
        raise ValueError("initrd tail outside RAM")
    for node in reserved.children:
        if any(n and addr < limit and base < addr + n for addr, n in registers(node)):
            raise ValueError(f"initrd tail overlaps {node.name}")
    with (driver/"Layout.h").open("a") as layout:
        layout.write(f"#define FUXI_PROBE_BASE {base:#x}ULL\n#define FUXI_PROBE_LIMIT {limit:#x}ULL\n")
src=(source/"DarwinBoot.c").read_text()
src=replace(src,"#include \"BootArgs.h\"",'''#include "Layout.h"
BOOLEAN FuxiBorrow(EFI_FILE_PROTOCOL *, UINTN, VOID **);
VOID FuxiRelease(VOID *);
#include "BootArgs.h"''')
src=replace(src,"  *Data = AllocatePool (*Size);","  if (FuxiBorrow (File, *Size, Data)) { Status = EFI_SUCCESS; goto Done; }\n  *Data = AllocatePool (*Size);")
src=src.replace("FreePool (Image)","FuxiRelease (Image)")
src=replace(src,"  PlaceImage (Address, &Kernel,",'''  if (Address != WINDOW_PA || WindowSize != WINDOW_BYTES || Allocated != WINDOW_BYTES) {
    Status = EFI_ACCESS_DENIED; goto Fail;
  }
  PlaceImage (Address, &Kernel,''')
src=replace(src,"  for (Attempt = 0; Attempt < 3; Attempt++) {\n    MapSize = Capacity;",'''  UINT32 Mode = *(volatile UINT32 *)(UINTN)MODE_PA;
  if (Mode != 2 && Mode != 3) {
    Print (L"FUXI: dry-run before ExitBootServices, mode %u\\n", Mode);
    Status = EFI_ABORTED; goto Fail;
  }
  for (Attempt = 0; Attempt < 3; Attempt++) {
    MapSize = Capacity;''')
src=replace(src,"    if (!EFI_ERROR (Status)) {\n      if (Excluded == NULL) {",'''    if (!EFI_ERROR (Status)) {
      // The resident reporter needs no boot service. This marker belongs to firmware.
      volatile UINT64 *Stamp = (VOID *)(UINTN)0xa8390860;
      Stamp[0] = 0x4658454253504153ULL;
      Stamp[1] = Address + Kernel.Entry - Kernel.Base;
      Stamp[2] = ArgsAddress;
      __asm__ volatile ("dc cvac,%0\\n dsb sy" :: "r"(Stamp) : "memory");
      if (Mode == 3) ((VOID (*)(UINTN))(*(volatile UINTN *)(UINTN)0xa83800a8))(0x45425350);
      if (Excluded == NULL) {''')
(driver/"DarwinBoot.c").write_text(src)
inf=(source/"DarwinBoot.inf").read_text().replace("UEFI_DRIVER","UEFI_APPLICATION").replace("UefiDriverEntryPoint","UefiApplicationEntryPoint").replace("ENTRY_POINT = DarwinBootEntry","ENTRY_POINT = StartFuxi").replace("BASE_NAME = DarwinBoot","BASE_NAME = FuxiDarwin").replace("1B64AF87-8415-4B57-9B16-680D70913B9F","7C04A583-9E3E-4F1C-AD65-E05268D0B4D1").replace("  DarwinBoot.c","  StagedVolume.c\n  DarwinBoot.c")
if a.probe_verified_boot:
    inf = replace(inf, "[Packages]", "[Packages]\n  QcomPkg/QcomPkg.dec")
    inf = replace(inf, "[Sources]", "[Sources]\n  FuxiBootStateProbe.c")
    inf = replace(inf, "[Protocols]", "[Protocols]\n  gEfiQcomVerifiedBootProtocolGuid ## SOMETIMES_CONSUMES")
    inf = replace(inf, "[LibraryClasses]", "[LibraryClasses]\n  FdtLib")
(driver/"FuxiDarwin.inf").write_text(inf)
oldlib=board/"Library/QualifiedHighMemoryMapLib"
lib=board/"Library/DarwinMemoryMapLib"
lib.mkdir(exist_ok=True)
for name in ("ApprovedFdt.h","Gate.h","MemoryMapLib.inf"):
    shutil.copyfile(oldlib/name,lib/name)
gate=(lib/"Gate.h").read_text()
hardware_matches=[]
def tree_path(node):
    if node.parent is None: return ""
    return tree_path(node.parent)+"/"+node.name
for compatible,keys in [("arm,gic-v3",("compatible","reg","redistributor-stride","#interrupt-cells")),
                         ("arm,armv8-timer",("compatible","interrupts","clock-frequency"))]:
    nodes=[n for n in live.walk() if compatible in n.strings("compatible")]
    if len(nodes)!=1: raise ValueError(compatible)
    node=nodes[0]
    if compatible=="arm,gic-v3" and registers(node)!=[(0x17100000,0x10000),(0x17180000,0x200000)]: raise ValueError("GIC ranges")
    if compatible=="arm,armv8-timer" and (node.cells("interrupts")[1::3]!=[13,14,11,12] or node.scalar("clock-frequency")!=19200000): raise ValueError("timer wiring")
    for key in keys:
        path=tree_path(node)
        hardware_matches.append(f'  if (!SameProp(FdtPathOffset(LIVE,"{path}"),FdtPathOffset(REF,"{path}"),"{key}")) return 11;')
    if any(physical(node.parent,addr,n)!=addr for addr,n in registers(node)): raise ValueError("nonidentity interrupt address")
    path=tree_path(node.parent)
    for key in ("ranges","#address-cells","#size-cells"):
        line=f'  if (!SameProp(FdtPathOffset(LIVE,"{path}"),FdtPathOffset(REF,"{path}"),"{key}")) return 12;'
        if line not in hardware_matches: hardware_matches.append(line)
(lib/"Gate.h").write_text(replace(gate,"  if (!SameArgs(Ch)) return 10;","  if (!SameArgs(Ch)) return 10;\n"+"\n".join(hardware_matches)))
src=replace((oldlib/"MemoryMapLib.c").read_text(),'  {"FDT-qualified high RAM"',f'  {{"ABL kernel", {stage:#x}, {len(kernel):#x}, AddMem, SYS_MEM, SYS_MEM_CAP, EfiLoaderData, WRITE_BACK_XN}},\n  {{"FDT-qualified high RAM"')
src=replace(src,'  {"ABL kernel"', '''  {"GIC distributor", 0x17100000, 0x10000, AddDev, MMAP_IO, UNCACHEABLE, MmIO, NS_DEVICE},
  {"GIC redistributors", 0x17180000, 0x200000, AddDev, MMAP_IO, UNCACHEABLE, MmIO, NS_DEVICE},
  {"ABL kernel"''')
src=replace(src,"if (RECORD[4]!=0) --*MemoryDescriptorCount;",'''if (RECORD[4]!=0) {
    // No MMIO access or high-memory publication on a mismatched ABL handoff.
    __asm__ volatile ("mov w0,#9\\n movk w0,#0x8400,lsl #16\\n smc #0" ::: "x0","x1","x2","x3","memory");
    CpuDeadLoop();
  }''')
if a.probe_verified_boot:
    # Private diagnostic mapping. Publish no allocatable memory for the ramdisk.
    marker = '  {"FDT-qualified high RAM"'
    src = replace(src, marker,
                  f'  {{"ABL initrd tail", {base:#x}, {limit-base:#x}, NoHob, MEM_RES, SYS_MEM_CAP, Reserv, WRITE_BACK_XN}},\n' + marker)
(lib/"MemoryMapLib.c").write_text(src)
component="fuxiPkg/Drivers/FuxiDarwin/FuxiDarwin.inf"
dsc=(board/"FuxiHighWindow.dsc").read_text().replace("fuxiHighWindow","fuxiDarwin").replace("FuxiHighWindow.fdf","FuxiDarwin.fdf").replace("QualifiedHighMemoryMapLib","DarwinMemoryMapLib")
dsc=replace(dsc,"  gQcomPkgTokenSpaceGuid.PcdBuildXblHobs|FALSE","  gArmTokenSpaceGuid.PcdArmArchTimerHypIntrNum|28\n  gQcomPkgTokenSpaceGuid.PcdBuildXblHobs|FALSE")
(board/"FuxiDarwin.dsc").write_text(replace(dsc,"[Components]","[Components]\n  "+component))
fdf=(board/"FuxiHighWindow.fdf").read_text()
for indent in ("    ","  "):
    old="\n"+indent+"INF fuxiPkg/Drivers/FuxiShell/FuxiShell.inf"
    fdf=replace(fdf,old,"\n"+indent+"INF ArmPkg/Drivers/ArmGicDxe/ArmGicDxe.inf\n"+indent+"INF ArmPkg/Drivers/TimerDxe/TimerDxe.inf"+old)
first=fdf.index("  FILE APPLICATION = 7C04A583")
last=fdf.index("  }",first)+3
(board/"FuxiDarwin.fdf").write_text(fdf[:first]+"  "+ "INF "+component+fdf[last:])
script=(board/"Tools/build-bringup.sh").read_text()
script=replace(script,'cd "$(dirname "$0")/../../../.."','cd "$WORKSPACE"')
script=replace(script,'$PWD/Silicon/Silicium"','$PWD/Silicon/Silicium:'+str(core/'package')+'"')
script=script.replace("fuxiPkg/fuxi.dsc","fuxiPkg/FuxiDarwin.dsc").replace("dest=Build/fuxiShell","dest=Build/fuxiDarwin")
import os
os.environ["WORKSPACE"]=str(root)
run("bash","-c",script,"fuxi-darwin","--shell",a.reporter.resolve())
base_image=(build/"fuxi.img").read_bytes()
meta=json.loads((build/"fuxi.json").read_text())
fd=base_image[8192:8192+meta["fd_bytes"]]
if sha(fd)!=meta["fd_sha256"]: raise ValueError("firmware hash")
fnv=0x811c9dc5
for b in fd: fnv=((fnv^b)*0x01000193)&0xffffffff
for mode,name in [(1,"preflight"),(2,"boot"),(3,"after-exit")]:
    if a.probe_verified_boot and name != "preflight":
        continue
    data=bytearray(base_image)
    data.extend(bytes(4096+end-head-len(data)))
    def put(addr,blob):
        off=4096+addr-head
        data[off:off+len(blob)]=blob
    put(0xaa500000,ref)
    put(adt_pa,adt)
    put(0xaa5ff000,struct.pack("<I",mode))
    put(stage,kernel)
    # Validate every immutable staged byte from the pinned reference FDT to the end of the kernel.
    crc=zlib.crc32(memoryview(data)[4096+0xaa500000-head:])
    shim=replace((board/"Tools/InPlace.S").read_text(),"  // Publish the FD bytes",f"""  .arch armv8-a+crc
  ldr w12,[x0,#4]
  rev w12,w12
  cmp w12,#0x100,lsl #12
  b.hi _Reject
  ldr x8,=0xaa400000
  mov x9,x0
  mov x10,x12
  mov w14,#-1
10: ldrb w11,[x9],#1
  strb w11,[x8],#1
  crc32b w14,w14,w11
  subs x10,x10,#1
  b.ne 10b
  mvn w14,w14
  ldr x13,=0xa8390800
  stp x0,x12,[x13]
  str x14,[x13,#16]
  ldr x8,=0xaa500000
  ldr x10,={end:#x}
  mov w14,#-1
11: ldr x11,[x8],#8
  crc32x w14,w14,x11
  cmp x8,x10
  b.lo 11b
  mvn w14,w14
  ldr w10,={crc:#x}
  cmp w14,w10
  b.ne _Reject
  ldr x14,=0x4655545245463031
  str x14,[x13,#24]
  mov x14,#-1
  str x14,[x13,#32]
  dc cvac,x13
  dsb sy
  // Publish the FD bytes""")
    (build/"DarwinShim.S").write_text(shim)
    run("clang-18","--target=aarch64-none-elf","-c",build/"DarwinShim.S","-DFD_BASE=0xa8001000","-DFD_SIZE=0x300000",f"-DIMAGE_BYTES={end-head}",f"-DFD_CHECKSUM={fnv}","-o",build/"shim.o")
    run("ld.lld-18","-Ttext=0","--entry=_Head","--build-id=none",build/"shim.o","-o",build/"shim.elf")
    run("llvm-objcopy-18","-j",".text","-O","binary",build/"shim.elf",build/"shim.bin")
    raw=(build/"shim.bin").read_bytes()
    if len(raw)!=4096 or struct.unpack_from("<3Q",raw,8)!=(0,end-head,10): raise ValueError("shim header")
    data[4096:8192]=raw
    struct.pack_into("<I",data,8,end-head)
    if sha(data[4096+stage-head:])!=sha(kernel): raise ValueError("staged kernel")
    (a.dest/(name+".img")).write_bytes(data)
    (a.dest/(name+".json")).write_text(json.dumps(dict(mode=name,boot_sha256=sha(data),fd_sha256=sha(fd),kernel_sha256=sha(kernel),adt_sha256=sha(adt),reference_sha256=sha(ref),reference_firmware=qualified_fdt[sha(ref)],window_start=hex(window),window_bytes=size),indent=2)+"\n")
