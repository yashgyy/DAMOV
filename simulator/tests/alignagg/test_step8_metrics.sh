#!/bin/bash
# Step 8 unit tests: scripts/alignagg_metrics.sh on fabricated stats with known answers.
# usage (from simulator/): bash tests/alignagg/test_step8_metrics.sh
set -u
SIM="$(cd "$(dirname "$0")/../.." && pwd)"
GEN="$SIM/scripts/alignagg_configs.sh"
MET="$SIM/scripts/alignagg_metrics.sh"
TMP="$(mktemp -d "${TMPDIR:-/tmp}/alignagg_step8_XXXXXX")"
trap 'rm -rf "$TMP"' EXIT
PASS=0; FAIL=0
CHECK() { if [ "$1" = 0 ]; then PASS=$((PASS + 1)); else FAIL=$((FAIL + 1)); echo "   FAIL: $2"; fi; }
near() { awk -v a="$1" -v b="$2" 'BEGIN { d = a - b; if (d < 0) d = -d; exit !(d <= 1e-6 * (b < 0 ? -b : b) + 1e-9) }'; }

bash "$GEN" --root "$TMP" --tag t --models tiny --clients 8 --variants dense,sparse1 --cores 1,4 \
     --fedavg /x/fedavg > /dev/null
M="$TMP/config_files/t/manifest.csv"

