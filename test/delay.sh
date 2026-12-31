#!/bin/bash
# delay.sh <shader folder> <simulation ms>,<drawing ms> <label> [ini lines]: how old is the mouse movement with frame generation?
cd "$(dirname "$0")"; INI="framegen=${TIMES:-2}\n$4" FG=files bash run.sh $1 8 $3 STAND_IN_VISIBLE=1 STAND_IN_IRREGULAR=1 STAND_IN_FRAMES=${FRAMES:-450} STAND_IN_THREADS=$2 > /tmp/delay_$3.txt
echo "$3 $2: $(grep -oE "mouse age[^|]*|real fps [0-9]*" /tmp/delay_$3.txt | tr '\n' ' ') $(grep -E "ms from reading|per real" ../build/test/case_$3/primal_dlaa/dlaa.log | tail -2 | tr '\n' ' ')"
