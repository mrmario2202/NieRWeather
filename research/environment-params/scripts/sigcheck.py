# Verify AOB signatures (unique match) and resolve rel32 targets. Read-only.
# Usage: python -I sigcheck.py <exe> [<exe2> ...]
import sys, os, struct
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from pe import PE
SIGS = {
 # main update: lea rcx,[lightMgr]; call lightTick; mov edx,1; lea rcx,[PostFilter]; call filterTick; lea rcx,[?]; call ?
 'main_light_filter_ticks': ('48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? BA 01 00 00 00 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8D 0D', {'lightMgr': 3, 'lightTick': 8, 'postFilter': 20, 'filterTick': 25}),
 # main update: lea rcx,[GadMgr]; call GadUpdate; call; call; lea rcx
 'main_gad_update': ('48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? E8 ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 83 3D', {'gadMgr': 3, 'gadUpdate': 8}),
 # GAD update body: copies 0x4a68->0x4a38 (unique struct offsets)
 'gad_update_body': ('48 8B 87 68 4A 00 00 48 89 87 38 4A 00 00 48 8B 87 70 4A 00 00', {}),
 # light step: movss xmm0,[rcx+0x8E484] (transition remaining)
 'light_step': ('48 8B C4 55 57 48 8D 68 A1 48 81 EC C8 00 00 00 F3 0F 10 81 ?? ?? ?? ?? 48 8B F9', {'off_lightRemain': (20, 'imm32')}),
 # filter final copy: lea rdx,[rcx+0x1140]; ... lea rsi,[rcx+0x2580]; ... call copy
 'filter_final': ('48 8D 91 ?? ?? ?? ?? 48 89 58 08 48 8B F9 48 89 70 10 48 8D B1 ?? ?? ?? ?? 0F 29 78 D8 48 8B CE', {'off_cur': (3, 'imm32'), 'off_final': (21, 'imm32')}),
 # filter blend lerp (from,to,t) start
 'filter_lerp': ('F3 0F 10 25 ?? ?? ?? ?? 45 33 D2 F3 0F 5C E3 44 39 52 10', {}),
 # filter set-target (area change) : movss [rcx+0x43EC],xmm1
 'filter_set_target': ('40 53 48 83 EC 20 F3 0F 10 4C 24 50 48 8B DA F3 0F 11 89 ?? ?? ?? ?? 4C 8B D9', {'off_manualW': (19, 'imm32')}),
 # light set-target (delta precompute)
 'light_begin_blend': ('48 8B D9 0F 29 78 C8 48 81 C1 ?? ?? ?? ?? 44 0F 29 40 B8 E8', {'off_lightBlend': (10, 'imm32')}),
}
def resolve(pe, at, k):
    if isinstance(k, tuple):
        o, kind = k; return '%#x' % struct.unpack_from('<I', pe.read(at + o, 4))[0]
    d = struct.unpack_from('<i', pe.read(at + k, 4))[0]
    return '%#x' % (at + k + 4 + d)
for exe in sys.argv[1:]:
    pe = PE(exe); print('==', os.path.basename(exe), 'ts=%#x' % pe.ts)
    for name, (pat, fields) in SIGS.items():
        hits = pe.aob(pat)
        s = '%-26s hits=%d %s' % (name, len(hits), ' '.join('%#x' % h for h in hits[:3]))
        if len(hits) == 1:
            s += '  ' + ' '.join('%s=%s' % (f, resolve(pe, hits[0], k)) for f, k in fields.items())
        print(s)
