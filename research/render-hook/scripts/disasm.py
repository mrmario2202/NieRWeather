"""Disassemble DXBC blobs by crc32c hash using the system d3dcompiler_47.dll (D3DDisassemble).
Usage: python -I disasm.py <extracted/shaders> <outdir> hash [hash ...]"""
import sys, os, ctypes
from ctypes import wintypes
d, outdir = sys.argv[1], sys.argv[2]
os.makedirs(outdir, exist_ok=True)
dc = ctypes.WinDLL(r'C:\Windows\System32\d3dcompiler_47.dll')
class ID3DBlobVtbl(ctypes.Structure):
    _fields_ = [('QueryInterface', ctypes.c_void_p), ('AddRef', ctypes.c_void_p), ('Release', ctypes.c_void_p),
                ('GetBufferPointer', ctypes.WINFUNCTYPE(ctypes.c_void_p, ctypes.c_void_p)),
                ('GetBufferSize', ctypes.WINFUNCTYPE(ctypes.c_size_t, ctypes.c_void_p))]
class ID3DBlob(ctypes.Structure):
    _fields_ = [('lpVtbl', ctypes.POINTER(ID3DBlobVtbl))]
dc.D3DDisassemble.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_uint, ctypes.c_char_p, ctypes.POINTER(ctypes.POINTER(ID3DBlob))]
rows = [l.rstrip('\n').split('\t') for l in open(os.path.join(d, 'shader_hashes.tsv'))][1:]
cache = {}
hashes = open(sys.argv[3][1:]).read().split() if sys.argv[3].startswith("@") else sys.argv[3:]
for h in hashes:
    for cont, off, size, typ, model, hh in rows:
        if hh != h: continue
        if cont not in cache: cache[cont] = open(os.path.join(d, cont), 'rb').read()
        blob = cache[cont][int(off):int(off)+int(size)]
        out = ctypes.POINTER(ID3DBlob)()
        hr = dc.D3DDisassemble(blob, len(blob), 0, None, ctypes.byref(out))
        if hr != 0: print(h, 'hr', hex(hr & 0xffffffff)); continue
        p = out.contents.lpVtbl.contents.GetBufferPointer(out); n = out.contents.lpVtbl.contents.GetBufferSize(out)
        txt = ctypes.string_at(p, n).decode('ascii', 'replace')
        open(os.path.join(outdir, '%s_%s_%s.asm' % (h, typ, cont.replace('.dat', ''))), 'w').write(txt)
        print(h, typ, cont, len(txt.splitlines()), 'lines')
