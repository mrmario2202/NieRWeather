# Tiny x86-64 decoder (subset) for read-only static inspection. Not a full disassembler:
# decodes lengths + operands for common integer/SSE instructions so struct offsets,
# RIP-relative targets and calls can be read. Unknown opcodes print as "db".
# Usage: python -I dis.py <exe> <rva_hex> <len_hex>
import sys, struct, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pe import PE

R64 = ['rax','rcx','rdx','rbx','rsp','rbp','rsi','rdi','r8','r9','r10','r11','r12','r13','r14','r15']
R32 = ['eax','ecx','edx','ebx','esp','ebp','esi','edi','r8d','r9d','r10d','r11d','r12d','r13d','r14d','r15d']
R8 = ['al','cl','dl','bl','spl','bpl','sil','dil','r8b','r9b','r10b','r11b','r12b','r13b','r14b','r15b']
R16 = ['ax','cx','dx','bx','sp','bp','si','di','r8w','r9w','r10w','r11w','r12w','r13w','r14w','r15w']
XMM = ['xmm%d' % i for i in range(16)]
CC = ['o','no','b','ae','e','ne','be','a','s','ns','p','np','l','ge','le','g']
ALU = ['add','or','adc','sbb','and','sub','xor','cmp']

def decode(b, i, rva):
    st = i; pfx66 = pfxF2 = pfxF3 = False; rex = 0
    while b[i] in (0x66, 0xF2, 0xF3, 0x2E, 0x3E, 0x26, 0x64, 0x65, 0x36, 0xF0):
        if b[i] == 0x66: pfx66 = True
        if b[i] == 0xF2: pfxF2 = True
        if b[i] == 0xF3: pfxF3 = True
        i += 1
    if 0x40 <= b[i] <= 0x4F: rex = b[i]; i += 1
    W = bool(rex & 8); R = (rex >> 2) & 1; X = (rex >> 1) & 1; B = rex & 1
    op = b[i]; i += 1
    def regname(n, kind):
        if kind == 'x': return XMM[n]
        if kind == 8: return R8[n]
        if kind == 16: return R16[n]
        return R64[n] if kind == 64 else R32[n]
    osz = 64 if W else (16 if pfx66 else 32)
    def modrm(kind_reg, kind_rm):
        nonlocal i
        m = b[i]; i += 1
        mod, reg, rm = m >> 6, ((m >> 3) & 7) | (R << 3), m & 7
        if mod == 3:
            return regname(reg, kind_reg), regname(rm | (B << 3), kind_rm), reg & 7, None
        if rm == 4:
            sib = b[i]; i += 1
            sc, idx, base = 1 << (sib >> 6), ((sib >> 3) & 7) | (X << 3), sib & 7
            parts = []
            if base == 5 and mod == 0:
                d = struct.unpack_from('<i', b, i)[0]; i += 4; parts.append(hex(d))
            else:
                parts.append(R64[base | (B << 3)])
            if idx != 4: parts.append('%s*%d' % (R64[idx], sc))
            if mod == 1: d = struct.unpack_from('<b', b, i)[0]; i += 1; parts.append(hex(d))
            elif mod == 2: d = struct.unpack_from('<i', b, i)[0]; i += 4; parts.append(hex(d))
            return regname(reg, kind_reg), '[' + '+'.join(parts) + ']', reg & 7, None
        if mod == 0 and rm == 5:
            d = struct.unpack_from('<i', b, i)[0]; i += 4
            return regname(reg, kind_reg), '[rip%+#x]' % d, reg & 7, d
        base = R64[rm | (B << 3)]
        if mod == 0: return regname(reg, kind_reg), '[%s]' % base, reg & 7, None
        if mod == 1: d = struct.unpack_from('<b', b, i)[0]; i += 1
        else: d = struct.unpack_from('<i', b, i)[0]; i += 4
        return regname(reg, kind_reg), '[%s%+#x]' % (base, d), reg & 7, None
    def imm(n):
        nonlocal i
        f = {1: '<b', 2: '<h', 4: '<i'}[n]; v = struct.unpack_from(f, b, i)[0]; i += n; return v
    txt = None; ripd = None
    if op == 0x0F:
        op2 = b[i]; i += 1
        if op2 in (0x10, 0x11, 0x28, 0x29, 0x2E, 0x2F, 0x51, 0x54, 0x57, 0x58, 0x59, 0x5C, 0x5D, 0x5E, 0x5F, 0x5A, 0x5B, 0x14, 0x15, 0xC6, 0x16, 0x12, 0x13, 0x17, 0x6F, 0x7F, 0x6E, 0x7E, 0xD6, 0xEF, 0xC2, 0x2A, 0x2C, 0x2D, 0x55, 0x56, 0xFE, 0xFA, 0x70, 0x60, 0x61, 0x62, 0x6C, 0x6D, 0x72, 0x73, 0x66, 0x76, 0xDB, 0xEB, 0xD4, 0xFB):
            names = {0x10:'movu',0x11:'movu',0x28:'mova',0x29:'mova',0x2E:'ucomis',0x2F:'comis',0x51:'sqrt',0x54:'and',0x57:'xor',0x58:'add',0x59:'mul',0x5C:'sub',0x5D:'min',0x5E:'div',0x5F:'max',0x5A:'cvt',0x5B:'cvtdq',0x14:'unpckl',0x15:'unpckh',0xC6:'shuf',0x16:'movhp',0x12:'movlp',0x13:'movlp',0x17:'movhp',0x6F:'movdq',0x7F:'movdq',0x6E:'movd',0x7E:'movd',0xD6:'movq',0xEF:'pxor',0xC2:'cmp',0x2A:'cvtsi2',0x2C:'cvtt2si',0x2D:'cvt2si',0x55:'andn',0x56:'or',0xFE:'paddd',0xFA:'psubd',0x70:'pshufd',0x60:'punpcklbw',0x61:'punpcklwd',0x62:'punpckldq',0x6C:'punpcklqdq',0x6D:'punpckhqdq',0x72:'psrld',0x73:'psrlq',0x66:'pcmpgtd',0x76:'pcmpeqd',0xDB:'pand',0xEB:'por',0xD4:'paddq',0xFB:'psubq'}
            sfx = 'ss' if pfxF3 else 'sd' if pfxF2 else 'pd' if pfx66 else 'ps'
            kr = 'x'; km = 'x'
            if op2 in (0x6E, 0x7E) and not pfxF3: km = 64 if W else 32
            if op2 in (0x2C, 0x2D): kr = 64 if W else 32
            if op2 == 0x2A: km = 64 if W else 32
            if op2 in (0x72, 0x73): km = 'x'
            r, m, _, ripd = modrm(kr, km)
            nm = names[op2] + (sfx if names[op2] in ('movu','mova','ucomis','comis','sqrt','and','xor','add','mul','sub','min','max','div','unpckl','unpckh','shuf','cvt','cmp','or','andn','movhp','movlp','cvtsi2','cvtt2si','cvt2si') else '')
            if op2 in (0xC2, 0xC6, 0x70, 0x72, 0x73): imm(1)
            txt = '%s %s, %s' % (nm, m, r) if op2 in (0x11, 0x29, 0x7F, 0xD6, 0x13, 0x17) or (op2 == 0x7E and not pfxF3) else '%s %s, %s' % (nm, r, m)
        elif 0x80 <= op2 <= 0x8F:
            d = imm(4); txt = 'j%s %#x' % (CC[op2 - 0x80], rva + (i - st) + d)
        elif 0x90 <= op2 <= 0x9F:
            r, m, _, ripd = modrm(8, 8); txt = 'set%s %s' % (CC[op2 - 0x90], m)
        elif 0x40 <= op2 <= 0x4F:
            r, m, _, ripd = modrm(osz, osz); txt = 'cmov%s %s, %s' % (CC[op2 - 0x40], r, m)
        elif op2 in (0xB6, 0xB7, 0xBE, 0xBF):
            r, m, _, ripd = modrm(osz, 8 if op2 in (0xB6, 0xBE) else 16)
            txt = '%s %s, %s' % ('movzx' if op2 < 0xB8 else 'movsx', r, m)
        elif op2 == 0x1F:
            r, m, _, ripd = modrm(osz, osz); txt = 'nop'
        elif op2 == 0xAF:
            r, m, _, ripd = modrm(osz, osz); txt = 'imul %s, %s' % (r, m)
        elif op2 in (0xA3, 0xAB, 0xB3, 0xBB, 0xBA, 0xBC, 0xBD, 0xA4, 0xAC, 0xA5, 0xAD, 0xC1, 0xB1):
            r, m, _, ripd = modrm(osz, osz)
            if op2 in (0xBA, 0xA4, 0xAC): imm(1)
            txt = '0f%02x %s, %s' % (op2, m, r)
        elif op2 == 0x0B: txt = 'ud2'
        elif op2 in (0x05,): txt = 'syscall'
        elif op2 == 0x18:
            r, m, _, ripd = modrm(osz, osz); txt = 'prefetch %s' % m
        elif op2 == 0x3A or op2 == 0x38:
            op3 = b[i]; i += 1
            r, m, _, ripd = modrm('x', 'x')
            if op2 == 0x3A: imm(1)
            txt = '0f%02x%02x %s, %s' % (op2, op3, r, m)
        else:
            txt = 'db 0f %02x' % op2
    elif op < 0x40 and (op & 7) < 6 and op not in (0x26, 0x2E, 0x36, 0x3E):
        a = ALU[op >> 3]; k = op & 7
        if k == 0: r, m, _, ripd = modrm(8, 8); txt = '%s %s, %s' % (a, m, r)
        elif k == 1: r, m, _, ripd = modrm(osz, osz); txt = '%s %s, %s' % (a, m, r)
        elif k == 2: r, m, _, ripd = modrm(8, 8); txt = '%s %s, %s' % (a, r, m)
        elif k == 3: r, m, _, ripd = modrm(osz, osz); txt = '%s %s, %s' % (a, r, m)
        elif k == 4: txt = '%s al, %#x' % (a, imm(1))
        else: txt = '%s eax, %#x' % (a, imm(4) if not pfx66 else imm(2))
    elif 0x50 <= op <= 0x57: txt = 'push %s' % R64[(op - 0x50) | (B << 3)]
    elif 0x58 <= op <= 0x5F: txt = 'pop %s' % R64[(op - 0x58) | (B << 3)]
    elif op == 0x63: r, m, _, ripd = modrm(osz, 32); txt = 'movsxd %s, %s' % (r, m)
    elif op in (0x68, 0x6A): txt = 'push %#x' % imm(4 if op == 0x68 else 1)
    elif op in (0x69, 0x6B):
        r, m, _, ripd = modrm(osz, osz); v = imm(4 if op == 0x69 else 1); txt = 'imul %s, %s, %#x' % (r, m, v)
    elif 0x70 <= op <= 0x7F:
        d = imm(1); txt = 'j%s %#x' % (CC[op - 0x70], rva + (i - st) + d)
    elif op in (0x80, 0x81, 0x83):
        r, m, sub, ripd = modrm(8 if op == 0x80 else osz, 8 if op == 0x80 else osz)
        v = imm(1 if op in (0x80, 0x83) else (2 if pfx66 else 4)); txt = '%s %s, %#x' % (ALU[sub], m, v)
    elif op in (0x84, 0x85):
        r, m, _, ripd = modrm(8 if op == 0x84 else osz, 8 if op == 0x84 else osz); txt = 'test %s, %s' % (m, r)
    elif op in (0x86, 0x87):
        r, m, _, ripd = modrm(8 if op == 0x86 else osz, 8 if op == 0x86 else osz); txt = 'xchg %s, %s' % (m, r)
    elif op in (0x88, 0x89):
        k = 8 if op == 0x88 else osz; r, m, _, ripd = modrm(k, k); txt = 'mov %s, %s' % (m, r)
    elif op in (0x8A, 0x8B):
        k = 8 if op == 0x8A else osz; r, m, _, ripd = modrm(k, k); txt = 'mov %s, %s' % (r, m)
    elif op == 0x8D: r, m, _, ripd = modrm(osz, osz); txt = 'lea %s, %s' % (r, m)
    elif op == 0x90: txt = 'nop'
    elif op == 0x98: txt = 'cdqe' if W else 'cwde'
    elif op == 0x99: txt = 'cqo' if W else 'cdq'
    elif 0xB0 <= op <= 0xB7: txt = 'mov %s, %#x' % (R8[(op - 0xB0) | (B << 3)], imm(1))
    elif 0xB8 <= op <= 0xBF:
        if W: v = struct.unpack_from('<Q', b, i)[0]; i += 8
        else: v = struct.unpack_from('<I', b, i)[0]; i += 4
        txt = 'mov %s, %#x' % ((R64 if W else R32)[(op - 0xB8) | (B << 3)], v)
    elif op in (0xC0, 0xC1, 0xD0, 0xD1, 0xD3):
        r, m, sub, ripd = modrm(8 if op in (0xC0, 0xD0) else osz, 8 if op in (0xC0, 0xD0) else osz)
        v = imm(1) if op in (0xC0, 0xC1) else (1 if op in (0xD0, 0xD1) else 'cl')
        txt = '%s %s, %s' % (['rol','ror','rcl','rcr','shl','shr','sal','sar'][sub], m, v)
    elif op == 0xC3: txt = 'ret'
    elif op == 0xC2: txt = 'ret %#x' % imm(2)
    elif op in (0xC6, 0xC7):
        k = 8 if op == 0xC6 else osz; r, m, _, ripd = modrm(k, k)
        v = imm(1 if op == 0xC6 else (2 if pfx66 else 4)); txt = 'mov %s, %#x' % (m, v)
    elif op == 0xCC: txt = 'int3'
    elif op == 0xE8: d = imm(4); txt = 'call %#x' % (rva + (i - st) + d)
    elif op == 0xE9: d = imm(4); txt = 'jmp %#x' % (rva + (i - st) + d)
    elif op == 0xEB: d = imm(1); txt = 'jmp %#x' % (rva + (i - st) + d)
    elif op in (0xF6, 0xF7):
        k = 8 if op == 0xF6 else osz; r, m, sub, ripd = modrm(k, k)
        if sub in (0, 1): v = imm(1 if op == 0xF6 else 4); txt = 'test %s, %#x' % (m, v)
        else: txt = '%s %s' % (['test','test','not','neg','mul','imul','div','idiv'][sub], m)
    elif op in (0xFE, 0xFF):
        r, m, sub, ripd = modrm(osz if op == 0xFF else 8, 64 if (op == 0xFF and sub_is_ptr(b, i)) else (osz if op == 0xFF else 8))
        txt = '%s %s' % (['inc','dec','call','callf','jmp','jmpf','push','?'][sub], m)
    elif op == 0xA8: txt = 'test al, %#x' % imm(1)
    elif op == 0xA9: txt = 'test eax, %#x' % imm(4)
    else:
        txt = 'db %02x' % op
    n = i - st
    if ripd is not None:
        txt += '   ; -> %#x' % (rva + n + ripd - (trailing_imm(txt)))
    return n, txt

def sub_is_ptr(b, i):
    return ((b[i] >> 3) & 7) in (2, 4, 6)

def trailing_imm(txt):
    return 0  # imm-bearing rip-relative forms are rare in this code; ignore

def main():
    pe = PE(sys.argv[1]); rva = int(sys.argv[2], 16); n = int(sys.argv[3], 16)
    b = pe.read(rva, n + 16)
    i = 0
    while i < n:
        try:
            k, t = decode(b, i, rva + i)
        except Exception as e:
            k, t = 1, 'db %02x  ; err %s' % (b[i], e)
        ann = ''
        if '-> 0x' in t:
            try:
                tg = int(t.split('-> ')[1], 16)
                sb = pe.read(tg, 48).split(bytes(1))[0]
                if len(sb) >= 3 and all(32 <= c < 127 for c in sb): ann = '  "%s"' % sb.decode()
            except Exception: pass
        print('%08x  %-24s %s%s' % (rva + i, b[i:i + k].hex(' '), t, ann))
        i += k

if __name__ == '__main__':
    main()
