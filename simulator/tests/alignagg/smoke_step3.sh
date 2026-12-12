#!/bin/bash
# Step 3 smoke test: run FedAvg in DAMOV-SIM's PIM model and check vault locality.
#
# Runs three simulations (32 PIM cores, d=1M, K=8 by default):
#   aa_core    ALIGNAGG, work chosen by core id   (the real configuration)
#   cm         client-major baseline
#   aa_thread  ALIGNAGG, work chosen by thread id (diagnostic: is Step 2 needed?)
# and checks the affinity report, the checksums and Ramulator's remote_vault_fraction.
#
# usage (inside the container, from simulator/): bash tests/alignagg/smoke_step3.sh
# override sizes with: T=32 D=1000000 K=8 bash tests/alignagg/smoke_step3.sh
# Step 4 variants:  V=1 PARAM=2 (fold-on-arrival, 2 slots) or V=2 PARAM=1 (sparse, 1%)
set -u

SIM="$(cd "$(dirname "$0")/../.." && pwd)"
REPO="$(cd "$SIM/.." && pwd)"
ZSIM="${ZSIM:-$SIM/build/opt/zsim}"
BIN="$REPO/workloads/fedavg/fedavg"
T="${T:-32}"; D="${D:-1000000}"; K="${K:-8}"
V="${V:-0}"; PARAM="${PARAM:-}"
EXTRA=""; SUFFIX=""
if [ "$V" != 0 ] || [ -n "$PARAM" ]; then EXTRA=" $V $PARAM"; SUFFIX="_v${V}_p${PARAM:-default}"; fi
OUT="zsim_stats/alignagg_smoke$SUFFIX"
CFG="config_files/alignagg_smoke$SUFFIX"

[ -x "$ZSIM" ] || { echo "ZSim not built: $ZSIM (run: sh scripts/compile.sh)"; exit 1; }
[ -x "$BIN" ]  || { echo "fedavg not built: $BIN (run: make in workloads/fedavg)"; exit 1; }
cd "$SIM" || exit 1
mkdir -p "$OUT" "$CFG"

# run NAME LAYOUT AFFINITY
run() {
    local name="$1" cfg="$CFG/$1.cfg"
    rm -f "$OUT/$name".*          # never read results left over from an earlier run
    sed -e "s|NUMBER_CORES|$T|g" \
        -e "s|STATS_PATH|$OUT/$name|g" \
        -e "s|COMMAND_STRING|\"$BIN $T $2 $D $K $3$EXTRA\";|g" \
        templates/template_pim_ooo.cfg > "$cfg"
    echo "== $name: fedavg $T $2 $D $K $3$EXTRA   (log: $SIM/$OUT/$name.log)"
    if ! "$ZSIM" "$cfg" > "$OUT/$name.log" 2>&1; then
        echo "   zsim exited with an error; see the log"
    fi
}

# Remote fraction from Ramulator's stats, or "missing".
frac() {
    local f="$OUT/$1.ramulator.stats" v=""
    [ -f "$f" ] && v=$(awk '$1=="ramulator.remote_vault_fraction"{print $2}' "$f")
    echo "${v:-missing}"
}
checksum() { grep -o 'checksum=[0-9.]*' "$OUT/$1.log" 2>/dev/null | head -1; }

FAIL=0
check() {  # check DESCRIPTION CONDITION...
    local desc="$1"; shift
    if "$@"; then echo "   PASS  $desc"; else echo "   FAIL  $desc"; FAIL=1; fi
}
less_than()    { [ "$1" != missing ] && awk -v a="$1" -v b="$2" 'BEGIN{exit !(a < b)}'; }
greater_than() { [ "$1" != missing ] && awk -v a="$1" -v b="$2" 'BEGIN{exit !(a > b)}'; }
nonempty_equal() { [ -n "$1" ] && [ "$1" = "$2" ]; }

run aa_core   1 1
run cm        0 0
run aa_thread 1 0

A=$(frac aa_core); C=$(frac cm); X=$(frac aa_thread)
echo
echo "== Results"
check "S1 ROI reached in all runs" \
      grep -q "ROI end" "$OUT/aa_core.log" "$OUT/cm.log" "$OUT/aa_thread.log"
check "S2 ALIGNAGG prints 'affinity: OK' (each thread on its own core, no migration)" \
      grep -q "affinity: OK" "$OUT/aa_core.log"
check "S3 checksums match: ALIGNAGG $(checksum aa_core) / client-major $(checksum cm)" \
      nonempty_equal "$(checksum aa_core)" "$(checksum cm)"
check "S4 ALIGNAGG remote_vault_fraction < 0.10 (got $A)" less_than "$A" 0.10
check "S5 client-major remote_vault_fraction > 0.85 (got $C, ideal 31/32 = 0.97)" greater_than "$C" 0.85
echo
echo "   diagnostic: ALIGNAGG with thread-id work split: remote_vault_fraction = $X"
echo "   (much higher than S4 means ZSim did not put thread t on core t, so Step 2 was needed)"
grep -m1 "slot map" "$OUT/aa_core.log" | sed 's/^/   aa_core /'
echo
if [ "$FAIL" = 0 ]; then echo "STEP 3 SMOKE TEST PASSED"; else echo "STEP 3 SMOKE TEST FAILED"; fi
exit "$FAIL"
