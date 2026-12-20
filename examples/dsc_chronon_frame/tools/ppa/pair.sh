#!/bin/bash
source "$(dirname "$0")/setup.sh"
python3 partition.py
d=results/dsce_top
cat > "$d/pair.ys" <<'YS'
read_rtlil results/dsce_top/pair.il
techmap
opt -fast
stat
write_rtlil results/dsce_top/pair_tech.il
YS
yosys -Q -s "$d/pair.ys" > "$d/pair.log" 2>&1 || { tail -10 "$d/pair.log"; exit 1; }
tail -20 "$d/pair.log"
