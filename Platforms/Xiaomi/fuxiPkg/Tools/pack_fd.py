#!/usr/bin/env python3
"""Package a fuxi-built FV as a guarded, in-place Android v4 Image."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import tempfile
import tomllib
import uuid
import re

PAGE = 4096
USB_OFFSET = 0x304000
R2 = "d29d27f441af360cbf3e0e3ac0f208fc0fcb0f99fe3bdebf8341d3ea0efdcf58"
USB_ID = "eed800adbd23b8f84a404de11624a3838f3bc74045c9e859d4e259821db259fa"
GUID = uuid.UUID("9affb503-e643-4141-8b90-17e8588b1d35").bytes_le

def sha(b):
    return hashlib.sha256(b).hexdigest()

def entry_offset(fd):
    if fd[40:44]!=b"_FVH" or struct.unpack_from("<Q",fd,32)[0]!=len(fd):
        raise ValueError("bad firmware volume or FV length")
    branch=struct.unpack_from("<I",fd)[0]
    if branch>>26!=0x05:
        raise ValueError("expected AArch64 FV reset branch")
    entry=(branch & 0x3ffffff)*4
    file=fd.index(GUID)
    if fd[file+18]!=3:
        raise ValueError("expected SEC core FFS")
    end=file+int.from_bytes(fd[file+20:file+23],"little")
    pos=file+24
    while pos+4<=end:
        n=int.from_bytes(fd[pos:pos+3],"little")
        if n<4 or pos+n>end:
            raise ValueError("invalid SEC section length")
        if fd[pos+3]==0x12:
            te=pos+4
            magic,arch,_,_,stripped,rva=struct.unpack_from("<HHBBHI",fd,te)
            if (magic,arch)!=(0x5a56,0xaa64) or entry!=te+40-stripped+rva or not te<=entry<pos+n:
                raise ValueError("reset branch does not target actual SEC TE entry")
            return entry
        pos=(pos+n+3)&~3
    raise ValueError("no SEC executable")

def symbol_rva(link_map, name):
    values = set(re.findall(r"^([0-9a-fA-F]+)\s+[0-9a-fA-F]+\s+\d+\s+" + re.escape(name) + r"$", link_map, re.M))
    if len(values) != 1:
        raise ValueError(f"missing or ambiguous SEC symbol: {name}")
    return int(values.pop(), 16)

def pack(fd_path, output, usb_path, c_entry_map=None, sec_main_map=None, platform_return_map=None, platform_call_control=False, hob_seconds=None, shell_r2=None):
    here=Path(__file__).resolve().parent
    cfg=tomllib.loads((here.parents[3]/"Resources/Configs/fuxi.toml").read_text())
    base=cfg["uefi_fd"]["base"]
    fd=fd_path.read_bytes()
    if len(fd)!=cfg["uefi_fd"]["size"] or (base,len(fd))!=(0xa8001000,0x300000):
        raise ValueError("unexpected fuxi FD base or length")
    entry=entry_offset(fd)
    # Locate the in-SEC PC report instruction after SPSel/ISB, with optional BTI.
    mark=struct.pack("<4I",0x10000001,0xd2880010,0xf2b50610,0xd61f0200)
    witness=fd.find(mark,entry,entry+40)
    usb_offset = USB_OFFSET
    stack_base, stack_size = 0xa8304000, 0x40000
    c_mark = struct.pack("<5I", 0x910003e1, 0xaa1403e0, 0xd2900010, 0xf2b50690, 0xd61f0200)
    if bool(c_entry_map) != (c_mark in fd):
        raise ValueError("C checkpoint and packaging mode disagree")
    if c_entry_map:
        if not usb_path or witness >= 0:
            raise ValueError("unexpected early checkpoint or missing USB reporter")
        link_map = c_entry_map.read_text()
        witness = entry + symbol_rva(link_map, "SecEntry") - symbol_rva(link_map, "_ModuleEntryPoint")
        if fd[witness:witness+len(c_mark)] != c_mark:
            raise ValueError("SecEntry does not start with the expected SP capture")
        usb_offset = 0x348000
        if not base + len(fd) <= stack_base < stack_base + stack_size <= base - PAGE + usb_offset:
            raise ValueError("diagnostic stack outside Image padding")
    main_tail = struct.pack("<3I", 0xd2980010, 0xf2b50690, 0xd61f0200)
    if bool(sec_main_map) != (main_tail in fd):
        raise ValueError("SecMain checkpoint and packaging mode disagree")
    if sec_main_map:
        if not usb_path or witness >= 0:
            raise ValueError("SecMain requires a dedicated USB checkpoint")
        symbols = sec_main_map.read_text()
        offset = entry - symbol_rva(symbols, "_ModuleEntryPoint")
        witness = offset + symbol_rva(symbols, "SecMain")
        c_entry = offset + symbol_rva(symbols, "SecEntry")
        if (fd[witness:witness+8] != struct.pack("<2I", 0x10000002, 0x910003e1)
                or fd[witness+32:witness+44] != main_tail or witness == c_entry):
            raise ValueError("SecMain symbol and entry instructions disagree")
        usb_offset = 0x34c000
        if not base + len(fd) <= stack_base < stack_base + stack_size <= base - PAGE + usb_offset:
            raise ValueError("SecMain diagnostic stack outside Image padding")
    return_tail = struct.pack("<3I", 0xd2800010, 0xf2b506b0, 0xd61f0200)
    if bool(platform_return_map) != (return_tail in fd):
        raise ValueError("platform-return checkpoint and packaging mode disagree")
    if platform_return_map:
        if not usb_path or witness >= 0:
            raise ValueError("expected only the platform-return checkpoint")
        link = platform_return_map.read_text()
        origin = entry - symbol_rva(link, "_ModuleEntryPoint")
        main = origin + symbol_rva(link, "SecMain")
        platform = origin + symbol_rva(link, "PlatformInitialize")
        c_entry = origin + symbol_rva(link, "SecEntry")
        witness = fd.index(return_tail, main, main+128) - 32
        delta = platform - (witness-4)
        expected_bl = 0x94000000 | ((delta//4) & 0x03ffffff)
        if (not main < witness or delta % 4 or not -(1<<27)<=delta<(1<<27) or
                fd[witness-4:witness+8] != struct.pack("<3I", expected_bl, 0x10000002, 0x910003e1)):
            raise ValueError("PC capture must immediately follow BL PlatformInitialize")
        usb_offset = 0x350000
        if not base+len(fd) <= stack_base < stack_base+stack_size <= base-PAGE+usb_offset:
            raise ValueError("platform-return stack outside Image padding")
    if (witness>=0)!=bool(usb_path):
        raise ValueError("SEC checkpoint and USB packaging mode disagree")
    tail=b""
    if usb_path:
        r2=usb_path.read_bytes()
        if sha(r2)!=R2:
            raise ValueError("r2 USB input differs from the hardware-tested image")
        tail=bytes(usb_offset-PAGE-len(fd))+r2[0x5000:0x5000+86016]
    if platform_call_control:
        if not platform_return_map:
            raise ValueError("the before-call control requires a verified platform-return FD")
        # Change only the verified BL and its following ADR. Capture the BL
        # site's own PC and use the same reporter with the same stack.
        fd = fd[:witness-4]+struct.pack("<2I",0x10000002,0xd503201f)+fd[witness+4:]
    if hob_seconds is not None:
        if hob_seconds not in (3,15) or usb_path or platform_call_control:
            raise ValueError("invalid HOB probe options")
        link_path = fd_path.parents[1]/"AARCH64/SiliciumPkg/Sec/Sec/OUTPUT/Sec.dll.map"
        link = link_path.read_text()
        origin = base + entry - symbol_rva(link, "_ModuleEntryPoint")
        symbols = {name: origin+symbol_rva(link,name) for name in
                   ("HobConstructor","FuxiCheckInitialHobs","FuxiHobReset")}
        head = base-PAGE
        heap_base, heap_size = 0xa8350000, 0x10000
        heap_top = heap_base+heap_size
        if not base+len(fd)<=stack_base<stack_base+stack_size<=heap_base-16:
            raise ValueError("image-backed heap overlaps the stack or FD")
        data = bytearray(heap_top+PAGE-(base+len(fd)))
        start = heap_base-(base+len(fd))
        struct.pack_into("<Q",data,start-16,hob_seconds)
        data[start-8:start+heap_size+8] = bytes([0xa5])*(heap_size+16)
        tail = bytes(data)
    if shell_r2 is not None:
        if usb_path or hob_seconds or sha(shell_r2.read_bytes())!=R2:
            raise ValueError("unexpected shell transport input")
        # Reuse the fixed, bounded USB IN transport. The data starts with a
        # small FDT header; only the shell capture sits in its trailing padding.
        tree = struct.pack(">10I",0xd00dfeed,0x11000,56,96,40,17,16,0,6,40)
        tree += bytes(16)+struct.pack(">5I",1,0,3,5,0)+b"fuxi\0\0\0\0"+struct.pack(">2I",2,9)
        tree = tree.ljust(96,b"\0")+b"model\0"
        head = base-PAGE
        start = base + len(fd)
        data = bytearray(0xaa400000-start)
        reporter = shell_r2.read_bytes()[0x5000:0x5000+86016]
        pos = 0xa8348000-start
        data[pos:pos+len(reporter)] = reporter
        pos = 0xa8380000-start
        data[pos:pos+len(tree)] = tree
        data[pos+128:pos+160] = hashlib.sha256(fd).digest()
        tail = bytes(data)
    image_bytes=PAGE+len(fd)+len(tail)
    checksum=0x811c9dc5
    for b in fd:
        checksum=((checksum^b)*0x01000193)&0xffffffff
    with tempfile.TemporaryDirectory() as tmp:
        def run(*cmd):
            subprocess.run(cmd,cwd=tmp,check=True)
        run("clang","--target=aarch64-none-elf","-c",str(here/"InPlace.S"),
            f"-DFD_BASE={base}",f"-DFD_SIZE={len(fd)}",f"-DIMAGE_BYTES={image_bytes}",
            f"-DFD_CHECKSUM={checksum}","-o","shim.o")
        run("ld.lld","-Ttext=0","--entry=_Head","--build-id=none","shim.o","-o","shim.elf")
        run("llvm-objcopy","-j",".text","-O","binary","shim.elf","shim.bin")
        shim=(Path(tmp)/"shim.bin").read_bytes()
    if len(shim)!=PAGE or struct.unpack_from("<3Q",shim,8)!=(0,image_bytes,10):
        raise ValueError("invalid BootShim layout")
    h=bytearray(PAGE)
    h[:8]=b"ANDROID!"
    struct.pack_into("<4I",h,8,image_bytes,0,0,1584)
    struct.pack_into("<I",h,40,4)
    boot=bytes(h)+shim+fd+tail
    meta=dict(image_file=output.name,boot_sha256=sha(boot),fd_sha256=sha(fd),
              image_bytes=image_bytes,fd_base=base,fd_bytes=len(fd),sec_entry=base+entry)
    if usb_path:
        meta.update(role="fuxi-sec-entry",build_id=USB_ID,usb_offset=USB_OFFSET,usb_bytes=86016,
                    expected_head=base-PAGE,payload_offset=PAGE+witness,sec_witness_pc=base+witness)
    if c_entry_map:
        meta.update(role="fuxi-sec-c-entry", usb_offset=usb_offset,
                    c_entry=base+witness, stack_base=stack_base, stack_bytes=stack_size)
        del meta["payload_offset"], meta["sec_witness_pc"]
    if sec_main_map:
        meta.update(role="fuxi-sec-main", usb_offset=usb_offset, c_entry=base+c_entry,
                    sec_main=base+witness, stack_base=stack_base, stack_bytes=stack_size)
        del meta["payload_offset"], meta["sec_witness_pc"]
    if platform_return_map:
        meta.update(role="fuxi-platform-return", usb_offset=usb_offset, c_entry=base+c_entry,
                    sec_main=base+main, platform_init=base+platform, return_pc=base+witness,
                    stack_base=stack_base, stack_bytes=stack_size)
        del meta["payload_offset"], meta["sec_witness_pc"]
    if platform_call_control:
        meta.update(role="fuxi-platform-call-control", control_pc=meta["return_pc"]-4)
        output.with_suffix(".fd").write_bytes(fd)
    if hob_seconds is not None:
        meta.update(role="fuxi-hob", delay=hob_seconds, heap_base=heap_base,
                    heap_size=heap_size, stack_base=stack_base, stack_bytes=stack_size,
                    symbols=symbols, expected_head=head)
    if shell_r2 is not None:
        meta.update(role="fuxi-shell", reporter=0xa8348000, transport_id=USB_ID,
                    capture=0xa8380000, heap_base=0xa8400000, heap_size=0x02000000)
    output.write_bytes(boot)
    output.with_suffix(".json").write_text(json.dumps(meta,indent=2)+"\n")
    print(json.dumps(meta,indent=2))

if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("fd",type=Path)
    p.add_argument("output",type=Path)
    p.add_argument("--usb-r2",type=Path)
    p.add_argument("--c-entry-map",type=Path)
    p.add_argument("--sec-main-map",type=Path)
    p.add_argument("--platform-return-map",type=Path)
    p.add_argument("--platform-call-control",action="store_true")
    p.add_argument("--hob-seconds",type=int,choices=(3,15))
    p.add_argument("--shell-r2",type=Path)
    a=p.parse_args()
    pack(a.fd,a.output,a.usb_r2,a.c_entry_map,a.sec_main_map,a.platform_return_map,a.platform_call_control,a.hob_seconds,a.shell_r2)
