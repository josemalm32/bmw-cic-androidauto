import struct
class Elf:
    def __init__(s,p):
        s.b=open(p,'rb').read(); b=s.b
        phoff,=struct.unpack_from('<I',b,0x1c); phes,phn=struct.unpack_from('<HH',b,0x2a)
        s.segs=[]
        for i in range(phn):
            t,off,va,pa,fs,ms,fl,al=struct.unpack_from('<8I',b,phoff+i*phes)
            if t==1: s.segs.append((va,off,fs,fl))
        s.segments=[(va,b[off:off+fs],fl) for va,off,fs,fl in s.segs]
    def v2o(s,a):
        for va,off,fs,fl in s.segs:
            if va<=a<va+fs: return off+a-va
        raise ValueError(hex(a))
    def o2v(s,o):
        for va,off,fs,fl in s.segs:
            if off<=o<off+fs: return va+o-off
    def read(s,a,n): o=s.v2o(a); return s.b[o:o+n]
    def u32(s,a): return struct.unpack('<I',s.read(a,4))[0]
    def string(s,a): o=s.v2o(a); return s.b[o:s.b.index(b'\0',o)].decode('latin1')
