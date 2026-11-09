"""Read-only: pull selected .dat entries out of the game's CPKs (CRILAYLA-decompressing if needed), list the
files inside each DAT container and grep ASCII strings for ambience-related Wwise event / bank names.
Usage: python -I dat_scan.py <cpk_toc.tsv> <game data dir> <out dir> <regex> name1.dat name2.dat ...
"""
import os
import re
import struct
import sys


def crilayla(src):
    usize, hoff = struct.unpack_from("<II", src, 8)
    out = bytearray(usize + 0x100)
    out[0:0x100] = src[hoff + 0x10:hoff + 0x110]
    state = {"pos": len(src) - 0x100 - 1, "pool": 0, "left": 0}

    def bits(n):
        v = 0
        got = 0
        while got < n:
            if state["left"] == 0:
                state["pool"] = src[state["pos"]]
                state["left"] = 8
                state["pos"] -= 1
            take = min(state["left"], n - got)
            v = (v << take) | ((state["pool"] >> (state["left"] - take)) & ((1 << take) - 1))
            state["left"] -= take
            got += take
        return v

    out_end = 0x100 + usize - 1
    done = 0
    vle = (2, 3, 5, 8)
    while done < usize:
        if bits(1):
            ref = out_end - done + bits(13) + 3
            length = 3
            for lv in vle:
                x = bits(lv)
                length += x
                if x != (1 << lv) - 1:
                    break
            else:
                while True:
                    x = bits(8)
                    length += x
                    if x != 255:
                        break
            for _ in range(length):
                out[out_end - done] = out[ref]
                ref -= 1
                done += 1
        else:
            out[out_end - done] = bits(8)
            done += 1
    return bytes(out)


def dat_entries(b):
    if b[:4] != b"DAT\0":
        return []
    n, offs, exts, names, sizes = struct.unpack_from("<IIIII", b, 4)
    nlen = struct.unpack_from("<I", b, names)[0]
    res = []
    for i in range(n):
        nm = b[names + 4 + i * nlen:names + 4 + (i + 1) * nlen].split(b"\0")[0].decode("latin-1")
        o = struct.unpack_from("<I", b, offs + 4 * i)[0]
        s = struct.unpack_from("<I", b, sizes + 4 * i)[0]
        res.append((nm, o, s))
    return res


def main():
    toc, gdir, outdir, rx = sys.argv[1:5]
    wanted = set(sys.argv[5:])
    pat = re.compile(rx.encode(), re.I)
    os.makedirs(outdir, exist_ok=True)
    for line in open(toc, encoding="utf-8"):
        cpk, d, name, size, ext, off = line.rstrip("\n").split("\t")
        if name not in wanted:
            continue
        size, ext, off = int(size), int(ext), int(off)
        with open(os.path.join(gdir, cpk), "rb") as f:
            f.seek(off)
            blob = f.read(size)
        if blob[:8] == b"CRILAYLA":
            blob = crilayla(blob)
        open(os.path.join(outdir, name), "wb").write(blob)
        ents = dat_entries(blob)
        print("== %s/%s (%d bytes) %d entries" % (d, name, len(blob), len(ents)))
        for nm, o, s in ents:
            sub = blob[o:o + s]
            tag = sub[:4]
            hits = sorted(set(m.group().decode() for m in re.finditer(rb"[\x20-\x7e]{4,}", sub) if pat.search(m.group())))
            if nm.endswith((".bnk", ".sar", ".bxm", ".sdx")) or hits:
                print("   %-28s %8d %s %s" % (nm, s, tag, ("| " + ", ".join(hits[:40])) if hits else ""))


if __name__ == "__main__":
    main()
