# BigWorld packed XML -> text XML
import struct,sys,base64
def parse(d):
    assert struct.unpack('<I',d[:4])[0]==0x62a14e45, 'not packed xml'
    p=5; names=[]
    while True:
        e=d.index(b'\0',p); s=d[p:e].decode('latin1'); p=e+1
        if not s: break
        names.append(s)
    def elem(p):
        n=struct.unpack('<H',d[p:p+2])[0]; p+=2
        self_desc=struct.unpack('<I',d[p:p+4])[0]; p+=4
        ch=[]
        for _ in range(n):
            ni,desc=struct.unpack('<HI',d[p:p+6]); p+=6; ch.append((names[ni],desc))
        base=p; prev=0
        def val(typ,a,b):
            raw=d[base+a:base+b]
            if typ==0: return elem(base+a)[0]
            if typ==1: return raw.decode('latin1')
            if typ==2: return str(int.from_bytes(raw,'little',signed=True)) if raw else '0'
            if typ==3: return ' '.join('%g'%x for x in struct.unpack('<%df'%(len(raw)//4),raw))
            if typ==4: return 'true' if raw and raw[0] else 'false'
            if typ==5: return base64.b64encode(raw).decode()
            return '?'
        end=self_desc&0x0fffffff; node={'text':val(self_desc>>28,0,end) if self_desc>>28!=0 else '', 'ch':[]}
        prev=end
        for nm,desc in ch:
            e=desc&0x0fffffff; typ=(desc>>28)&7
            v=val(typ,prev,e)
            node['ch'].append((nm,v)); prev=e
        return node,base+prev
    return elem(p)[0]
def toxml(node,name='root',ind=0):
    pad='  '*ind
    if isinstance(node,str): return f'{pad}<{name}>{node}</{name}>\n'
    if not node['ch']: return f"{pad}<{name}>{node['text']}</{name}>\n"
    s=f"{pad}<{name}>{node['text']}\n"
    for nm,v in node['ch']: s+=toxml(v,nm,ind+1)
    return s+f'{pad}</{name}>\n'
if __name__=='__main__':
    print(toxml(parse(open(sys.argv[1],'rb').read())))
