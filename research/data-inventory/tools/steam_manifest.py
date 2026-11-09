"""List files in a Steam depotcache *.manifest (read-only).

Format: u32 magic 0x71F617D0, u32 len, protobuf ContentManifestPayload
(repeated FileMapping{1:filename,2:size,3:flags,4:sha_filename,5:sha_content,6:chunks}),
then metadata/signature sections we ignore.

usage: python -I steam_manifest.py <file.manifest> [--filter substr]
"""
import struct
import sys


def varint(b, i):
    r = s = 0
    while True:
        c = b[i]
        i += 1
        r |= (c & 0x7F) << s
        s += 7
        if not c & 0x80:
            return r, i


def fields(b):
    i = 0
    n = len(b)
    while i < n:
        key, i = varint(b, i)
        fn, wt = key >> 3, key & 7
        if wt == 0:
            v, i = varint(b, i)
        elif wt == 2:
            ln, i = varint(b, i)
            v = b[i:i + ln]
            i += ln
        elif wt == 1:
            v = b[i:i + 8]
            i += 8
        elif wt == 5:
            v = b[i:i + 4]
            i += 4
        else:
            raise ValueError("wire type %d" % wt)
        yield fn, v


def read_manifest(path):
    b = open(path, "rb").read()
    magic, ln = struct.unpack_from("<II", b, 0)
    if magic != 0x71F617D0:
        raise ValueError("not a decoded depot manifest (magic %08x)" % magic)
    payload = b[8:8 + ln]
    out = []
    for fn, v in fields(payload):
        if fn != 1:
            continue
        rec = {"name": None, "size": 0, "flags": 0, "sha": None}
        for f2, v2 in fields(v):
            if f2 == 1:
                rec["name"] = v2.decode("utf-8", "replace")
            elif f2 == 2:
                rec["size"] = v2
            elif f2 == 3:
                rec["flags"] = v2
            elif f2 == 5:
                rec["sha"] = bytes(v2).hex()
        out.append(rec)
    return out


if __name__ == "__main__":
    flt = None
    if "--filter" in sys.argv:
        flt = sys.argv[sys.argv.index("--filter") + 1].lower()
    for r in read_manifest(sys.argv[1]):
        if flt and flt not in r["name"].lower():
            continue
        print("%12d\t%s\t%s\t%s" % (r["size"], r["flags"], r["sha"], r["name"]))