# Fabricated results. Cycles per core are given per run; the zsim.out has an
# earlier partial dump that must be ignored.
# zsim_out STATS "c0 c1 ..." "i0 i1 ..."
zsim_out() {
    local f="$TMP/$1.zsim.out" k=0
    local -a ins=($3)
    {
        echo "# zsim stats"; echo "==="
        echo "root: # Stats"; echo " ooo: # Core stats"
        echo "  ooo-0: # Core stats"; echo "   cycles: 5 # x"; echo "   instrs: 7 # x"
        echo "==="
        echo "root: # Stats"; echo " ooo: # Core stats"
        for c in $2; do
            echo "  ooo-$k: # Core stats"; echo "   cycles: $c # x"; echo "   cCycles: 999999999 # x"
            echo "   instrs: ${ins[$k]} # x"; echo "   approxInstrs: 123 # x"; k=$((k + 1))
        done
        echo "==="
    } > "$f"
}
# ram_stats STATS reads writes [remote frac delay penalty]
ram_stats() {
    local f="$TMP/$1.ramulator.stats"
    {
        printf "ramulator.read_requests %s # x\n 0 %s\n" "$2" "$2"
        printf "ramulator.write_requests %s # x\n 0 %s\n" "$3" "$3"
        if [ $# -gt 3 ]; then
            printf "ramulator.remote_vault_requests %s # x\n" "$4"
            printf "ramulator.remote_vault_fraction %s # x\n" "$5"
            printf "ramulator.network_delay_cycles %s # x\n" "$6"
            printf "ramulator.remote_penalty_ns_avg %s # x\n" "$7"
        fi
    } > "$f"
}
st() { echo "zsim_stats/t/$1/$2/tiny_K8_$3"; }

for v in dense sparse1; do
    # host, 1 core: 2,400,000 cycles = 1 ms
    zsim_out "$(st host 1 $v)" "2400000" "1000"
    ram_stats "$(st host 1 $v)" 900 100
    zsim_out "$(st host 4 $v)" "1200000 1000000 600000 900000" "10 20 30 40"
    ram_stats "$(st host 4 $v)" 900 100
    zsim_out "$(st host_pref 1 $v)" "1200000" "1000"
    ram_stats "$(st host_pref 1 $v)" 900 100
    zsim_out "$(st host_pref 4 $v)" "600000 600000 600000 600000" "1 1 1 1"
    ram_stats "$(st host_pref 4 $v)" 900 100
    # NDP: 1000 requests, 960 remote; delay 6*hops for 800 reads + 5*hops for 200 writes
    zsim_out "$(st ndp_cm 1 $v)" "4800000" "2000"
    ram_stats "$(st ndp_cm 1 $v)" 800 200 960 0.96 5800 18.5
    zsim_out "$(st ndp_cm 4 $v)" "800000 800000 800000 800000" "500 500 500 500"
    ram_stats "$(st ndp_cm 4 $v)" 800 200 960 0.96 5800 18.5
    zsim_out "$(st ndp_aa 1 $v)" "4800000" "2000"
    ram_stats "$(st ndp_aa 1 $v)" 800 200 960 0.96 5800 18.5
    zsim_out "$(st ndp_aa 4 $v)" "300000 300000 300000 300000" "500 500 500 500"
    ram_stats "$(st ndp_aa 4 $v)" 800 200 0 0.0 0 0
done

out=$(E_INSTR_HOST=100 E_INSTR_NDP=50 E_ARRAY_BIT=2 E_OFFCHIP_BIT=15 E_TSV_BIT=1 E_HOP_BIT=0.5 \
      bash "$MET" "$M" "$TMP" 2>&1); rc=$?
R="$TMP/config_files/t/results.csv"
col() {  # col DESIGN CORES VARIANT COLUMN-NAME
    awk -F, -v d="$1" -v c="$2" -v v="$3" -v name="$4" '
        NR == 1 { for (i = 1; i <= NF; i++) h[$i] = i; next }
        $1 == d && $2 == c && $5 == v { print $(h[name]) }' "$R"
}

echo "T1 output"
CHECK $([ "$rc" = 0 ] && [ -f "$R" ]; echo $?) "metrics failed (rc $rc): $out"
CHECK $([ "$(tail -n +2 "$R" | wc -l)" = 16 ]; echo $?) "expected 16 result rows"

echo "T2 cycles from the last dump, largest core; instructions summed"
CHECK $([ "$(col host 4 dense cycles)" = 1200000 ]; echo $?) "host/4 cycles $(col host 4 dense cycles), expected 1200000"
CHECK $([ "$(col host 4 dense instrs)" = 100 ]; echo $?) "host/4 instrs $(col host 4 dense instrs), expected 100 (not 7, not approxInstrs)"
near "$(col host 1 dense time_ms)" 1; CHECK $? "host/1 time $(col host 1 dense time_ms), expected 1 ms"

echo "T3 speedup over the 1-core host of the same model, K and variant"
near "$(col host 1 dense speedup)" 1;   CHECK $? "host/1 speedup should be 1"
near "$(col host 4 dense speedup)" 2;   CHECK $? "host/4 speedup $(col host 4 dense speedup), expected 2"
near "$(col ndp_aa 4 dense speedup)" 8; CHECK $? "ndp_aa/4 speedup $(col ndp_aa 4 dense speedup), expected 8"
near "$(col ndp_cm 1 sparse1 speedup)" 0.5; CHECK $? "ndp_cm/1 sparse1 speedup, expected 0.5"

echo "T4 words moved: host = all DRAM requests, NDP = remote requests (16 words each)"
CHECK $([ "$(col host 1 dense words_moved)" = 16000 ]; echo $?) "host words $(col host 1 dense words_moved), expected 16000"
CHECK $([ "$(col ndp_cm 4 dense words_moved)" = 15360 ]; echo $?) "ndp_cm words $(col ndp_cm 4 dense words_moved), expected 15360"
CHECK $([ "$(col ndp_aa 4 dense words_moved)" = 0 ]; echo $?) "ndp_aa/4 words $(col ndp_aa 4 dense words_moved), expected 0"

echo "T5 hops from network_delay_cycles and the read/write mix"
# mix = (6*800 + 5*200) / 1000 = 5.8 cycles per hop; 5800 / 5.8 = 1000 hops
CHECK $([ "$(col ndp_cm 4 dense hops)" = 1000 ]; echo $?) "hops $(col ndp_cm 4 dense hops), expected 1000"

echo "T6 energy"
# host/1: core 1000*100 pJ; array 1000*512*2; move 1000*512*15 (pJ) -> uJ
near "$(col host 1 dense E_core_uJ)" 0.1;     CHECK $? "host E_core $(col host 1 dense E_core_uJ), expected 0.1"
near "$(col host 1 dense E_array_uJ)" 1.024;  CHECK $? "host E_array $(col host 1 dense E_array_uJ), expected 1.024"
near "$(col host 1 dense E_move_uJ)" 7.68;    CHECK $? "host E_move $(col host 1 dense E_move_uJ), expected 7.68"
near "$(col host 1 dense E_total_uJ)" 8.804;  CHECK $? "host E_total $(col host 1 dense E_total_uJ), expected 8.804"
# ndp_cm/4: core 2000*50; array 512000*2; move 512000*1 + 1000 hops*512*0.5
near "$(col ndp_cm 4 dense E_core_uJ)" 0.1;   CHECK $? "ndp E_core $(col ndp_cm 4 dense E_core_uJ), expected 0.1"
near "$(col ndp_cm 4 dense E_move_uJ)" 0.768; CHECK $? "ndp E_move $(col ndp_cm 4 dense E_move_uJ), expected 0.768"
near "$(col ndp_aa 4 dense E_move_uJ)" 0.512; CHECK $? "ndp_aa E_move $(col ndp_aa 4 dense E_move_uJ), expected 0.512"
E_OFFCHIP_BIT=30 bash "$MET" "$M" "$TMP" > /dev/null 2>&1
near "$(col host 1 dense E_move_uJ)" 15.36;   CHECK $? "E_OFFCHIP_BIT from the environment not applied"

echo "T7 remote fraction and penalty passed through; host has none"
CHECK $([ "$(col ndp_cm 4 dense remote_frac)" = 0.96 ]; echo $?) "remote_frac $(col ndp_cm 4 dense remote_frac)"
CHECK $([ "$(col ndp_cm 4 dense remote_penalty_ns)" = 18.5 ]; echo $?) "penalty $(col ndp_cm 4 dense remote_penalty_ns)"
CHECK $([ -z "$(col host 4 dense remote_frac)" ]; echo $?) "host remote_frac should be empty"

echo "T8 a run without results is reported"
rm -f "$TMP/$(st ndp_aa 4 dense).zsim.out"
out=$(bash "$MET" "$M" "$TMP" 2>&1); rc=$?
CHECK $([ "$rc" = 1 ] && echo "$out" | grep -q "1 without results"; echo $?) "missing run not reported (rc $rc)"
CHECK $([ -z "$(col ndp_aa 4 dense speedup)" ]; echo $?) "missing run should have no speedup"


echo "T9 counts above 2^31 are not cut off (real runs move billions of words)"
ram_stats "$(st host_pref 4 sparse1)" 200000000 100000000      # 3e8 requests -> 4.8e9 words
out=$(bash "$MET" "$M" "$TMP" 2>&1)
CHECK $([ "$(col host_pref 4 sparse1 words_moved)" = 4800000000 ]; echo $?) "words $(col host_pref 4 sparse1 words_moved), expected 4800000000"
CHECK $([ "$(col host_pref 4 sparse1 dram_reqs)" = 300000000 ]; echo $?) "dram_reqs $(col host_pref 4 sparse1 dram_reqs), expected 300000000"
CHECK $(echo "$out" | grep "^host_pref .* 4 tiny_K8_sparse1 " | grep -q " 4800000000 "; echo $?) "printed table cuts off words_moved"
echo
echo "$PASS checks passed, $FAIL failed"
if [ "$FAIL" = 0 ]; then echo "STEP 8 METRICS TESTS PASSED"; exit 0; else echo "STEP 8 METRICS TESTS FAILED"; exit 1; fi
