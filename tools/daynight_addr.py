"""Find CDayNight_ChangeOver addresses (getter, offset, vptr) in any HmiMain build.
Usage: python dn_any.py <HmiMain>"""
import sys, struct
from elftools.elf.elffile import ELFFile
REF = 'C:/Users/Jose Manuel/Desktop/CIC_HIGH_HANDOFF/01_extracted/HIGH_ECE_USA/usr/Hmi/bin/HmiMain'
VT = '_ZTVN11CPxyVehicle20CDayNight_ChangeOverE'

def load(p):
    d = open(p, 'rb').read(); e = ELFFile(open(p, 'rb'))
    segs = [(s['p_vaddr'], s['p_filesz'], s['p_offset']) for s in e.iter_segments() if s['p_type'] == 'PT_LOAD']
    dyn = [s for s in e.iter_segments() if s['p_type'] == 'PT_DYNAMIC'][0]
    tags = {t.entry.d_tag: t.entry.d_val for t in dyn.iter_tags()}
    def off(va):
        for v, fs, o in segs:
            if v <= va < v + fs: return o + va - v
    def va(o_):
        for v, fs, o in segs:
            if o <= o_ < o + fs: return v + o_ - o
    return dict(d=d, off=off, va=va, dyn=dyn, tags=tags, segs=segs)

def u32(X, a): return struct.unpack_from('<I', X['d'], X['off'](a))[0]
def u16(X, a): return struct.unpack_from('<H', X['d'], X['off'](a))[0]

def vt_and_slot(X):
    dyn, tags, d = X['dyn'], X['tags'], X['d']
    vt = None; si_vt = None
    # dynamic symbol by name
    i = 0
    while True:
        try: s = dyn.get_symbol(i)
        except Exception: break
        if s is None: break
        if s.name == VT: vt = s['st_value']; si_vt = i; break
        i += 1
        if i > 200000: break
    slot = None
    for key, sz in (('DT_RELA', 'DT_RELASZ'), ('DT_JMPREL', 'DT_PLTRELSZ')):
        if key not in tags: continue
        o = X['off'](tags[key])
        for k in range(0, tags[sz], 12):
            r_off, info, add = struct.unpack_from('<IIi', d, o + k)
            if (info & 0xff) == 163 and (info >> 8) == si_vt: slot = r_off
    return vt, slot

def code_find(X, pat):
    d = X['d']; hits = []; i = d.find(pat)
    while i >= 0 and len(hits) < 3: hits.append(X['va'](i)); i = d.find(pat, i + 1)
    return hits

def calls(X, a):
    regs = {}
    for k in range(0, 24, 2):
        p = a + k; h = u16(X, p)
        if (h & 0xf000) == 0xd000:
            regs[(h >> 8) & 15] = u32(X, (p & ~3) + 4 + (h & 0xff) * 4)
        if (h & 0xf0ff) == 0x0003 and ((h >> 8) & 15) in regs:
            return (p + 4 + regs[(h >> 8) & 15]) & 0xffffffff
    return None

R = load(REF); X = load(sys.argv[1])
got = X['tags']['DT_PLTGOT']
vt, slot = vt_and_slot(X)
print('vtable', hex(vt), 'vptr', hex(vt + 8), 'GOT slot off', hex(slot - got))
# getter: 32 bytes of the E9x getter
g = code_find(X, R['d'][R['off'](0x08cc72e8):R['off'](0x08cc72e8) + 32])
print('getter hits', [hex(x) for x in g])
# property ctor: same 0x3c bytes as E9x 0x08cc3ff8, literal at +0x3c == GOT slot offset
pre = R['d'][R['off'](0x08cc3ff8):R['off'](0x08cc3ff8) + 0x34]
ctor = None
for c in code_find(X, pre) + []:
    pass
d = X['d']; i = d.find(pre); cands = []
while i >= 0:
    a = X['va'](i)
    if a is not None and u32(X, a + 0x3c) == slot - got: cands.append(a)
    i = d.find(pre, i + 1)
print('prop ctor', [hex(c) for c in cands])
ctor = cands[0]
# offset: mov.w @(disp,pc) followed by a call to ctor, near the getter (CPxyVehicle ctor)
base = g[0]
found = []
for a in range(base - 0x4000, base + 0x1000, 2):
    h = u16(X, a)
    if (h & 0xf000) == 0x9000:
        v = u16(X, a + 4 + (h & 0xff) * 2)
        if calls(X, a) == ctor: found.append((hex(a), hex(v)))
print('offset', found)
