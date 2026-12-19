import sys; sys.path.insert(0,'research')
from tagreader import Tag
tg=Tag(sys.argv[1])
def res(v):
    if isinstance(v,tuple) and v[0] in('ptr','arr'):
        if v[1]==0: return None
        return tg.item(v[1]) if v[0]=='arr' else tg.item(v[1])[0]
    return v
root=tg.item(1)[0]
for nv in res(root['namedVariants']): print(nv)
for nv in res(root['namedVariants']):
    c=res(nv['variant'])
    print('container', c['name'] if 'name' in c else '')
    for h in res(c['resourceHandles']):
        h=res(h); print(' handle', h['name'], h['variant'])
        obj=res(h['variant'])
        print('   ', obj['__type'])
        if obj['__type']=='hknpPhysicsSystemData':
            print('    materials',len(res(obj['materials']) or []),'bodies',len(res(obj['bodyCinfos']) or []), obj['name'])
            for b in res(obj['bodyCinfos']):
                sh=res(b['shape'])
                print('     body',b['name'],'mat',b['materialId'],'pos',[round(x,3) for x in b['position']['vec'] ] if isinstance(b['position'],dict) else b['position'],'shape',sh['__type'], 'type',sh['type'])
                if sh['__type']=='hknpCompoundShape':
                    inst=res(sh['instances']['elements']) if isinstance(sh['instances'],dict) else None
                    print('       instances', len(inst), 'numAllocated',sh['instances']['numAllocated'])
                    from collections import Counter
                    print('       ', Counter(res(i['shape'])['__type'] for i in inst))
                    print('       shapeTags', sorted(Counter(i['shapeTag'] for i in inst).items())[:40])
                    print('       sample inst', {k:v for k,v in inst[0].items() if k!='shape'})
        elif obj['__type']=='HKBodyFlagsData':
            for f in res(obj['flags_']): print('    ',f)
