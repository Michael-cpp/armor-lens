# minimal z-buffer rasterizer -> PNG, for visual checks. usage: render.py out.png yaw pitch file.obj...
import sys,math,zlib,struct,colorsys
out=sys.argv[1]; yaw=math.radians(float(sys.argv[2])); pitch=math.radians(float(sys.argv[3]))
W,H=900,600
groups=[]
for p in sys.argv[4:]:
    V=[];cur=None
    for l in open(p):
        t=l.split()
        if not t: continue
        if t[0]=='v': V.append(tuple(map(float,t[1:4])))
        elif t[0]=='g': cur=[t[1],[]]; groups.append(cur)
        elif t[0]=='f': cur[1].append(tuple(V[int(x.split('/')[0])-1] for x in t[1:4]))
def rot(v):
    x,y,z=v
    x,z=x*math.cos(yaw)-z*math.sin(yaw), x*math.sin(yaw)+z*math.cos(yaw)
    y,z=y*math.cos(pitch)-z*math.sin(pitch), y*math.sin(pitch)+z*math.cos(pitch)
    return x,y,z
allv=[rot(v) for g in groups for t in g[1] for v in t]
mn=[min(v[i] for v in allv) for i in range(3)]; mx=[max(v[i] for v in allv) for i in range(3)]
s=0.9*min(W/(mx[0]-mn[0]),H/(mx[1]-mn[1])); cx=(mn[0]+mx[0])/2; cy=(mn[1]+mx[1])/2
img=bytearray([30,30,36]*W*H); zb=[1e9]*(W*H)
L=(0.4,0.7,-0.6); ln=math.sqrt(sum(c*c for c in L)); L=tuple(c/ln for c in L)
for gi,(name,tris) in enumerate(groups):
    col=[int(c*255) for c in colorsys.hsv_to_rgb((gi*0.618)%1,0.55,0.95)]
    for t in tris:
        a,b,c=[rot(v) for v in t]
        u=[b[i]-a[i] for i in range(3)]; w=[c[i]-a[i] for i in range(3)]
        n=(u[1]*w[2]-u[2]*w[1],u[2]*w[0]-u[0]*w[2],u[0]*w[1]-u[1]*w[0]); nl=math.sqrt(sum(x*x for x in n)) or 1
        sh=0.25+0.75*abs(sum(n[i]*L[i] for i in range(3))/nl)
        P=[((v[0]-cx)*s+W/2, H/2-(v[1]-cy)*s, v[2]) for v in (a,b,c)]
        x0=max(0,int(min(p[0] for p in P))); x1=min(W-1,int(max(p[0] for p in P))+1)
        y0=max(0,int(min(p[1] for p in P))); y1=min(H-1,int(max(p[1] for p in P))+1)
        (ax,ay,az),(bx,by,bz),(qx,qy,qz)=P
        den=(by-qy)*(ax-qx)+(qx-bx)*(ay-qy)
        if abs(den)<1e-9: continue
        for y in range(y0,y1+1):
            for x in range(x0,x1+1):
                l1=((by-qy)*(x-qx)+(qx-bx)*(y-qy))/den; l2=((qy-ay)*(x-qx)+(ax-qx)*(y-qy))/den; l3=1-l1-l2
                if l1<0 or l2<0 or l3<0: continue
                z=l1*az+l2*bz+l3*qz; k=y*W+x
                if z<zb[k]: zb[k]=z; img[k*3:k*3+3]=bytes(int(c*sh) for c in col)
raw=b''.join(b'\0'+bytes(img[y*W*3:(y+1)*W*3]) for y in range(H))
def ch(t,d): return struct.pack('>I',len(d))+t+d+struct.pack('>I',zlib.crc32(t+d)&0xffffffff)
open(out,'wb').write(b'\x89PNG\r\n\x1a\n'+ch(b'IHDR',struct.pack('>IIBBBBB',W,H,8,2,0,0,0))+ch(b'IDAT',zlib.compress(raw))+ch(b'IEND',b''))
print('ok',len(groups))
