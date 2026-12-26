#!/bin/bash
# plainall.sh "DIR OUT PORT" ... : PARTS (all) unprofiled, four emulators at a time
S=/tmp/claude-0/s/351168309468/scratchpad
for p in ${PARTS:-1 5 6 2 3 0 4 7}; do for x in "$@"; do (set -- $x; echo "$1 $2 $p $(($3+p))"); done; done | xargs -P 4 -L1 python3 $S/plain.py > /dev/null
