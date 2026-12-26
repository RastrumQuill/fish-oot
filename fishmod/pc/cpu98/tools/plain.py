import sys; S='/tmp/claude-0/s/351168309468/scratchpad/'; sys.path.insert(0,'/home/user/fish-oot/fishmod/tools'); import exact_check as e
rd,out,part,port=sys.argv[1],sys.argv[2],int(sys.argv[3]),int(sys.argv[4]); e.PORT=port
e.play(rd+'/rom.z64',e.symbols(rd+'/rom.elf'),out,'s0',8,part,0,3000)
