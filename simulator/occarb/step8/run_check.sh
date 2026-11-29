#!/bin/bash
# OCCARB Step 8 checks: BLISS baseline. Run from simulator/ AFTER bash occarb/rebuild.sh:
#   bash occarb/step8/run_check.sh
set -u
source "$(dirname "$0")/../lib.sh"; cd "$SIM"
OUT=occarb/step8/out; rm -rf $OUT; mkdir -p $OUT
CMD="$WL/STREAM/stream_copy 1"; INSTRS=20000000L
absok(){ awk "BEGIN{d=($1-$2)/$2; if(d<0)d=-d; exit !(d<=$3)}"; }
unit(){ g++ -std=c++11 -DRAMULATOR -w -I ramulator $1 -L ramulator -lramulator -Wl,-rpath,"$SIM/ramulator" -o $OUT/$2 2>> $OUT/build.log \
        && $OUT/$2 "$SIM/ramulator-configs/DDR4-occarb.cfg" $OUT 2>/dev/null | grep -E "^(PASS|FAIL|ALL|[0-9]+ FAILED)"; }

# 8a-8e: BLISS unit tests (Ramulator only)
unit occarb/step8/test_bliss.cc test_bliss > $OUT/step8_unit.txt; cat $OUT/step8_unit.txt
grep -q "ALL BLISS TESTS PASSED" $OUT/step8_unit.txt || fail "8 BLISS unit tests (see $OUT/build.log)"

# 8f: regressions
bash occarb/step4/run_check.sh > $OUT/step4.txt 2>&1 && pass "8f Step 4 NIC unit tests" || fail "8f Step 4"
unit occarb/step6/test_sched.cc t6 > $OUT/step6.txt; grep -q "ALL SCHEDULER TESTS PASSED" $OUT/step6.txt && pass "8f Step 6 unit tests" || fail "8f Step 6 unit tests"
unit occarb/step7/test_occarb.cc t7 > $OUT/step7.txt; grep -q "ALL OCCARB TESTS PASSED" $OUT/step7.txt && pass "8f Step 7 unit tests" || fail "8f Step 7 unit tests"
REF1=26459523
bash occarb/step1/run_check.sh > $OUT/step1.txt 2>&1
C1=$(grep -m1 'core cycles' $OUT/step1.txt | awk '{print $4}')
absok $C1 $REF1 0.005 && pass "8f Step 1 within 0.5% ($C1 vs $REF1)" || fail "8f Step 1: $C1 vs $REF1"

# 8g: BLISS in ZSim (1 core, 25 GbE RX+TX)
mk(){ local d=$OUT/$1 pol=$2; shift 2; mkdir -p $d; ram_policy $d $pol
      gen_cfg $d/run.cfg 1 r "$CMD" $INSTRS ramulator-configs/DDR4-occarb.cfg
      while [ $# -gt 0 ]; do nic_set $d/run.cfg $1 $2; shift 2; done
      rc=$(run_dir $d); [ "$rc" = 0 ] && [ -f $d/r.zsim.out ] || fail "run $(basename $d) failed (see $d/zsim.log)"; }
mk off FRFCFS enable false
mk fr  FRFCFS enable true linkGbps 25.0
mk bl  BLISS  enable true linkGbps 25.0
grep -q "src_policy=BLISS" $OUT/bl/zsim.log && grep -q "BLISS: threshold=4 clear_cycles=10000" $OUT/bl/zsim.log \
  && pass "8g BLISS active in Ramulator log" || fail "8g BLISS log lines missing"
BLK=$(rstat $OUT/bl r bliss_blacklistings_0)
[ -n "$BLK" ] && [ "$BLK" -gt 0 ] && pass "8g BLISS blacklists sources in a real run ($BLK blacklistings)" || fail "8g no blacklistings ($BLK)"
[ "$(zstat $OUT/bl r nicRxPktsDropped)" = 0 ] && pass "8g BLISS: zero packet loss (1 core)" || fail "8g BLISS dropped packets"
T0=$(max_cycles $OUT/off r)
for p in fr bl; do printf "     %-3s S=%s  rxDmaLat=%s  underruns=%s\n" $p $(awk "BEGIN{printf \"%.4f\", $(max_cycles $OUT/$p r)/$T0}") \
  $(awk "BEGIN{printf \"%.0f\", $(zstat $OUT/$p r nicRxDmaLat)/$(zstat $OUT/$p r nicRxDmaWrites)}") $(zstat $OUT/$p r nicTxUnderruns); done
exit $FAILED
