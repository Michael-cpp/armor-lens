import sys,os; sys.path.insert(0,'research')
from tagreader import Tag
def load_armor(path):
    tg=Tag(path)
    def res(v):
        if isinstance(v,tuple) and v[0] in('ptr','arr'):
            if v[1]==0: return [] if v[0]=='arr' else None
            return tg.item(v[1]) if v[0]=='arr' else tg.item(v[1])[0]
        return v
    root=tg.item(1)[0]; c=res(res(root['namedVariants'])[0]['variant'])
    out=[]
    for h in res(c['resourceHandles']):
        h=res(h)
        if h['name']!='Collision Physics Data': continue
        for b in res(res(h['variant'])['bodyCinfos']):
            sh=res(b['shape']); assert sh['__type']=='hknpCompressedMeshShape',sh['__type']
            mt=res(sh['data'])['meshTree']
            dmin=mt['domain']['min']; dmax=mt['domain']['max']
            packed=res(mt['packedVertices']); shared=res(mt['sharedVertices']); svi=res(mt['sharedVerticesIndex'])
            prims=res(mt['primitives']); runs=res(mt['primitiveDataRuns'])
            sc=[(dmax[i]-dmin[i])/((1<<21)-1 if i<2 else (1<<22)-1) for i in range(3)]
            def sv(x): return (dmin[0]+(x&0x1FFFFF)*sc[0], dmin[1]+((x>>21)&0x1FFFFF)*sc[1], dmin[2]+((x>>42)&0x3FFFFF)*sc[2])
            tris=[]
            for s in res(mt['sections']):
                cp=s['codecParms']; npk=s['numPackedVertices']
                def vert(i):
                    if i<npk:
                        v=packed[s['firstPackedVertexIndex']+i]
                        return (cp[0]+(v&0x7FF)*cp[3], cp[1]+((v>>11)&0x7FF)*cp[4], cp[2]+(v>>22)*cp[5])
                    return sv(shared[svi[s['firstSharedVertexIndex']+i-npk]])
                for p in prims[s['firstPrimitiveIndex']:s['firstPrimitiveIndex']+s['numPrimitives']]:
                    if p['indices']==[0xDE,0xAD,0xDE,0xAD]: continue  # deleted primitive
                    a,b2,c2,d=[vert(i) for i in p['indices']]
                    tris.append((a,b2,c2))
                    if p['indices'][2]!=p['indices'][3]: tris.append((a,c2,d))
            assert len(tris)==sh['numTriangles'],(len(tris),sh['numTriangles'])
            out.append((b['name'],tris))
    return out
if __name__=='__main__':
    for p in sys.argv[1:]:
        parts=load_armor(p); vi=1
        o=open(os.path.splitext(p)[0]+'.obj','w')
        for name,tris in parts:
            o.write(f'g {name}\n')
            for t in tris:
                for v in t: o.write('v %f %f %f\n'%v)
                o.write(f'f {vi} {vi+1} {vi+2}\n'); vi+=3
        print(p, len(parts),'bodies', sum(len(t) for _,t in parts),'tris')
