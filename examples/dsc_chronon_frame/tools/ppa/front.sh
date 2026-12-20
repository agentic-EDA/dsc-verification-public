#!/bin/bash
source "$(dirname "$0")/setup.sh"
top=$1
out="results/${2:-$top}"
mkdir -p "$out"
{
echo "read_slang -j 1 ${params:-} --top $top -Iinput $(sed 's@^@input/@' input/files.f | xargs)"
echo "hierarchy -check -top $top"
echo 'proc; memory_collect; opt_clean'
echo "tee -o $out/base.json stat -json -width"
echo "write_rtlil $out/design.il"
echo "select -list t:\$mem_v2"
} > "$out/front.ys"
measure yosys -m slang -Q -s "$out/front.ys" > "$out/front.log" 2>&1
tail -28 "$out/front.log"
