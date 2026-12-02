import sys,struct,capstone as c
from elfx import Elf
e=Elf(sys.argv[1])
md=c.Cs(c.CS_ARCH_SH,c.CS_MODE_LITTLE_ENDIAN|c.CS_MODE_SH4A); md.detail=False; md.skipdata=True
def refs(va):
    out=[]
    for base,data,fl in e.segments:
        p=struct.pack('<I',va); i=data.find(p)
        while i>=0: out.append(base+i); i=data.find(p,i+1)
    return out
def dis(a,b):
    for ins in md.disasm(e.read(a,b-a),a):
        x=''
        if ins.mnemonic in('mov.l','mova') and ins.op_str.startswith('0x'):
            la=int(ins.op_str.split(',')[0],0)
            try:
                v=e.u32(la); x=f' ;={v:#x}'
                if 0x9a00000<=v<0x9f53000: x+=" \""+e.string(v)[:50]+"\""
            except: pass
        if ins.mnemonic=='mov.w' and ins.op_str.startswith('0x'):
            la=int(ins.op_str.split(',')[0],0)
            x=f' ;={struct.unpack("<H",e.read(la,2))[0]:#x}'
        print(f'{ins.address:#x}: {ins.mnemonic} {ins.op_str}{x}')
if __name__=='__main__':
    if sys.argv[2]=='refs': print([hex(x) for x in refs(int(sys.argv[3],0))])
    else: dis(int(sys.argv[2],0),int(sys.argv[3],0))
