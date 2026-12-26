"""ideacmp.py ELFA DIRA ELFB DIRB : every idea's functions, cycles in both profiles (all parts added up)"""
import sys,json,struct,bisect,collections,glob,subprocess
S='/tmp/claude-0/s/351168309468/scratchpad/opt/'
def syms(elf):
    r=[]
    for l in subprocess.run(['mips-linux-gnu-nm','-n','--defined-only',elf],capture_output=True,text=True).stdout.splitlines():
        p=l.split()
        if len(p)==3 and p[1] in 'tT' and not p[2].startswith(('$','.L','L8')) and not p[2].startswith('_ovl'): r.append((int(p[0],16)&0xffffffff,p[2]))
    return r
def load(elf,d):
    sy=syms(elf); ad=[a for a,_ in sy]; f=collections.defaultdict(lambda:[0,0,0]); tot=0
    for p in sorted(glob.glob(d+'/part*/prof.bin')):
        b=open(p,'rb').read()
        for pc,n,clk,fi,wb,ic in struct.iter_unpack('<IIQIII',b):
            k=bisect.bisect_right(ad,pc)-1
            if k<0: continue
            e=f[sy[k][1]]; e[0]+=clk/2; tot+=clk/2; e[1]+=n if pc==ad[k] else 0; e[2]+=fi
    return f,tot
if __name__=='__main__':
    A,ta=load(sys.argv[1],sys.argv[2]); B,tb=load(sys.argv[3],sys.argv[4])
    idle=lambda f:f['Idle_ThreadEntry'][0]
    print(f'total {ta/1e6:.0f} -> {tb/1e6:.0f} M; working {(ta-idle(A))/1e6:.1f} -> {(tb-idle(B))/1e6:.1f} M cycles')
    for g in json.load(open(S+'impl.json')):
        for i in g['ideas']:
            fs=[f.split('(')[0].strip() for f in i['functions']]
            a=sum(A[f][0] for f in fs if f in A); b=sum(B[f][0] for f in fs if f in B)
            print(f"{i['id']:3d} {a/1e6:9.2f} {b/1e6:9.2f} {(b-a)/1e6:+8.2f}M  "+' '.join(f"{f}:{A[f][0]/1e6 if f in A else 0:.2f}/{A[f][1] if f in A else 0}>{B[f][0]/1e6 if f in B else 0:.2f}/{B[f][1] if f in B else 0}" for f in fs)[:330])
    d=sorted(((B[f][0] if f in B else 0)-(A[f][0] if f in A else 0),f) for f in set(A)|set(B) if 'Idle' not in f)
    print('most saved',[(f,round(x/1e6,2)) for x,f in d[:40]]); print('most added',[(f,round(x/1e6,2)) for x,f in d[-30:]])
