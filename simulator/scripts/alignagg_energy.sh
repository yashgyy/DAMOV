#!/bin/bash
# Energy of every run in a manifest with the DAMOV energy model (Step 10b).
# Needs only bash and awk (no Python).
#
# usage (from simulator/): bash scripts/alignagg_energy.sh config_files/<tag>/manifest.csv [ROOT]
#   ROOT: folder the stats paths are relative to (default .)
# Writes <manifest dir>/energy.csv and prints a summary.
#
# Model: DAMOV [Oliveira et al., IEEE Access 2021], Table 1 and Section 4 (NUCA NoC):
#   caches  L1 15 / 33 pJ, L2 46 / 93 pJ, L3 945 / 1904 pJ per hit / miss
#           (L1 = l1d + l1i, including filtered hits; L2 and L3 host only: the NDP
#           template has no L2 and its L3 is bypassed)
#   DRAM    2 pJ/bit internal + 8 pJ/bit logic layer for every 64 B request;
#           host also 2 pJ/bit off-chip links (DAMOV's host uses HMC. Our host uses
#           DDR4, whose energy per bit is higher, so the host energy is understated:
#           the savings are conservative)
#   network NDP remote-vault traffic: 63 pJ router + 71 pJ link per request per hop
#   Core pipeline energy is not modelled (as in DAMOV).
# Statistics: last dump of <stats>.zsim.out (measured region), Ramulator requests,
# hops = network_delay_cycles / (6 per read hop, 5 per write hop; as in alignagg_metrics.sh).
set -u

MANIFEST="${1:?usage: bash scripts/alignagg_energy.sh MANIFEST [ROOT]}"
ROOT="${2:-.}"
[ -f "$MANIFEST" ] || { echo "manifest not found: $MANIFEST"; exit 1; }
OUT="$(dirname "$MANIFEST")/energy.csv"

: "${E_L1_HIT:=15}"   "${E_L1_MISS:=33}"
: "${E_L2_HIT:=46}"   "${E_L2_MISS:=93}"
: "${E_L3_HIT:=945}"  "${E_L3_MISS:=1904}"
: "${E_DRAM_INT:=2}"  "${E_LOGIC:=8}"  "${E_LINK:=2}"     # pJ per bit
: "${E_ROUTER:=63}"   "${E_NOC_LINK:=71}"                 # pJ per request per hop

raw() {
    local design cores model d K variant layout affinity pim fp cfg stats command zs rs zl rl
    while IFS=, read -r design cores model d K variant layout affinity pim fp cfg stats command; do
        [ "$design" = design ] && continue
        [ -z "$design" ] && continue
        zs="$ROOT/$stats.zsim.out"; rs="$ROOT/$stats.ramulator.stats"
        zl="- - - - - -"
        [ -f "$zs" ] && zl=$(awk '
            function grp(n) { sub(/-.*/, "", n); return (n == "l1d" || n == "l1i") ? "L1" : (n == "l2" ? "L2" : (n == "l3" ? "L3" : "")) }
            /^===/ { if (have) { delete last; for (k in c) last[k] = c[k] } delete c; have = 0; g = ""; next }
            /^ [^ ].*: #/ { n = $1; sub(/:$/, "", n); g = grp(n); next }   # level-1 aggregate
            g != "" {
                k = $1; sub(/:$/, "", k)
                if (k == "fhGETS" || k == "fhGETX" || k == "hGETS" || k == "hGETX") { c[g "h"] += $2; have = 1 }
                else if (k == "mGETS" || k == "mGETXIM" || k == "mGETXSM") { c[g "m"] += $2; have = 1 }
            }
            END {
                if (have) { delete last; for (k in c) last[k] = c[k] }
                printf "%.0f %.0f %.0f %.0f %.0f %.0f\n", last["L1h"], last["L1m"], last["L2h"], last["L2m"], last["L3h"], last["L3m"]
            }' "$zs")
        rl="- - -"
        [ -f "$rs" ] && rl=$(awk '
            $1 == "ramulator.read_requests"        && !r { r = $2; hr = 1 }
            $1 == "ramulator.write_requests"       && !w { w = $2; hw = 1 }
            $1 == "ramulator.network_delay_cycles" && !n { n = $2; hn = 1 }
            END { print (hr ? r : "-"), (hw ? w : "-"), (hn ? n : "-") }' "$rs")
        echo "$design $cores $model $K $variant $pim $zl $rl"
    done < <(tr -d '\r' < "$MANIFEST")
}

raw | awk -v out="$OUT" -v l1h="$E_L1_HIT" -v l1m="$E_L1_MISS" -v l2h="$E_L2_HIT" -v l2m="$E_L2_MISS" \
          -v l3h="$E_L3_HIT" -v l3m="$E_L3_MISS" -v ei="$E_DRAM_INT" -v el="$E_LOGIC" -v ek="$E_LINK" \
          -v er="$E_ROUTER" -v enl="$E_NOC_LINK" '
function num(x) { return x == "-" ? 0 : x + 0 }
BEGIN {
    print "design,cores,model,K,variant,l1_hits,l1_misses,l2_hits,l2_misses,l3_hits,l3_misses,dram_reqs,hops,E_cache_uJ,E_dram_uJ,E_net_uJ,E_total_uJ" > out
}
{
    design = $1; cores = $2; model = $3; K = $4; variant = $5; pim = $6
    ok = ($7 != "-" && $13 != "-")
    rd = num($13); wr = num($14); reqs = rd + wr
    if (pim == 1) {
        mix = reqs > 0 ? (6 * rd + 5 * wr) / reqs : 6
        hops = num($15) / mix
        ecache = num($7) * l1h + num($8) * l1m                  # L1 only
        edram  = reqs * 512 * (ei + el)
        enet   = hops * (er + enl)
    } else {
        hops = 0
        ecache = num($7) * l1h + num($8) * l1m + num($9) * l2h + num($10) * l2m + num($11) * l3h + num($12) * l3m
        edram  = reqs * 512 * (ei + el + ek)
        enet   = 0
    }
    tot = (ecache + edram + enet) / 1e6
    if (!ok) missing++
    n++
    printf "%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%.0f,%.0f,%.6f,%.6f,%.6f,%.6f\n", design, cores, model, K, variant,
        $7, $8, $9, $10, $11, $12, reqs, hops, ecache / 1e6, edram / 1e6, enet / 1e6, tot >> out
    key = model " " K " " variant
    if (ok) E[design "," cores "," key] = tot
    keys[key] = 1
}
END {
    printf "%-26s %14s %14s %14s %12s %12s\n", "case", "host16_uJ", "ndp_cm64_uJ", "ndp_aa64_uJ", "vs_host16", "vs_cm64"
    for (k in keys) {
        h = E["host,16," k]; c = E["ndp_cm,64," k]; a = E["ndp_aa,64," k]
        if (h > 0 && c > 0 && a > 0)
            printf "%-26s %14.1f %14.1f %14.1f %11.1f%% %11.1f%%\n", k, h, c, a, 100 * (1 - a / h), 100 * (1 - a / c) | "sort"
    }
    close("sort")
    printf "\n%d runs, %d without results; written to %s\n", n, missing + 0, out
}'
