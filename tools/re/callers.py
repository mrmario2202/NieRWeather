"""Find direct E8 call sites to a target RVA and show the instructions just before each call (read-only)."""
import sys, struct
sys.path.insert(0, __file__.rsplit('\\', 1)[0])
import nier_re as R

tgt = int(sys.argv[1], 16)
ctx = int(sys.argv[2]) if len(sys.argv) > 2 else 8
img = R.image
sites = []
i = img.find(b'\xE8', R.TEXT_START)
while i != -1 and i < R.TEXT_END - 5:
    if i + 5 + struct.unpack_from('<i', img, i + 1)[0] == tgt:
        sites.append(i)
    i = img.find(b'\xE8', i + 1)
print(f'{len(sites)} call sites')
for s in sites[:12]:
    f = R.func_of(s)
    print(f'--- call at {s:#x} in func {f[0]:#x}' if f else f'--- call at {s:#x}')
    start = max(s - 40, f[0] if f else s - 40)
    for ins in R.dis(start, end=s + 5):
        if ins.address >= s - 40:
            print('   ' + R.fmt(ins))
