#!/bin/bash
# proftour.sh ROMDIR OUT JOBS : all eight parts
S=/tmp/claude-0/s/351168309468/scratchpad; export DISPLAY=:190
seq 0 7 | xargs -P ${3:-2} -I{} nice python3 $S/proftour.py $1 $2 {} $4
rm -f $2/part*/*.lines
