#!/bin/bash
# both.sh OLDDIR OLDOUT NEWDIR NEWOUT JOBS : the profiled tour of two builds, part by part side by side
S=/tmp/claude-0/s/351168309468/scratchpad
for p in 1 5 6 2 3 0 4 7; do [ $1 = - ] || echo "$1 $2 $p"; echo "$3 $4 $p b"; done | xargs -P ${5:-4} -L1 nice python3 $S/proftour.py
rm -f $2/part*/*.lines $4/part*/*.lines
