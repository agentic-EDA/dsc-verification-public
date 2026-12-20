#!/bin/bash
source "$(dirname "$0")/setup.sh"
top=$1
part=${2:-$top}
src="results/$part"
out="fixed/$part"
mkdir -p "$out"
libargs=""
for k in SIMPLE INVBUF AO OA SEQ; do for f in lib/*_${k}_*.lib; do libargs="$libargs -liberty $f"; done; done
cat > "$out/abc.constr" <<'EOF'
set_driving_cell BUFx2_ASAP7_75t_R
set_load 10.0
EOF
in="$src/design.il"
if test -s "$src/boundary.il"; then in="$src/boundary.il"; fi
{
if [ "$part" = dsce_top ]; then
echo "read_rtlil $src/pair_tech.il"
echo "read_rtlil $src/part.il"
echo "synth -noshare -noabc -top $top"
echo "flatten; opt -fast"
else
echo "read_rtlil $in"
echo "synth -noshare -noabc -flatten -top $top"
fi
echo "dfflibmap $libargs"
echo "abc -script abc-basic.script -D 4000 -constr $out/abc.constr $libargs"
echo clean
echo "tee -o $out/area.rpt stat $libargs"
echo "tee -o $out/stat.json stat -json $libargs"
echo "write_verilog -noattr -noexpr -nohex -nodec $out/mapped.v"
} > "$out/map.ys"
measure yosys -Q -s "$out/map.ys" > "$out/map.log" 2>&1 || { tail -33 "$out/map.log"; exit 1; }
tail -6 "$out/area.rpt"
