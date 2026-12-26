"""proftour.py ROMDIR OUT PARTS.. [-p PORT]: the exactness tour's parts under the CPU profiler, a profile kept per scene leg.
OUT/part<k>: the exactness logs, prof.bin and prof.bin.seg*. One process per part."""
import sys,os,time,subprocess
S='/tmp/claude-0/s/351168309468/scratchpad/'; sys.path.insert(0,'/home/user/fish-oot/fishmod/tools'); import exact_check as e
rd,out,part=sys.argv[1],sys.argv[2],int(sys.argv[3]); e.PORT=9400+part+(20 if len(sys.argv)>4 else 0)
sy=e.symbols(rd+'/rom.elf'); d=f'{out}/part{part}'; os.makedirs(d,exist_ok=True)
os.environ.update(ARES_CPUPROF=d+'/prof.bin',ARES_CPUPROF_OVL=f"{sy['gFishmodOvlMap']:x}",ARES_CPUPROF_MARK=f"{sy['gFishmodSweepLeg']:x}")
t=time.time(); ok=e.play(rd+'/rom.z64',sy,out,'s0',8,part,0,int(os.environ.get('MAXSECS','7000'))); print('part',part,ok,round(time.time()-t),'s',flush=True)
