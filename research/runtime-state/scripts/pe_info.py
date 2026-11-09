"""Read-only PE header / section / import / entropy dump for a Windows x64 image.

Usage: python -I pe_info.py <path-to-exe>
Opens the file read-only; never writes anything next to it.
"""
import hashlib
import math
import struct
import sys


def entropy(b: bytes) -> float:
    if not b:
        return 0.0
    counts = [0] * 256
    for x in b:
        counts[x] += 1
    n = len(b)
    return -sum(c / n * math.log2(c / n) for c in counts if c)


def main(path):
    with open(path, "rb") as f:
        data = f.read()
    print(f"file: {path}")
    print(f"size: {len(data)} bytes")
    print(f"sha256: {hashlib.sha256(data).hexdigest()}")
    e_lfanew = struct.unpack_from("<I", data, 0x3C)[0]
    assert data[e_lfanew:e_lfanew + 4] == b"PE\0\0"
    machine, nsec, timestamp, _, _, opt_size, chars = struct.unpack_from("<HHIIIHH", data, e_lfanew + 4)
    opt = e_lfanew + 24
    magic = struct.unpack_from("<H", data, opt)[0]
    print(f"machine=0x{machine:x} sections={nsec} timestamp=0x{timestamp:08x} chars=0x{chars:x} magic=0x{magic:x}")
    (entry,) = struct.unpack_from("<I", data, opt + 16)
    (imagebase,) = struct.unpack_from("<Q", data, opt + 24)
    (sect_align, file_align) = struct.unpack_from("<II", data, opt + 32)
    (size_of_image, size_of_headers, checksum) = struct.unpack_from("<III", data, opt + 56)
    (subsys, dllchars) = struct.unpack_from("<HH", data, opt + 68)
    print(f"entry RVA=0x{entry:x} imagebase=0x{imagebase:x} SizeOfImage=0x{size_of_image:x} ({size_of_image}) "
          f"checksum=0x{checksum:x} subsystem={subsys} dllchars=0x{dllchars:x}")
    ndirs = struct.unpack_from("<I", data, opt + 108)[0]
    dirs = [struct.unpack_from("<II", data, opt + 112 + 8 * i) for i in range(ndirs)]
    names = ["export", "import", "resource", "exception", "security", "basereloc", "debug", "arch",
             "globalptr", "tls", "loadconfig", "boundimport", "iat", "delayimport", "clr", "reserved"]
    for i, (rva, sz) in enumerate(dirs):
        if sz:
            print(f"  dir {names[i]:<12} rva=0x{rva:x} size=0x{sz:x}")
    sec_off = opt + opt_size
    secs = []
    print("sections:")
    for i in range(nsec):
        name, vsize, va, rawsize, rawptr = struct.unpack_from("<8sIIII", data, sec_off + 40 * i)
        (schars,) = struct.unpack_from("<I", data, sec_off + 40 * i + 36)
        name = name.rstrip(b"\0").decode(errors="replace")
        ent = entropy(data[rawptr:rawptr + rawsize])
        secs.append((name, va, vsize, rawptr, rawsize, schars))
        print(f"  {name:<8} VA=0x{va:08x} VSize=0x{vsize:08x} Raw=0x{rawptr:08x} RawSize=0x{rawsize:08x} "
              f"chars=0x{schars:08x} entropy={ent:.3f}")

    def rva2off(rva):
        for (_, va, vs, rp, rs, _) in secs:
            if va <= rva < va + max(vs, rs):
                return rva - va + rp
        return None

    # imports
    irva, isz = dirs[1]
    off = rva2off(irva)
    print("imports:")
    while off is not None:
        oft, ts, fwd, name_rva, ft = struct.unpack_from("<IIIII", data, off)
        if not name_rva:
            break
        no = rva2off(name_rva)
        dll = data[no:data.index(b"\0", no)].decode()
        funcs = []
        t = rva2off(oft or ft)
        while t is not None:
            (thunk,) = struct.unpack_from("<Q", data, t)
            if not thunk:
                break
            if thunk & (1 << 63):
                funcs.append(f"#{thunk & 0xffff}")
            else:
                h = rva2off(thunk & 0x7fffffff)
                funcs.append(data[h + 2:data.index(b"\0", h + 2)].decode())
            t += 8
        print(f"  {dll}: {len(funcs)} -> {', '.join(funcs[:400])}")
        off += 20
    # debug dir (PDB path)
    drva, dsz = dirs[6]
    if dsz:
        o = rva2off(drva)
        for k in range(dsz // 28):
            (_, _, _, _, typ, sz, rva, ptr) = struct.unpack_from("<IIHHIIII", data, o + 28 * k)
            if typ == 2 and data[ptr:ptr + 4] == b"RSDS":
                pdb = data[ptr + 24:data.index(b"\0", ptr + 24)].decode(errors="replace")
                print(f"debug CodeView PDB: {pdb}")
            else:
                print(f"debug entry type={typ} size={sz}")
    # TLS callbacks
    trva, tsz = dirs[9]
    if tsz:
        print(f"TLS directory present at rva=0x{trva:x}")


if __name__ == "__main__":
    main(sys.argv[1])
