# Havok 2020 tagfile (TAG0) reader - research prototype
import struct,sys
class Type:
    def __init__(s,i): s.i=i; s.name=None; s.tmpl=[]; s.parent=None; s.fmt=None; s.sub=None; s.size=None; s.align=None; s.members=[]; s.ver=0
    def full(s): return s.name+('<'+','.join(f'{a}={v.full() if isinstance(v,Type) else v}' for a,v in s.tmpl)+'>' if s.tmpl else '')
    def g(s,attr):
        t=s
        while t is not None:
            v=getattr(t,attr)
            if v is not None: return v
            t=t.parent
    def allmembers(s):
        return (s.parent.allmembers() if s.parent else [])+s.members
class Tag:
    def __init__(s,path):
        d=s.d=open(path,'rb').read(); s.secs={}
        s._walk(0,len(d))
        ts=s._strs('TST1'); fs=s._strs('FST1')
        s.types=[None]
        r=s._r('TNA1'); n=s._vi(r)
        s.types+= [Type(i) for i in range(1,n)]
        for i in range(1,n):
            t=s.types[i]; t.name=ts[s._vi(r)]
            for _ in range(s._vi(r)):
                a=ts[s._vi(r)]; v=s._vi(r); t.tmpl.append((a, s.types[v] if a[0]=='t' else v))
        r=s._r('TBDY')
        while r[0]<r[1]:
            ti=s._vi(r)
            if ti==0: continue
            t=s.types[ti]; t.parent=s.types[s._vi(r)]; fl=s._vi(r)
            if fl&1: t.fmt=s._vi(r)
            if fl&2: t.sub=s.types[s._vi(r)]
            if fl&4: t.ver=s._vi(r)
            if fl&8: t.size=s._vi(r); t.align=s._vi(r)
            if fl&0x10: t.absflags=s._vi(r)
            if fl&0x20:
                for _ in range(s._vi(r)&0xffff):
                    t.members.append((fs[s._vi(r)],s._vi(r),s._vi(r),s.types[s._vi(r)]))
            if fl&0x40: t.ifaces=[(s.types[s._vi(r)],s._vi(r)) for _ in range(s._vi(r))]
            if fl&0x80: t.attr=ts[s._vi(r)]
        a,b=s.secs['ITEM']; s.items=[]
        for o in range(a,b,12):
            f,off,cnt=struct.unpack('<III',d[o:o+12])
            s.items.append((s.types[f&0xffffff] if f&0xffffff else None, f>>24, off, cnt))
        s.data0=s.secs['DATA'][0]
    def _walk(s,off,end):
        d=s.d
        while off<end:
            h=struct.unpack('>I',d[off:off+4])[0]; size=h&0x3FFFFFFF; tag=d[off+4:off+8].decode()
            s.secs[tag]=(off+8,off+size)
            if tag in('TAG0','TYPE','INDX'): s._walk(off+8,off+size)
            off+=size
    def _strs(s,t): a,b=s.secs[t]; return [x.decode('latin1') for x in s.d[a:b].split(b'\0')]
    def _r(s,t): return list(s.secs[t])
    def _vi(s,r):
        d=s.d; p=r[0]; b=d[p]
        if b&0x80==0: n=1; v=b
        elif b&0xC0==0x80: n=2; v=b&0x3f
        elif b&0xE0==0xC0: n=3; v=b&0x1f
        elif b&0xF8==0xE0: n=4; v=b&7
        elif b&0xF8==0xE8: n=5; v=0
        elif b&0xF8==0xF0: n=8; v=b&7
        elif b==0xF8: n=9; v=0
        else: raise Exception(hex(b))
        for k in range(1,n): v=(v<<8)|d[p+k]
        r[0]=p+n; return v
    # ---- value reading
    def read(s,t,off,depth=0):
        d=s.d; fmt=t.g('fmt') or 0; k=fmt&0xf; size=t.g('size')
        if fmt&0x20 and k!=7:  # fixed array T[N]
            n=fmt>>8; st=t.g('sub'); es=st.g('size')
            return [s.read(st,off+i*es,depth) for i in range(n)]
        if k==0: return None
        if k==2: return d[off]!=0 if size==1 else int.from_bytes(d[off:off+size],'little')!=0
        if k==4: return int.from_bytes(d[off:off+size],'little',signed=bool(fmt&0x200))
        if k==5:
            if size==4: return struct.unpack('<f',d[off:off+4])[0]
            if size==8: return struct.unpack('<d',d[off:off+8])[0]
            if size==2: return struct.unpack('<e',d[off:off+2])[0]
            return d[off]
        if k==3: return s.item_str(struct.unpack('<I',d[off:off+4])[0])
        if k==6: return ('ptr',struct.unpack('<I',d[off:off+4])[0])
        if k==8: return ('arr',struct.unpack('<I',d[off:off+4])[0])
        if k==7:
            o={'__type':t.full()}
            for (nm,fl,mo,mt) in t.allmembers():
                o[nm]=s.read(mt,off+mo,depth)
            return o
        return ('?',fmt)
    def item_str(s,i):
        if i==0: return None
        t,f,off,cnt=s.items[i]; a=s.data0+off
        return s.d[a:a+cnt].split(b'\0')[0].decode('latin1')
    def item(s,i):
        t,f,off,cnt=s.items[i]; es=t.g('size'); a=s.data0+off
        return [s.read(t,a+j*es) for j in range(cnt)]
if __name__=='__main__':
    tg=Tag(sys.argv[1])
    print(len(tg.items),'items')
    from collections import Counter
    c=Counter((it[0].full() if it[0] else None,it[1]) for it in tg.items)
    for k,v in c.most_common(): print(v,k)
