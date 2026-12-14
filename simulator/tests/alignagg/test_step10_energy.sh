#!/bin/bash
# Step 10b unit tests: scripts/alignagg_energy.sh on fabricated stats with known answers.
# usage (from simulator/): bash tests/alignagg/test_step10_energy.sh
set -u
SIM="$(cd "$(dirname "$0")/../.." && pwd)"
EN="$SIM/scripts/alignagg_energy.sh"
TMP="$(mktemp -d "${TMPDIR:-/tmp}/alignagg_step10_XXXXXX")"
trap 'rm -rf "$TMP"' EXIT
PASS=0; FAIL=0
CHECK() { if [ "$1" = 0 ]; then PASS=$((PASS + 1)); else FAIL=$((FAIL + 1)); echo "   FAIL: $2"; fi; }
near() { awk -v a="$1" -v b="$2" 'BEGIN { d = a - b; if (d < 0) d = -d; exit !(d <= 1e-6 * (b < 0 ? -b : b) + 1e-9) }'; }

mkdir -p "$TMP/c" "$TMP/s"
M="$TMP/c/manifest.csv"
{
    echo "design,cores,model,d,K,variant,layout,affinity,pim,footprint_bytes,cfg,stats,command"
    echo "host,16,tiny,100,8,dense,0,0,0,1,c/h.cfg,s/host16,x"
    echo "ndp_cm,64,tiny,100,8,dense,0,1,1,1,c/c.cfg,s/cm64,x"
    echo "ndp_aa,64,tiny,100,8,dense,1,1,1,1,c/a.cfg,s/aa64,x"
    echo "ndp_aa,4,tiny,100,8,dense,1,1,1,1,c/m.cfg,s/missing,x"
} > "$M"

# zsim.out: an earlier dump with other numbers (must be ignored), then the final dump.
# L1 = l1d + l1i incl. filtered hits; l3 banks nested; a core stat named like a cache stat.
zsim_out() {
    {
        echo "# zsim stats"; echo "==="
        echo "root: # Stats"; echo " l1d: # Cache stats"; echo "  l1d-0: # Filter cache stats"
        echo "   fhGETS: 99999 # x"; echo "   mGETS: 99999 # x"
        echo "==="
        echo "root: # Stats"
        echo " ooo: # Core stats"; echo "  ooo-0: # Core stats"; echo "   cycles: 5 # x"; echo "   hGETS: 77777 # not a cache"
        echo " l1d: # Cache stats"; echo "  l1d-0: # Filter cache stats"
        echo "   fhGETS: 10 # x"; echo "   fhGETX: 5 # x"; echo "   hGETS: 3 # x"; echo "   hGETX: 2 # x"
        echo "   mGETS: 4 # x"; echo "   mGETXIM: 1 # x"; echo "   mGETXSM: 1 # x"; echo "   PUTX: 500 # x"
        echo " l1i: # Cache stats"; echo "  l1i-0: # Filter cache stats"; echo "   fhGETS: 100 # x"; echo "   mGETS: 2 # x"
        if [ "$2" = host ]; then
            echo " l2: # Cache stats"; echo "  l2-0: # Cache stats"; echo "   hGETS: 6 # x"; echo "   mGETS: 4 # x"
        fi
        echo " l3: # Cache stats"
        echo "  l3-0b0: # Cache stats"; echo "   hGETS: 1 # x"; echo "   mGETS: 2 # x"
        echo "  l3-0b1: # Cache stats"; echo "   hGETS: 1 # x"; echo "   mGETXIM: 1 # x"
        echo " mem: # Memory stats"; echo "  mem-0: # x"; echo "   mGETS: 88888 # not a cache"
        echo "==="
    } > "$TMP/$1.zsim.out"
}
ram() {
    printf "ramulator.read_requests %s # x\n 0 %s\nramulator.write_requests %s # x\nramulator.network_delay_cycles %s # x\n" \
        "$2" "$2" "$3" "$4" > "$TMP/$1.ramulator.stats"
}
zsim_out s/host16 host; ram s/host16 900 100 0
zsim_out s/cm64 ndp;    ram s/cm64 800 200 5800      # hops = 5800 / 5.8 = 1000
zsim_out s/aa64 ndp;    ram s/aa64 800 200 0

OUT=$(cd "$TMP" && bash "$EN" c/manifest.csv)
E="$TMP/c/energy.csv"
row() { awk -F, -v d="$1" -v c="$2" '$1 == d && $2 == c' "$E"; }
col() { row "$1" "$2" | cut -d, -f"$3"; }

echo "T1 cache counts: L1 = l1d + l1i incl. filtered hits, L2, L3 banks; last dump only"
CHECK "$([ "$(col host 16 6-11)" = "120,8,6,4,2,3" ] && echo 0 || echo 1)" "host counts $(col host 16 6-11)"
CHECK "$([ "$(col ndp_cm 64 6-7)" = "120,8" ] && echo 0 || echo 1)" "ndp L1 counts $(col ndp_cm 64 6-7)"

echo "T2 host energy: caches 10314 pJ, DRAM 1000 x 512 x 12 pJ"
near "$(col host 16 14)" 0.010314; CHECK $? "host E_cache $(col host 16 14)"
near "$(col host 16 15)" 6.144;    CHECK $? "host E_dram $(col host 16 15)"
near "$(col host 16 17)" 6.154314; CHECK $? "host E_total $(col host 16 17)"

echo "T3 NDP energy: L1 only (L3 bypassed), DRAM 10 pJ/bit, 134 pJ per hop"
near "$(col ndp_cm 64 14)" 0.002064; CHECK $? "ndp E_cache $(col ndp_cm 64 14)"
near "$(col ndp_cm 64 15)" 5.12;     CHECK $? "ndp E_dram $(col ndp_cm 64 15)"
CHECK "$([ "$(col ndp_cm 64 13)" = 1000 ] && echo 0 || echo 1)" "hops $(col ndp_cm 64 13)"
near "$(col ndp_cm 64 16)" 0.134;    CHECK $? "ndp E_net $(col ndp_cm 64 16)"
near "$(col ndp_cm 64 17)" 5.256064; CHECK $? "cm E_total $(col ndp_cm 64 17)"
near "$(col ndp_aa 64 17)" 5.122064; CHECK $? "aa E_total $(col ndp_aa 64 17)"

echo "T4 summary: reductions vs 16-core host and vs client-major; missing run counted"
echo "$OUT" | grep -q "tiny 8 dense .* 16.8% *2.5%"; CHECK $? "summary line: $(echo "$OUT" | grep tiny)"
echo "$OUT" | grep -q "4 runs, 1 without results"; CHECK $? "missing count: $(echo "$OUT" | tail -1)"

echo "T5 parameters can be overridden (E_LINK=0: host DRAM 10 pJ/bit)"
(cd "$TMP" && E_LINK=0 bash "$EN" c/manifest.csv > /dev/null)
near "$(col host 16 17)" 5.130314; CHECK $? "host E_total with E_LINK=0 $(col host 16 17)"

echo
echo "$PASS checks passed, $FAIL failed"
[ "$FAIL" = 0 ] && echo "STEP 10 ENERGY TESTS PASSED" || { echo "STEP 10 ENERGY TESTS FAILED"; exit 1; }
