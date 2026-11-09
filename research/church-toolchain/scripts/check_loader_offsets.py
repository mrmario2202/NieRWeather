"""Usage: python -I check_loader_offsets.py <NieRAutomata.exe> <d3d11.dll>
Read-only: checks whether the mod loader's hard-coded RVAs (LoadCPKFromPath 0x86AD60, SteamLoadDLCCPK 0x281FD0)
are function starts in the exe's .pdata, and whether the installed d3d11.dll embeds those constants."""
import struct, sys
exe = open(sys.argv[1], "rb").read()
dll = open(sys.argv[2], "rb").read()
pe = struct.unpack_from("<I", exe, 0x3c)[0]
nsec = struct.unpack_from("<H", exe, pe + 6)[0]
optsz = struct.unpack_from("<H", exe, pe + 20)[0]
opt = pe + 24
ddir = opt + 112
exc_rva, exc_size = struct.unpack_from("<II", exe, ddir + 3 * 8)
secs = []
for i in range(nsec):
    s = opt + optsz + i * 40
    name = exe[s:s + 8].rstrip(b"\0").decode()
    vsize, va, rsize, rptr = struct.unpack_from("<IIII", exe, s + 8)
    secs.append((name, va, vsize, rptr, rsize))
def off(rva):
    for n, va, vs, rp, rs in secs:
        if va <= rva < va + max(vs, rs):
            return rp + rva - va
starts = set()
p = off(exc_rva)
for i in range(exc_size // 12):
    b, e, u = struct.unpack_from("<III", exe, p + i * 12)
    starts.add(b)
for name, rva in (("LoadCPKFromPath", 0x86AD60), ("SteamLoadDLCCPK", 0x281FD0)):
    o = off(rva)
    print(name, hex(rva), "is .pdata function start:", rva in starts, "bytes:", exe[o:o + 16].hex(" "))
    for c in (struct.pack("<I", rva), struct.pack("<Q", rva)):
        print("   const", c.hex(), "found in d3d11.dll:", dll.count(c))
