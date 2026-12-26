#!/bin/bash
# bx.sh TREE SCRIPT OUTDIR : builds and copies rom+elf
S=/tmp/claude-0/s/351168309468/scratchpad; cd $1 || exit 1; mkdir -p $S/$3
fishmod/build.sh --script $2 --hw --texpack --colpack --meshpack --gcc-all > $S/$3/build.log 2>&1; r=$?
echo "$3 build exit $r"; [ $r = 0 ] || { grep -nE "error:|rror [0-9]" $S/$3/build.log | head -5 | cut -c1-300; exit 1; }
cp fishmod/out/fish-oot-debug-$2-*.z64 $S/$3/rom.z64; cp build/ntsc-1.2/oot-ntsc-1.2.elf $S/$3/rom.elf
