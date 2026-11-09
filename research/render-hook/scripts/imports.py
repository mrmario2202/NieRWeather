import sys, struct
sys.path.insert(0, __import__('os').path.dirname(__file__))
from pe import PE
p = PE(sys.argv[1]); d = p.data
rva, size = p.datadirs[1]
o = p.off(rva); i = 0
while True:
    olt, ts, fwd, name, iat = struct.unpack_from('<IIIII', d, o + 20*i)
    if name == 0: break
    dll = d[p.off(name):p.off(name)+64].split(b'\0')[0].decode()
    funcs = []
    t = p.off(olt or iat)
    while True:
        e = struct.unpack_from('<Q', d, t)[0]; t += 8
        if e == 0: break
        if e >> 63: funcs.append('#%d' % (e & 0xffff))
        else:
            no = p.off(e & 0x7fffffff); funcs.append(d[no+2:no+80].split(b'\0')[0].decode())
    filt = sys.argv[2:] 
    if not filt or any(f.lower() in dll.lower() for f in filt):
        print(dll, len(funcs), ', '.join(funcs) if len(funcs) < 60 else ', '.join(funcs[:60]) + ' ...')
    else:
        print(dll, len(funcs))
    i += 1
