import sys,os,re,struct,subprocess,tempfile,time
S='/tmp/claude-0/s/351168309468/scratchpad/'; H='/home/user/fish-oot/fishmod/tools/'; sys.path.insert(0,H); import exact_check as e
rom,elf,ref,out,port,adult=sys.argv[1],sys.argv[2],sys.argv[3],sys.argv[4],int(sys.argv[5]),int(sys.argv[6])
P=[(-649,-1283,3121),(-1324,-1300,3580)][int(sys.argv[7]) if len(sys.argv)>7 else 0]
sy=e.symbols(elf)
def off(*q):
    o=subprocess.run(['gdb-multiarch','-q','-batch']+[x for c in q for x in('-ex','p/x (int)('+c+')')]+[ref],capture_output=True,text=True).stdout
    return [int(x,16) for x in re.findall(r'= (0x[0-9a-f]+)',o)]
play=['nextEntranceIndex','transitionTrigger','transitionType','linkAgeOnLoad','actorCtx.actorLists','sceneId']
sav=['save.dayTime','skyboxTime','gameMode','nextCutsceneIndex','save.cutsceneIndex','save.linkAge','save.info.playerData.health','save.info.playerData.healthCapacity']
PO=dict(zip(play,off(*['&((PlayState*)0)->'+x for x in play]))); SO=dict(zip(sav,off(*['&((SaveContext*)0)->'+x for x in sav])))
pos,ln,sz=off('&((Actor*)0)->world.pos','sizeof(((PlayState*)0)->actorCtx.actorLists[0])','&((Actor*)0)->next')
print(PO,SO,pos,ln,sz)
conf=open(H+'ares_debug.bml').read(); conf=re.sub(r'(?m)^(\s*Port:\s*)9123',rf'\g<1>{port}',conf); o=[];sec=''
for l in conf.splitlines():
    if l and not l[0].isspace(): sec=l.strip()
    if sec in('Video','Audio'): l=re.sub(r'^  Driver: .*','  Driver: None',l)
    if sec=='Audio': l=re.sub(r'^  Blocking: .*','  Blocking: false',l)
    o.append(l)
cfg=tempfile.NamedTemporaryFile('w',suffix='.bml',delete=False); cfg.write('\n'.join(o)+'\n'); cfg.close()
def gdb(*c):
    return subprocess.run(['gdb-multiarch','-q','-batch','-ex','set architecture mips:4000','-ex','set endian big','-ex',f'target remote 127.0.0.1:{port}']+[x for y in c for x in('-ex',y)],capture_output=True,text=True,timeout=20).stdout
os.makedirs(out,exist_ok=True); p=subprocess.Popen([e.ARES,'--settings-file',cfg.name,'--system','Nintendo 64','--no-file-prompt',rom],stdout=open(out+'/log','w'),stderr=subprocess.STDOUT,env=dict(os.environ,ARES_NORDP='1'))
try:
    time.sleep(25)
    s=sy['gSaveContext']; h=lambda t,a,v:f'set *({t}*){a:#x}={v}'
    r=gdb(f"break *{sy['Play_Main']:#x}",'continue','printf "play %x\\n",(unsigned)$a0',
      h('short',s+SO['save.dayTime'],-0x8000),h('short',s+SO['skyboxTime'],-0x8000),h('int',s+SO['gameMode'],0),h('int',s+SO['save.cutsceneIndex'],0),h('short',s+SO['save.info.playerData.health'],0x140),h('short',s+SO['save.info.playerData.healthCapacity'],0x140),h('short',s+SO['nextCutsceneIndex'],0xffef-65536),
      'set $p=(unsigned)$a0',f"set *(short*)($p+{PO['nextEntranceIndex']})=0x102",f"set *(char*)($p+{PO['linkAgeOnLoad']})={0 if adult else 1}",f"set *(char*)($p+{PO['transitionType']})=2",f"set *(char*)($p+{PO['transitionTrigger']})=20",'delete','detach')
    m=re.search(r'play ([0-9a-f]+)',r); print(r[-300:] if not m else m[0]); pl=int(m[1],16)
    time.sleep(12)
    def cur():
        global pl
        try: r=gdb(f"break *{sy['Play_Main']:#x}",'continue','printf "play %x\\n",(unsigned)$a0','delete','detach')
        except Exception: r=''
        m=re.search(r'play ([0-9a-f]+)',r)
        if m: pl=int(m[1],16)
        print('now',m and m[0],flush=True)
        if not m: print(gdb('printf "pc %x ra %x\\n",$pc,$ra','x/6i $pc','detach')[-400:])
    for k in range(5):
        cur()
        if k<4: # keep Link at the shore
            a=pl+PO['actorCtx.actorLists']+2*ln+4
            gdb(f'set $q=*(unsigned*){a:#x}',*[f'set *(float*)($q+{pos+4*i})={v}' for i,v in enumerate(P)],'detach')
        time.sleep(8)
        f=out+f'/ram.bin'; gdb(f'dump binary memory {f} 0x80000000 0x80800000','detach'); R=open(f,'rb').read(); W=lambda a:struct.unpack_from('>I',R,a&0x7fffff)[0]
        ar=sy['sZeldaArena']; n=W(ar); fr=[];us=0;cnt=0; big=[]
        while n and cnt<9000:
            free=struct.unpack_from('>h',R,(n+2)&0x7fffff)[0]; z=W(n+4); cnt+=1
            if free: fr.append(z)
            else: us+=z; big.append(z)
            n=W(n+8)
        ids={}
        for c in range(12):
            a=W(pl+PO['actorCtx.actorLists']+c*ln+4); g=0
            while a and g<900: i=struct.unpack_from('>h',R,a&0x7fffff)[0]; ids[i]=ids.get(i,0)+1; a=W(a+sz); g+=1
        q=W(pl+PO['actorCtx.actorLists']+2*ln+4)
        print('scene',hex(struct.unpack_from('>h',R,(pl+PO['sceneId'])&0x7fffff)[0]),'link',['%.0f'%x for x in struct.unpack_from('>3f',R,(q+pos)&0x7fffff)] if q else None,'arena size',W(ar+8)>>10,'KB used',us>>10,'free',sum(fr)>>10,'largest free',max(fr or[0]),'failures',R[(ar+12)&0x7fffff],'top',sorted(big)[-7:],'actors',sum(ids.values()),'most',sorted(ids.items(),key=lambda t:-t[1])[:4],flush=True)
finally: p.kill(); p.wait(); os.remove(cfg.name)
