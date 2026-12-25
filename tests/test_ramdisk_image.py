#!/usr/bin/env python3
"""Independent FAT32 walk: test both FATs, chains, LFNs, manifest and ELFs."""
import hashlib
import mmap
from pathlib import Path
import struct
import sys

root = Path(__file__).resolve().parents[1]
path = Path(sys.argv[1]) if len(sys.argv)>1 else root/"iso/boot/ramdisk.img"
with path.open("rb") as f, mmap.mmap(f.fileno(),0,access=mmap.ACCESS_READ) as disk:
    u16 = lambda b,o: struct.unpack_from("<H", b, o)[0]
    u32 = lambda b,o: struct.unpack_from("<I", b, o)[0]
    assert disk[510:512] == b"\x55\xaa"
    assert disk[71:90] == b"RTOS RAM   FAT32   "
    assert u16(disk,11) == 512 and u32(disk,32)*512 == len(disk)
    spc, reserved, fatsz = disk[13], u16(disk,14), u32(disk,36)
    cb = spc*512
    data_start = (reserved+2*fatsz)*512
    assert disk[reserved*512:(reserved+fatsz)*512] == disk[(reserved+fatsz)*512:data_start]
    assert disk[:512] == disk[6*512:7*512]
    assert disk[512:1024] == disk[7*512:8*512]
    total = (len(disk)-data_start)//cb
    assert total >= 65525
    used = set()
    def read_chain(c):
        out = bytearray()
        while c < 0xffffff8:
            assert 2 <= c < total+2 and c not in used, f"Invalid/shared cluster {c}"
            used.add(c)
            offset = data_start+(c-2)*cb
            out.extend(disk[offset:offset+cb])
            c = u32(disk,reserved*512+c*4) & 0xfffffff
        return bytes(out)
    files = {}
    max_entries = 0
    def walk(c,base,parent):
        global max_entries
        records=read_chain(c)
        lfn={}
        ck=None
        count=0
        entries=set()
        for i in range(0,len(records),32):
            entry=records[i:i+32]
            if entry[0]==0: break
            if entry[0]==0xe5: continue
            if entry[11]==0x0f:
                n=entry[0]&31
                if entry[0]&64:
                    lfn={}; ck=entry[13]
                    assert n>0
                assert ck==entry[13] and n not in lfn
                lfn[n]=b"".join(entry[j:j+2] for j in (1,3,5,7,9,14,16,18,20,22,24,28,30))
                continue
            assert entry[:11] not in entries, "Duplicate FAT alias"
            entries.add(entry[:11])
            if entry[11]&8: continue
            alias=entry[:8].decode().rstrip().lower()
            ext=entry[8:11].decode().rstrip().lower()
            if ext: alias+="."+ext
            if lfn:
                check=0
                for b in entry[:11]:
                    check=((check>>1)+((check&1)<<7)+b)&255
                assert ck==check and sorted(lfn)==list(range(1,len(lfn)+1))
                name=b"".join(lfn[n] for n in sorted(lfn)).decode("utf-16le").split("\0")[0].rstrip("\uffff")
            else: name=alias
            lfn={}
            first=(u16(entry,20)<<16)|u16(entry,26)
            if name==".":
                assert first==c
                continue
            if name=="..":
                assert first==(0 if parent==2 else parent)
                continue
            count+=1
            full=base+"/"+name
            if entry[11]&16:
                walk(first,full,c)
            else:
                size=u32(entry,28)
                payload=read_chain(first)[:size] if size else b""
                assert len(payload)==size and full not in files
                files[full]=payload
        max_entries=max(max_entries,count)
    walk(u32(disk,44),"",0)
    expected={}
    for line in files["/manifest.txt"].decode().splitlines()[1:]:
        digest,length,name=line.split(" ",2)
        data=files[name]
        assert len(data)==int(length) and hashlib.sha256(data).hexdigest()==digest, name
        expected[name]=1
    assert set(files)==set(expected)|{"/manifest.txt"}
    for name in ("/src/kernel.cpp","/src/kernel_parts/06a_ramdisk.h","/src/mkramdisk.py",
                 "/src/Makefile","/src/wifi/native/station.c","/src/tls/tls_client.c","/web.c",
                 "/src/games/Dice.c","/src/archives/lynx2.9.2/CHANGES"):
        local=root/name[5:] if name.startswith("/src/") else root/name[1:]
        assert name in files, name
        if local.is_file(): assert files[name]==local.read_bytes(), name
    elfs=[name for name,data in files.items() if not name.startswith("/src/") and data.startswith(b"\x7fELF")]
    assert len(elfs)==24 and "/web" in elfs and "/games/ufo" in elfs
    for name in elfs:
        elf=files[name]
        assert elf[4:6]==b"\x01\x01" and u16(elf,16)==2 and u16(elf,18)==3
        assert 0x08001000 <= u32(elf,24) < 0x08100000
    assert u32(disk,512+488)==total-len(used)
    allocated={c for c in range(2,total+2) if u32(disk,reserved*512+c*4)}
    assert allocated==used
    assert max_entries<=512, f"Explorer cannot show all {max_entries} entries"
    print(f"PASS: {len(files)} files verified byte-for-byte against manifest; "
          f"{len(elfs)} i386 ELFs; {len(used)} allocated clusters; "
          f"largest directory {max_entries} entries; matching FAT copies and valid LFN chains.")
