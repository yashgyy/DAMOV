#!/bin/bash
# BLISS in the Step 7 stress configuration (4 cores STREAM, 25 GbE RX+TX), to add a row to the Step 7 table.
# Run from simulator/:  bash occarb/step8/stress_bliss.sh [REPEATS] [BUF_KB]
set -u
source "$(dirname "$0")/../lib.sh"; cd "$SIM"
REP=${1:-3}; BUF=${2:-256}
OUT=occarb/step8/stress_out; rm -rf $OUT; mkdir -p $OUT
mk(){ local d=$OUT/$1 pol=$2; shift 2; mkdir -p $d; ram_policy $d $pol
      gen_cfg $d/run.cfg 4 r "$WL/STREAM/stream_copy 4" 40000000L ramulator-configs/DDR4-occarb.cfg
      while [ $# -gt 0 ]; do nic_set $d/run.cfg $1 $2; shift 2; done
      run_dir $d >/dev/null; }
for i in $(seq 1 $REP); do echo "repeat $i/$REP ..."; mk off_$i FRFCFS enable false; mk bl_$i BLISS enable true linkGbps 25.0 bufKB $BUF; done
T0=$(for i in $(seq 1 $REP); do max_cycles $OUT/off_$i r; done | awk '{s+=$1}END{print s/NR}')
S=$(for i in $(seq 1 $REP); do echo "$(max_cycles $OUT/bl_$i r) $T0"; done | awk '{v=$1/$2; s+=v; if(NR==1||v<mn)mn=v; if(v>mx)mx=v}END{printf "%.4f [%.4f,%.4f]", s/NR, mn, mx}')
L=$(for i in $(seq 1 $REP); do echo "$(zstat $OUT/bl_$i r nicRxPktsDropped) $(zstat $OUT/bl_$i r nicRxPktsArrived)"; done | awk '{d+=$1; a+=$2}END{printf "%.4f", d/a}')
U=$(for i in $(seq 1 $REP); do zstat $OUT/bl_$i r nicTxUnderruns; done | awk '{s+=$1}END{print s}')
B=$(for i in $(seq 1 $REP); do rstat $OUT/bl_$i r bliss_blacklistings_0; done | awk '{s+=$1}END{print s/NR}')
echo "T_alone (mean of $REP) = $T0;  buffer = $BUF KB, 25 GbE RX+TX, STREAM x4"
printf "%-9s %-22s %-10s %-10s %-14s\n" policy "S mean [min,max]" "loss" "underruns" "blacklist/run"
printf "%-9s %-22s %-10s %-10s %-14s\n" bliss "$S" $L $U $B
