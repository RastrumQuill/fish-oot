import struct,sys,glob
def ld(d,n,w):
    b=open(f'{d}/{n}.bin','rb').read(); return [struct.unpack_from(f'>{w}I',b,i) for i in range(0,len(b)-4*w+1,4*w)]
A,B=sys.argv[1:3]
for p in range(8):
    a,b=f'{A}/part{p}',f'{B}/part{p}'
    try: st,sb=ld(a,'state',4),ld(b,'state',4)
    except FileNotFoundError: continue
    e=min([i for i,r in enumerate(st) if r[2]>=0xfffe][:1]+[len(st)]); o=[]
    for n,w in(('gfx',9),('col',8),('state',4),('aud',4)):
        x,y=ld(a,n,w),ld(b,n,w); m=e*3 if n=='aud' else e; d=[i for i in range(min(m,len(x),len(y))) if x[i]!=y[i]]
        cols=sorted({k for i in d for k in range(w) if x[i][k]!=y[i][k]})
        o.append(f"{n} {len(d)}/{m}"+(f" words {cols} "+str([(i,hex(st[i//(3 if n=='aud' else 1)][2])) for i in d[:10]]) if d else ''))
    print('part',p,' | '.join(o))
