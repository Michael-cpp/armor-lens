import sys; sys.path.insert(0,'research')
from tagreader import Tag
tg=Tag(sys.argv[1])
def res(v):
    if isinstance(v,tuple) and v[0] in('ptr','arr'):
        if v[1]==0: return [] if v[0]=='arr' else None
        return tg.item(v[1]) if v[0]=='arr' else tg.item(v[1])[0]
    return v
root=tg.item(1)[0]
c=res(res(root['namedVariants'])[0]['variant'])
for h in res(c['resourceHandles']):
    h=res(h)
    if h['name']!='Collision Physics Data': continue
    psd=res(h['variant'])
    for b in res(psd['bodyCinfos'])[:2]:
        sh=res(b['shape'])
        print(b['name'], {k:v for k,v in sh.items() if k not in('data',)})
        dat=res(sh['data']); mt=dat['meshTree']
        print(' meshTree keys',list(mt.keys()))
        print(' domain',mt['domain'])
        for k in ('nodes','sections','primitives','sharedVerticesIndex','packedVertices','sharedVertices','primitiveDataRuns'):
            print(' ',k,len(res(mt[k])))
        print('  numPrimitiveKeys',mt['numPrimitiveKeys'],mt['bitsPerKey'],mt['maxKeyValue'],mt['primitiveStoresIsFlatConvex'])
        for s in res(mt['sections'])[:3]: print('  sec',{k:v for k,v in s.items() if k!='nodes'})
        print('  prims',[p['indices'] for p in res(mt['primitives'])[:10]])
        print('  runs',[(r['value'],r['index'],r['count']) for r in res(mt['primitiveDataRuns'])[:10]])
        print('  packed',[hex(x) for x in res(mt['packedVertices'])[:6]])
        print('  shared',[hex(x) for x in res(mt['sharedVertices'])[:6]], res(mt['sharedVerticesIndex'])[:10])
