"""Read-only: find RIP-relative references (lea/mov) in .text that point at given strings.
Usage: python -I xref_scan.py <exe> <string> [<string> ...]
Prints RVA of each referencing instruction plus a hex window around it.
"""
import struct
import sys


def load(path):
    d = open(path, "rb").read()
    pe = struct.unpack_from("<I", d, 0x3C)[0]
    nsec = struct.unpack_from("<H", d, pe + 6)[0]
    optsz = struct.unpack_from("<H", d, pe + 20)[0]
    opt = pe + 24
    imagebase = struct.unpack_from("<Q", d, opt + 24)[0]
    secs = []
    for i in range(nsec):
        name, vsz, va, rsz, raw = struct.unpack_from("<8sIIII", d, opt + optsz + i * 40)
        secs.append((name.rstrip(b"\0").decode(), va, vsz, raw, rsz))
    return d, imagebase, secs


def off_to_rva(secs, off):
    for n, va, vsz, raw, rsz in secs:
        if raw <= off < raw + rsz:
            return off - raw + va
    return None


def main():
    d, base, secs = load(sys.argv[1])
    text = [s for s in secs if s[0] == ".text"][0]
    _, tva, tvsz, traw, trsz = text
    targets = {}
    for s in sys.argv[2:]:
        needle = s.encode() + b"\0"
        i = d.find(needle)
        while i != -1:
            if d[i - 1:i] == b"\0":
                targets[off_to_rva(secs, i)] = s
            i = d.find(needle, i + 1)
    print("targets:", {hex(k): v for k, v in targets.items()})
    import numpy as np
    buf = np.frombuffer(d, dtype=np.uint8, count=trsz, offset=traw)
    # candidates: any 4-byte disp at position p such that rva(p)+4+disp == target (lea/mov [rip+disp])
    disp = np.frombuffer(d[traw:traw + trsz - 3], dtype=np.uint8)
    n = trsz - 4
    b0 = buf[0:n].astype(np.int64)
    b1 = buf[1:n + 1].astype(np.int64)
    b2 = buf[2:n + 2].astype(np.int64)
    b3 = buf[3:n + 3].astype(np.int64)
    val = b0 | (b1 << 8) | (b2 << 16) | (b3 << 24)
    val = np.where(val >= 2**31, val - 2**32, val)
    rva_next = np.arange(n, dtype=np.int64) + tva + 4
    tgt = rva_next + val
    for t, name in targets.items():
        hits = np.nonzero(tgt == t)[0]
        for h in hits:
            # require a modrm with mod=00 rm=101 just before the disp
            modrm = buf[h - 1]
            if (modrm & 0xC7) != 0x05:
                continue
            ins_rva = tva + h - 3
            lo = max(0, h - 40)
            print("%-20s ref at RVA 0x%x (VA 0x%x) op=%s" % (name, ins_rva, base + ins_rva, bytes(buf[h - 3:h - 1]).hex()))
            print("    ", bytes(buf[lo:h + 60]).hex())


if __name__ == "__main__":
    main()
