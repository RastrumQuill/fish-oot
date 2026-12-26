import sys,struct,glob,bisect; S='/tmp/claude-0/s/351168309468/scratchpad/'; sys.path.insert(0,S); import ideacmp as c
def agg(elf,d,names):
    sy=c.syms(elf); ad=[a for a,_ in sy]; r={}
    for p in glob.glob(d+'/part*/prof.bin'):
        for pc,n,clk,fi,wb,ic in struct.iter_unpack('<IIQIII',open(p,'rb').read()):
            k=bisect.bisect_right(ad,pc)-1
            if k>=0 and sy[k][1] in names:
                e=r.setdefault(sy[k][1],[0]*6+[sy[k][0]]); e[0]+=n if pc==ad[k] else 0; e[1]+=n; e[2]+=clk/2; e[3]+=fi; e[4]+=wb; e[5]+=ic
    for k,e in r.items(): n=max(e[0],1); print(f"{k:34s} at {e[6]:#x} calls {e[0]} | a call: instr {e[1]/n:.0f} cycles {e[2]/n:.0f} data fills {e[3]/n:.2f} code fills {e[5]/n:.2f}")
if __name__=='__main__':
    for elf,d in zip(sys.argv[1:5:2],sys.argv[2:5:2]): agg(elf,d,set(sys.argv[5:])); print()
