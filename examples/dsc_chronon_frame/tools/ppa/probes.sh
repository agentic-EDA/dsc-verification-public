#!/bin/bash
source "$(dirname "$0")/setup.sh"
export TOP=dsce_top OUT=fixed/dsce_top PERIOD_PS=4000
python3 targeted.py
measure sta -no_splash -no_init -exit "$OUT/probes.tcl" > "$OUT/probes.rpt" 2>&1
python3 targeted.py parse
