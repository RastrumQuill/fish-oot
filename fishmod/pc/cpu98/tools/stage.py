"""stage.py list TREE                       : the stages, their legs, and what each of 8 parts holds (over 7200: won't play)
stage.py play DIR OUT NAME|LEG PORT [prof] : plays one stage alone (DIR: rom.z64, rom.elf), logs in OUT/part<n>, n its number over all
                                             the lists (dif.py reads parts 0-7 only: stage.py cmp reads any); prof: under the profiler
stage.py part DIR OUT PART PORT [prof]     : one of 8 parts, as plain.py / proftour.py, and each stage's heap at its fullest
stage.py cmp OUTA OUTB [TREE]              : both runs' parts, stage by stage: frames that differ in gfx, col, state, aud
TREE defaults to wt_opt, and must be what DIR was built from (list, play)."""
import sys,os,re,glob,struct,json
S='/tmp/claude-0/s/351168309468/scratchpad/'
def stages(tree):
    r=[]
    for base,f in((0x100,'fish'),(0x200,'boss'),(0x300,'actors')):
        s=re.sub(r'//.*|/\*[\s\S]*?\*/','',open(f'{tree}/src/code/fishmod_debug_stages_{f}.inc.c').read()); s=s[s.index('const FishmodStage sStages'):]
        n=re.findall(r'\.name\s*=\s*"([^"]*)"',s); fr=[int(x,0) for x in re.findall(r'\.frames\s*=\s*(\w+)\s*,',s)]
        assert len(n)==len(fr),(f,'names',len(n),'frames',len(fr),'(write .frames as a plain number)')
        r+=[(base+i,a,b) for i,(a,b) in enumerate(zip(n,fr))]
    return r
def ld(d,n,w):
    b=open(f'{d}/{n}.bin','rb').read(); return [struct.unpack_from(f'>{w}I',b,i) for i in range(0,len(b)-4*w+1,4*w)]
def run(rd,out,i,parts,port,prof):
    fr=sum(f+2 for _,_,f in stages(S+'wt_opt')[i::parts]); secs=(200+fr//5)*(3 if prof else 1) # (a crash or a hang: given up after this)
    sys.path.insert(0,'/home/user/fish-oot/fishmod/tools'); import exact_check as e
    e.LOGS['mem']=('gFishmodStageMem','gFishmodStageMemCount',4); e.PORT=int(port); sy=e.symbols(rd+'/rom.elf'); d=f'{out}/part{i}'; os.makedirs(d,exist_ok=True)
    if prof: os.environ.update(ARES_CPUPROF=d+'/prof.bin',ARES_CPUPROF_OVL=f"{sy['gFishmodOvlMap']:x}",ARES_CPUPROF_MARK=f"{sy['gFishmodSweepLeg']:x}")
    ok=e.play(rd+'/rom.z64',sy,out,'s0',parts,i,0,secs); nm={l:n for l,n,_ in stages(S+'wt_opt')}
    st=ld(d,'state',4)
    if not ok: print('  STOPPED OR HUNG in leg',hex(st[-1][2]) if st else '(before the first frame)','frame',sum(1 for r in st if r[2]==st[-1][2]) if st else 0)
    for l,f,m,n in ld(d,'mem',4): print(f"  {l:#x} {nm.get(l,'-')}: play heap at its fullest {f} bytes free, largest block {m}"+('  TOO FULL: what spawns depends on the build' if m<20000 else ''))
def main():
    c=sys.argv[1]
    if c=='list':
        st=stages(sys.argv[2] if len(sys.argv)>2 else S+'wt_opt')
        for i,(l,n,f) in enumerate(st): print(f'{i:3d} leg {l} ({l:#x}) part {i%8} {f:5d} frames {n}')
        for p in range(8):
            t=60+sum(f+2 for _,_,f in st[p::8]); print(f'part {p}: {t} of 7200 frames'+('  TOO LONG: it will not play' if t>7200 else ''))
    elif c=='play':
        rd,out,who,port=sys.argv[2:6]; st=stages(S+'wt_opt'); i=[k for k,(l,n,f) in enumerate(st) if who in(n,str(l),hex(l))][0]
        run(rd,out,i,255,port,'prof' in sys.argv[6:])
    elif c=='part': run(sys.argv[2],sys.argv[3],int(sys.argv[4]),8,sys.argv[5],'prof' in sys.argv[6:])
    elif c=='cmp':
        A,B=sys.argv[2:4]; nm={l:n for l,n,_ in stages(sys.argv[4] if len(sys.argv)>4 else S+'wt_opt')}; bad=0
        for a in sorted(glob.glob(A+'/part*'),key=lambda p:int(p.rsplit('part',1)[1])):
            b=B+'/'+os.path.basename(a)
            if not os.path.exists(b+'/state.bin'): print(a,'only in',A); bad=1; continue
            sa,sb=ld(a,'state',4),ld(b,'state',4); end=min([i for i,r in enumerate(sa) if r[2]>=0xffff][:1]+[len(sa)])
            if 0xffff not in{r[2] for r in sa} or 0xffff not in{r[2] for r in sb}: print(a,'DID NOT REACH ITS END'); bad=1
            legs={}
            for i in range(end): legs.setdefault(sa[i][2],[]).append(i)
            logs={n:(ld(a,n,w),ld(b,n,w)) for n,w in(('gfx',9),('col',8),('state',4),('aud',4))}
            for l,ix in legs.items():
                o=[]
                for n,(x,y) in logs.items():
                    js=[j for i in ix for j in((3*i,3*i+1,3*i+2) if n=='aud' else (i,)) ]
                    if n=='col': x,y=[r[:7] for r in x],[r[:7] for r in y]
                    df=[j for j in js if j>=len(x) or j>=len(y) or x[j]!=y[j]]
                    o.append(f'{n} {len(df)}'+(f' (from frame {(df[0]//3 if n=="aud" else df[0])-ix[0]})' if df else '')); bad|=bool(df)
                print(f"{os.path.basename(a)} leg {l:#x} {nm.get(l,'-')}: {len(ix)} frames | "+', '.join(o))
        print('DIFFERENT' if bad else 'SAME'); sys.exit(bad)
if __name__=='__main__': main()
