#!/bin/bash
source "$(dirname "$0")/setup.sh"
export TOP="$1" OUT="results/$1" PERIOD_PS="${2:-4000}"
export OUT="${3:-$OUT}"
measure sta -no_splash -no_init -exit report.tcl > "$OUT/timing.rpt" 2>&1
grep -E 'CONSTRAINT_CHECK|worst slack|^tns |Total |POWER_COMPLETE|^Error' "$OUT/timing.rpt" | head -10
grep -q POWER_COMPLETE "$OUT/timing.rpt"
! grep -q '^Error' "$OUT/timing.rpt"
