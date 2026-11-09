"""Summarise PlatinumGames EFF/EST/SST effect scripts (read-only). Layout per NierDocs NierA_EST.bt.

For each record: present section types, TEX texture_file_id (-> effect/texture/<id>.wtp, 3 digits) and
in-file texture index, mesh id, FWK particle_count, MOVE spawn area / speed / rgba / scale.
usage: python -I est_info.py <file.est|sst> [...]
"""
import struct
import sys


def parse_est(b):
    if b[:4] != b"EFF\0":
        raise ValueError("not EFF")
    n, rec_off, typ_off, typ_end, typ_size, typ_num = struct.unpack_from("<6I", b, 4)
    offs = struct.unpack_from("<%dI" % n, b, rec_off) if n else ()
    recs = []
    for i in range(n):
        secs = {}
        base_t = typ_off + i * typ_num * 16
        for j in range(typ_num):
            u_a, tid, size, off = struct.unpack_from("<I4sII", b, base_t + j * 16)
            if size:
                secs[tid.decode("ascii", "replace").strip()] = b[offs[i] + off:offs[i] + off + size]
        recs.append(secs)
    return recs


def summarise(rec):
    out = {"types": ",".join(sorted(rec))}
    t = rec.get("TEX")
    if t and len(t) >= 48:
        out["tex_file"] = struct.unpack_from("<h", t, 4)[0]
        out["tex_idx"] = t[30]
        out["mesh"] = "%04x" % struct.unpack_from("<H", t, 44)[0]
        out["brightness"] = round(struct.unpack_from("<f", t, 0x8c)[0], 3) if len(t) > 0x90 else None
    f = rec.get("FWK")
    if f and len(f) >= 2:
        out["particles"] = struct.unpack_from("<h", f, 0)[0]
    m = rec.get("MOVE")
    if m and len(m) >= 0x100:
        v = struct.unpack_from("<64f", m, 4)
        out["offset"] = tuple(round(x, 1) for x in v[0:3])
        out["spawn_area"] = tuple(round(x, 1) for x in v[3:6])
        out["speed"] = tuple(round(x, 2) for x in v[6:9])
        # rgba after u_b_1[6], angle, u_b_2[12], scale[3], u_c[15]
        k = 12 + 6 + 1 + 12
        out["scale"] = tuple(round(x, 2) for x in v[k:k + 3])
        k += 3 + 15
        out["rgba"] = tuple(round(x, 2) for x in v[k:k + 4])
    return out


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    for p in sys.argv[1:]:
        b = open(p, "rb").read()
        try:
            recs = parse_est(b)
        except ValueError as ex:
            print(p, ex)
            continue
        print("# %s records=%d" % (p, len(recs)))
        for i, r in enumerate(recs):
            print("  [%d] %s" % (i, summarise(r)))
