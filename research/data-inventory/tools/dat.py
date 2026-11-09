"""PlatinumGames DAT/DTT container reader (read-only). Also works on DAT bytes from a CPK.

Header (LE): 'DAT\\0', u32 count, u32 offsTable, u32 extTable, u32 nameTable, u32 sizeTable,
u32 hashMap, u32 0.  nameTable = u32 nameLen + count * nameLen (NUL padded).

    python -I dat.py list <file.dat|dtt> [...]
    python -I dat.py extract <file> <outdir> [pattern ...]
"""
import fnmatch
import os
import struct
import sys


def parse_dat(b):
    if b[:4] != b"DAT\0":
        raise ValueError("not a DAT (magic %r)" % b[:4])
    n, o_off, o_ext, o_name, o_size, o_hash, _ = struct.unpack_from("<7I", b, 4)
    offs = struct.unpack_from("<%dI" % n, b, o_off) if n else ()
    sizes = struct.unpack_from("<%dI" % n, b, o_size) if n else ()
    (nlen,) = struct.unpack_from("<I", b, o_name) if n else (0,)
    out = []
    for i in range(n):
        raw = b[o_name + 4 + i * nlen:o_name + 4 + (i + 1) * nlen]
        name = raw.split(b"\0", 1)[0].decode("ascii", "replace")
        out.append((name, offs[i], sizes[i]))
    return out


def iter_files(b):
    for name, off, size in parse_dat(b):
        yield name, b[off:off + size]


def main(argv):
    sys.stdout.reconfigure(encoding="utf-8")
    cmd = argv[1]
    if cmd == "list":
        for p in argv[2:]:
            b = open(p, "rb").read()
            for name, off, size in parse_dat(b):
                magic = b[off:off + 4]
                print("%s\t%s\t%d\t%s" % (os.path.basename(p), name, size, magic.hex()))
    elif cmd == "extract":
        p, out = argv[2], argv[3]
        pats = [x.lower() for x in argv[4:]] or ["*"]
        b = open(p, "rb").read()
        os.makedirs(out, exist_ok=True)
        for name, data in iter_files(b):
            if any(fnmatch.fnmatch(name.lower(), x) for x in pats):
                safe = os.path.basename(name)
                with open(os.path.join(out, safe), "wb") as f:
                    f.write(data)
                print("extracted", safe, len(data))


if __name__ == "__main__":
    main(sys.argv)
