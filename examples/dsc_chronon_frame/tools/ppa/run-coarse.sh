#!/bin/bash
source "$(dirname "$0")/setup.sh"
out=results/"$1"
cat > "$out/coarse.ys" <<EOF
read_rtlil $out/design.il
opt -full -fast
wreduce
opt -full
tee -o $out/reduced.json stat -json -width
write_rtlil $out/reduced.il
EOF
measure yosys -Q -s "$out/coarse.ys" > "$out/coarse.log" 2>&1
tail -19 "$out/coarse.log"|head -6
