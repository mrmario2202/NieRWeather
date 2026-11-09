"""Count immediate masks used with instructions that reference given flag dwords (read-only)."""
import sys, collections
sys.path.insert(0, __file__.rsplit('\\', 1)[0])
import nier_re as R
from capstone.x86 import X86_OP_MEM, X86_OP_IMM, X86_REG_RIP

for t in sys.argv[1:]:
    tgt = int(t, 16)
    c = collections.Counter()
    for a in R.xref(tgt):
        for ins in R.md.disasm(R.image[a:a + 16], a):
            imm = [op.imm for op in ins.operands if op.type == X86_OP_IMM]
            c[(ins.mnemonic, hex(imm[0] & 0xffffffff) if imm else '-')] += 1
            break
    print(f'== {tgt:#x}')
    for (m, v), n in c.most_common(40):
        print(f'  {n:4d}  {m:6s} {v}')
