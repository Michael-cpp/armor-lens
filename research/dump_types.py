import struct,sys
d=open(sys.argv[1],'rb').read()
secs={}
def walk(off,end):
    while off<end:
        h=struct.unpack('>I',d[off:off+4])[0]; size=h&0x3FFFFFFF; tag=d[off+4:off+8].decode()
        secs[tag]=(off+8,off+size)
        if tag in('TAG0','TYPE','INDX'): walk(off+8,off+size)
        off+=size
walk(0,len(d))
def strs(t): a,b=secs[t]; return [x.decode('latin1') for x in d[a:b].split(b'\0')]
TS=strs('TST1'); FS=strs('FST1')
class R:
    def __init__(s,a,b): s.p=a; s.e=b
    def vi(s):
        b=d[s.p]
        if b&0x80==0: s.p+=1; return b
        if b&0xC0==0x80: v=((b&0x3f)<<8)|d[s.p+1]; s.p+=2; return v
        if b&0xE0==0xC0: v=((b&0x1f)<<16)|(d[s.p+1]<<8)|d[s.p+2]; s.p+=3; return v
        if b&0xF8==0xE0: v=((b&7)<<24)|(d[s.p+1]<<16)|(d[s.p+2]<<8)|d[s.p+3]; s.p+=4; return v
        if b&0xF8==0xE8: v=int.from_bytes(d[s.p+1:s.p+5],'big'); s.p+=5; return v
        if b&0xF8==0xF0: v=int.from_bytes(d[s.p+1:s.p+8],'big'); s.p+=8; return v
        if b==0xF8: v=int.from_bytes(d[s.p+1:s.p+9],'big'); s.p+=9; return v
        raise Exception(hex(b))
r=R(*secs['TNA1']); n=r.vi(); names=[None]
for i in range(1,n):
    nm=TS[r.vi()]; tp=[(TS[r.vi()],r.vi()) for _ in range(r.vi())]
    names.append((nm,tp))
def tn(i):
    if i==0: return '-'
    nm,tp=names[i]; return nm+('<'+','.join(f'{a}={tn(v) if a[0]=="t" else v}' for a,v in tp)+'>' if tp else '')
r=R(*secs['TBDY'])
while r.p<r.e:
    t=r.vi()
    if t==0: continue
    par=r.vi(); fl=r.vi(); out=f'{t:3} {tn(t)} : parent={tn(par)} flags={fl:#x}'
    if fl&1: out+=f' fmt={r.vi():#x}'
    if fl&2: out+=f' sub={tn(r.vi())}'
    if fl&4: out+=f' ver={r.vi()}'
    if fl&8: out+=f' size={r.vi()} align={r.vi()}'
    if fl&0x10: out+=f' absflags={r.vi():#x}'
    if fl&0x20:
        mc=r.vi(); out+=f' members({mc}):'
        for _ in range(mc&0xffff):
            out+=f'\n        {FS[r.vi()]} fl={r.vi():#x} off={r.vi()} type={tn(r.vi())}'
    if fl&0x40:
        ic=r.vi(); out+=f' ifaces:'+str([(tn(r.vi()),r.vi()) for _ in range(ic)])
    if fl&0x80: out+=f' attr={TS[r.vi()]}'
    print(out)
