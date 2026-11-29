#!/bin/bash
# OCCARB Step 9 checks: FL training workloads (DNN, RNN, LSTM, GRU). Run from simulator/:
#   bash occarb/step9/run_check.sh
set -u
source "$(dirname "$0")/../lib.sh"; cd "$SIM"
OUT=occarb/step9/out; rm -rf $OUT; mkdir -p $OUT
FL="$SIM/occarb/workloads/fltrain/fltrain"
MODELS="dnn rnn lstm gru"

# 9a/9b: build + native gradient checks and convergence tests
bash occarb/workloads/fltrain/build.sh > $OUT/build.txt 2>&1 && pass "9- workloads build" || { fail "9- build (see $OUT/build.txt)"; cat $OUT/build.txt; exit 1; }
OMP_NUM_THREADS=4 $FL check | tee $OUT/check.txt | grep -E "^(PASS|FAIL|ALL|[0-9]+ FAILED)"
grep -q "ALL FLTRAIN TESTS PASSED" $OUT/check.txt || FAILED=1
objdump -d $FL | grep -qE "\bymm|vfmadd" && fail "9- binary contains AVX (Pin 2.14 may not run it)" || pass "9- binary is SSE-only (no AVX)"

# 9c: footprints exceed the 8 MB L3 (weights + gradients)
for m in $MODELS; do
  MB=$(OMP_NUM_THREADS=1 $FL info $m | sed -E 's/.*params=([0-9.]+) MB.*/\1/')
  awk "BEGIN{exit !(2*$MB > 8)}" && pass "9c $m: weights+grads $(awk "BEGIN{print 2*$MB}") MB > 8 MB L3" || fail "9c $m footprint $MB MB"
done

# 9d: ZSim, ROI = exactly 1 training iteration (after 1 warm-up iteration), no NIC, Table II system
run1(){ local d=$OUT/$1 cores=$2 m=$3; mkdir -p $d
  gen_cfg $d/run.cfg $cores r "$FL $m iters=1 warmup=1" 100000000000L ramulator-configs/DDR4-occarb.cfg
  run_dir $d >/dev/null; }
row(){ local d=$OUT/$1; local T=$(max_cycles $d r) I=$(grep -E '^\s+instrs:' $d/r.zsim.out | awk '{s+=$2}END{print s}')
  local R=$(rstat $d r read_requests) W=$(rstat $d r write_requests)
  printf "     %-10s cycles=%-10s instrs=%-11s DRAM=%5.2f GB/s  rowhit=%s\n" $1 $T $I \
    $(awk "BEGIN{print ($R+$W)*64/($T/2.4e9)/1e9}") $(awk "BEGIN{h=$(rstat $d r row_hits); printf \"%.2f\", h/($R+$W)}"); }
for m in $MODELS; do
  run1 ${m}_1c 1 $m
  grep -q "ROI begin" $OUT/${m}_1c/zsim.log && grep -q "ROI iteration(s) done" $OUT/${m}_1c/zsim.log \
    && [ "$(max_cycles $OUT/${m}_1c r)" -gt 0 ] && pass "9d $m: 1-core ZSim run, ROI = 1 iteration completed" || fail "9d $m 1-core run (see $OUT/${m}_1c/zsim.log)"
  row ${m}_1c
done

# 9e: 4 cores, 2 repeats each: memory intensity and run-to-run spread
for m in $MODELS; do
  for i in 1 2; do run1 ${m}_4c_$i 4 $m; row ${m}_4c_$i; done
  A=$(max_cycles $OUT/${m}_4c_1 r); B=$(max_cycles $OUT/${m}_4c_2 r)
  [ "$A" -gt 0 ] && [ "$B" -gt 0 ] && pass "9e $m: 4-core runs complete (spread $(awk "BEGIN{d=($B-$A)/$A*100; if(d<0)d=-d; printf \"%.2f\", d}")%)" || fail "9e $m 4-core runs"
done
exit $FAILED
