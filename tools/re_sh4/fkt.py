import sys,capstone as c; from elfx import Elf
e=Elf(sys.argv[1]); a,b=int(sys.argv[2],0),int(sys.argv[3],0)
md=c.Cs(c.CS_ARCH_SH,c.CS_MODE_LITTLE_ENDIAN|c.CS_MODE_SH4A); md.skipdata=True
ins=list(md.disasm(e.read(a,b-a),a))
import struct
for i,x in enumerate(ins):
    if x.mnemonic=='add' and x.op_str.replace(' ','')=='#24,r2':
        w=ins[max(0,i-12):i+14]; consts=[]
        for y in w:
            if y.mnemonic=='mov.w' and y.op_str.startswith('0x'):
                la=int(y.op_str.split(',')[0],0); consts.append(hex(struct.unpack('<H',e.read(la,2))[0]))
        vt=[y for y in ins[max(0,i-60):i] if y.mnemonic=='mov.l' and y.op_str.startswith('0x')]
        vts=[hex(e.u32(int(y.op_str.split(',')[0],0))) for y in vt]
        vts=[v for v in vts if v.startswith('0x9ad') or v.startswith('0x9ae')]
        print(hex(x.address),'consts',consts,'vt',vts[-1:] )
