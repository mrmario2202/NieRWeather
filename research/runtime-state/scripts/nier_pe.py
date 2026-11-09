"""Read-only PE image helper + tiny x86-64 instruction length decoder.

No third-party packages. Used by scan_signatures.py / explore.py.
The image is mapped into a bytearray laid out by RVA (like the loader does),
so every offset below is an RVA relative to the image base (0x140000000 for
NieRAutomata.exe).
"""
import bisect
import re
import struct


class PEImage:
    def __init__(self, path):
        self.path = path
        with open(path, "rb") as f:
            raw = f.read()
        self.raw = raw
        e = struct.unpack_from("<I", raw, 0x3C)[0]
        self.e_lfanew = e
        self.timestamp = struct.unpack_from("<I", raw, e + 8)[0]
        nsec = struct.unpack_from("<H", raw, e + 6)[0]
        optsz = struct.unpack_from("<H", raw, e + 20)[0]
        opt = e + 24
        self.image_base = struct.unpack_from("<Q", raw, opt + 24)[0]
        self.size_of_image = struct.unpack_from("<I", raw, opt + 56)[0]
        self.dirs = [struct.unpack_from("<II", raw, opt + 112 + 8 * i) for i in range(16)]
        self.sections = []
        img = bytearray(self.size_of_image)
        hdr_size = struct.unpack_from("<I", raw, opt + 60)[0]
        img[:hdr_size] = raw[:hdr_size]
        for i in range(nsec):
            name, vsize, va, rsize, rptr = struct.unpack_from("<8sIIII", raw, opt + optsz + 40 * i)
            chars = struct.unpack_from("<I", raw, opt + optsz + 40 * i + 36)[0]
            name = name.rstrip(b"\0").decode()
            self.sections.append((name, va, vsize, rptr, rsize, chars))
            n = min(vsize, rsize)
            img[va:va + n] = raw[rptr:rptr + n]
        self.img = bytes(img)
        # .pdata function table (begin, end) sorted
        prva, psz = self.dirs[3]
        self.funcs = []
        for k in range(psz // 12):
            b, en, _u = struct.unpack_from("<III", self.img, prva + 12 * k)
            if b:
                self.funcs.append((b, en))
        self.funcs.sort()
        self._fbegins = [f[0] for f in self.funcs]

    # ---------- sections ----------
    def section(self, name):
        for s in self.sections:
            if s[0] == name:
                return s
        return None

    def section_of(self, rva):
        for (n, va, vs, _rp, _rs, _c) in self.sections:
            if va <= rva < va + vs:
                return n
        return None

    def text_range(self):
        s = self.section(".text")
        return s[1], s[1] + s[2]

    # ---------- functions ----------
    def func_containing(self, rva):
        i = bisect.bisect_right(self._fbegins, rva) - 1
        if i >= 0:
            b, e = self.funcs[i]
            if b <= rva < e:
                return (b, e)
        return None

    def is_func_start(self, rva):
        i = bisect.bisect_left(self._fbegins, rva)
        return i < len(self._fbegins) and self._fbegins[i] == rva

    # ---------- data access ----------
    def u8(self, rva):
        return self.img[rva]

    def i32(self, rva):
        return struct.unpack_from("<i", self.img, rva)[0]

    def u32(self, rva):
        return struct.unpack_from("<I", self.img, rva)[0]

    def u64(self, rva):
        return struct.unpack_from("<Q", self.img, rva)[0]

    def cstr(self, rva, maxlen=256):
        end = self.img.find(b"\0", rva, rva + maxlen)
        if end < 0:
            end = rva + maxlen
        return self.img[rva:end].decode("latin-1")

    # ---------- pattern search ----------
    @staticmethod
    def compile_pattern(pat):
        """IDA-style 'AA BB ? ?? CC' -> compiled bytes regex."""
        out = b""
        for tok in pat.split():
            if tok in ("?", "??", "*", "**"):
                out += b"."
            else:
                out += re.escape(bytes([int(tok, 16)]))
        return re.compile(out, re.DOTALL)

    def find_pattern(self, pat, start=None, end=None, limit=50):
        rx = self.compile_pattern(pat)
        if start is None:
            start, end = self.text_range()
        res = []
        for m in rx.finditer(self.img, start, end):
            res.append(m.start())
            if len(res) >= limit:
                break
        return res

    def find_bytes(self, b, start=0, end=None, limit=50):
        end = len(self.img) if end is None else end
        res = []
        i = self.img.find(b, start, end)
        while i >= 0 and len(res) < limit:
            res.append(i)
            i = self.img.find(b, i + 1, end)
        return res

    def find_string(self, s, exact=True):
        """Find a NUL-terminated ASCII string (exact: preceded by NUL too)."""
        b = s.encode() + b"\0"
        hits = []
        for i in self.find_bytes(b, limit=50):
            if not exact or i == 0 or self.img[i - 1] == 0:
                hits.append(i)
        return hits

def rip_refs_fast(pe, target, start=None, end=None):
    """Fast raw-disp32 xref search using numpy if present, else a chunked loop."""
    if start is None:
        start, end = pe.text_range()
    try:
        import numpy as np
    except Exception:  # pragma: no cover
        np = None
    if np is not None:
        buf = np.frombuffer(pe.img, dtype=np.uint8, count=end - start + 3, offset=start)
        n = end - start
        d = (buf[0:n].astype(np.int64)
             | (buf[1:n + 1].astype(np.int64) << 8)
             | (buf[2:n + 2].astype(np.int64) << 16)
             | (buf[3:n + 3].astype(np.int64) << 24))
        d = np.where(d >= 2 ** 31, d - 2 ** 32, d)
        pos = np.arange(start, start + n, dtype=np.int64)
        hits = np.nonzero(pos + 4 + d == target)[0]
        return [int(start + h) for h in hits]
    res = []
    for p in range(start, end - 4):
        if p + 4 + struct.unpack_from("<i", pe.img, p)[0] == target:
            res.append(p)
    return res


# ---------------------------------------------------------------------------
# x86-64 instruction length decoder (enough for MSVC-generated code)
# ---------------------------------------------------------------------------
_PREFIXES = {0x66, 0x67, 0xF2, 0xF3, 0xF0, 0x2E, 0x36, 0x3E, 0x26, 0x64, 0x65}

# one-byte opcode: (has_modrm, imm) imm codes: 0 none, 1 ib, 2 iw, 'z' iz(4/2), 'v' iv(8/4/2), 'm' moffs(8)
_OP1 = {}
for _b in range(256):
    _OP1[_b] = (False, 0)
for _base in (0x00, 0x08, 0x10, 0x18, 0x20, 0x28, 0x30, 0x38):
    for _k in range(4):
        _OP1[_base + _k] = (True, 0)
    _OP1[_base + 4] = (False, 1)
    _OP1[_base + 5] = (False, "z")
_OP1[0x63] = (True, 0)
_OP1[0x68] = (False, "z")
_OP1[0x69] = (True, "z")
_OP1[0x6A] = (False, 1)
_OP1[0x6B] = (True, 1)
for _b in range(0x70, 0x80):
    _OP1[_b] = (False, 1)
_OP1[0x80] = (True, 1)
_OP1[0x81] = (True, "z")
_OP1[0x83] = (True, 1)
for _b in range(0x84, 0x90):
    _OP1[_b] = (True, 0)
for _b in (0xA0, 0xA1, 0xA2, 0xA3):
    _OP1[_b] = (False, "m")
_OP1[0xA8] = (False, 1)
_OP1[0xA9] = (False, "z")
for _b in range(0xB0, 0xB8):
    _OP1[_b] = (False, 1)
for _b in range(0xB8, 0xC0):
    _OP1[_b] = (False, "v")
_OP1[0xC0] = (True, 1)
_OP1[0xC1] = (True, 1)
_OP1[0xC2] = (False, 2)
_OP1[0xC6] = (True, 1)
_OP1[0xC7] = (True, "z")
_OP1[0xC8] = (False, 3)
_OP1[0xCA] = (False, 2)
_OP1[0xCD] = (False, 1)
for _b in range(0xD0, 0xD4):
    _OP1[_b] = (True, 0)
for _b in range(0xD8, 0xE0):
    _OP1[_b] = (True, 0)
for _b in range(0xE0, 0xE8):
    _OP1[_b] = (False, 1)
_OP1[0xE8] = (False, "z")
_OP1[0xE9] = (False, "z")
_OP1[0xEB] = (False, 1)
_OP1[0xF6] = (True, "grp3b")
_OP1[0xF7] = (True, "grp3z")
_OP1[0xFE] = (True, 0)
_OP1[0xFF] = (True, 0)

# two-byte (0F xx) opcodes WITHOUT modrm
_OP2_NOMODRM = {0x05, 0x06, 0x07, 0x08, 0x09, 0x0B, 0x0E, 0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x37,
                0x77, 0xA0, 0xA1, 0xA2, 0xA8, 0xA9, 0xAA} | set(range(0xC8, 0xD0)) | set(range(0x80, 0x90))
# two-byte opcodes with imm8
_OP2_IMM8 = {0x0F, 0x70, 0x71, 0x72, 0x73, 0xA4, 0xAC, 0xBA, 0xC2, 0xC4, 0xC5, 0xC6}


class Insn:
    __slots__ = ("ip", "length", "op", "modrm", "disp_off", "rip_target", "imm", "rex_w", "bytes",
                 "map", "rel_target")

    def __repr__(self):
        s = f"{self.ip:08x}: {self.bytes.hex(' '):<36}"
        if self.rip_target is not None:
            s += f" ; [rip] -> {self.rip_target:#x}"
        if self.rel_target is not None:
            s += f" ; rel -> {self.rel_target:#x}"
        return s


def decode(img, ip):
    """Decode one instruction at RVA ip. Returns Insn. Raises ValueError on garbage."""
    p = ip
    opsize16 = False
    rex = 0
    while img[p] in _PREFIXES:
        if img[p] == 0x66:
            opsize16 = True
        p += 1
        if p - ip > 14:
            raise ValueError("too many prefixes")
    if 0x40 <= img[p] <= 0x4F:
        rex = img[p]
        p += 1
    rex_w = bool(rex & 8)
    b = img[p]
    ins = Insn()
    ins.ip = ip
    ins.rip_target = None
    ins.rel_target = None
    ins.disp_off = None
    ins.imm = None
    ins.rex_w = rex_w
    has_modrm = False
    imm = 0
    vex_map = None
    if b in (0xC4, 0xC5, 0x62):
        # VEX / EVEX (always in 64-bit mode)
        if b == 0xC5:
            vex_map = 1
            p += 2
        elif b == 0xC4:
            vex_map = img[p + 1] & 0x1F
            rex_w = bool(img[p + 2] & 0x80)
            p += 3
        else:
            vex_map = img[p + 1] & 0x07
            p += 4
        op = img[p]
        p += 1
        ins.op = (0x0F, op) if vex_map == 1 else ((0x0F, 0x38, op) if vex_map == 2 else (0x0F, 0x3A, op))
        ins.map = vex_map
        has_modrm = not (vex_map == 1 and op == 0x77)
        if vex_map == 3:
            imm = 1
        elif vex_map == 1 and op in _OP2_IMM8:
            imm = 1
    elif b == 0x0F:
        b2 = img[p + 1]
        if b2 == 0x38:
            ins.op = (0x0F, 0x38, img[p + 2])
            ins.map = 2
            p += 3
            has_modrm = True
        elif b2 == 0x3A:
            ins.op = (0x0F, 0x3A, img[p + 2])
            ins.map = 3
            p += 3
            has_modrm = True
            imm = 1
        else:
            ins.op = (0x0F, b2)
            ins.map = 1
            p += 2
            has_modrm = b2 not in _OP2_NOMODRM
            if b2 in _OP2_IMM8:
                imm = 1
            if 0x80 <= b2 <= 0x8F:
                imm = "rel32"
    else:
        ins.op = (b,)
        ins.map = 0
        p += 1
        has_modrm, imm = _OP1[b]
        if b in (0x06, 0x07, 0x0E, 0x16, 0x17, 0x1E, 0x1F, 0x27, 0x2F, 0x37, 0x3F, 0x60, 0x61, 0x82,
                 0x9A, 0xCE, 0xD4, 0xD5, 0xD6, 0xEA):
            raise ValueError(f"invalid opcode {b:#x} in 64-bit mode at {ip:#x}")
    ins.modrm = None
    if has_modrm:
        modrm = img[p]
        ins.modrm = modrm
        p += 1
        mod, reg, rm = modrm >> 6, (modrm >> 3) & 7, modrm & 7
        if imm == "grp3b":
            imm = 1 if reg in (0, 1) else 0
        elif imm == "grp3z":
            imm = "z" if reg in (0, 1) else 0
        if mod != 3:
            if rm == 4:
                sib = img[p]
                p += 1
                if mod == 0 and (sib & 7) == 5:
                    ins.disp_off = p - ip
                    p += 4
            if mod == 0 and rm == 5:
                ins.disp_off = p - ip
                p += 4
                ins.rip_target = "pending"
            elif mod == 1:
                p += 1
            elif mod == 2:
                p += 4
    if imm == 1:
        p += 1
    elif imm == 2:
        p += 2
    elif imm == 3:
        p += 3
    elif imm == "z" or imm == "rel32":
        p += 2 if (opsize16 and imm == "z") else 4
    elif imm == "v":
        p += 8 if rex_w else (2 if opsize16 else 4)
    elif imm == "m":
        p += 8
    ins.length = p - ip
    if ins.length > 15:
        raise ValueError(f"instruction too long at {ip:#x}")
    ins.bytes = bytes(img[ip:p])
    if ins.rip_target == "pending":
        disp = struct.unpack_from("<i", img, ip + ins.disp_off)[0]
        ins.rip_target = ip + ins.length + disp
    if ins.op in ((0xE8,), (0xE9,)):
        ins.rel_target = ip + ins.length + struct.unpack_from("<i", img, p - 4)[0]
    elif ins.op == (0xEB,) or (ins.map == 0 and 0x70 <= ins.op[0] <= 0x7F):
        ins.rel_target = ip + ins.length + struct.unpack_from("<b", img, p - 1)[0]
    elif ins.map == 1 and len(ins.op) == 2 and 0x80 <= ins.op[1] <= 0x8F and vex_map is None:
        ins.rel_target = ip + ins.length + struct.unpack_from("<i", img, p - 4)[0]
    return ins


def disasm(img, ip, count=None, end=None):
    out = []
    while True:
        if count is not None and len(out) >= count:
            break
        if end is not None and ip >= end:
            break
        ins = decode(img, ip)
        out.append(ins)
        ip += ins.length
    return out


def scan_disasm(img, ip, num_instructions, pattern):
    """praydog utility::scan_disasm equivalent: first instruction (within N) that starts with pattern."""
    rx = PEImage.compile_pattern(pattern)
    for _ in range(num_instructions):
        if rx.match(img, ip):
            return ip
        ins = decode(img, ip)
        ip += ins.length
    return None
