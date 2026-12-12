#!/bin/bash
# Check the results of a run list produced by scripts/alignagg_configs.sh.
# Needs only bash and awk (no Python).
#
# usage (from simulator/): bash tests/alignagg/check_step5.sh config_files/<tag>/manifest.csv [ROOT]
#   ROOT is the folder the stats paths are relative to (default: .)
#
# Checks for every run:
#   C1  the log exists and the measured region finished ("ROI end")
#   C2  all designs and core counts give the same checksum for the same
#       model, K and variant
#   C3  ALIGNAGG (ndp_aa) runs print "affinity: OK"
#   C4  NDP runs: client-major remote_vault_fraction > 0.85; ALIGNAGG within a
#       tolerance (0.05, sparse 0.10) of 1 - min(T, 32) / 32 (T < 32 cores must
#       also serve vaults without a core; from 32 cores on it is ~0)
#   C5  host runs count no vault accesses (fraction 0 or not reported)
set -u

MANIFEST="${1:-}"
ROOT="${2:-.}"
if [ -z "$MANIFEST" ]; then sed -n '2,16p' "$0"; exit 2; fi
[ -f "$MANIFEST" ] || { echo "manifest not found: $MANIFEST"; exit 2; }

# One line per run: design cores model K variant pim log_state checksum affinity fraction
#   log_state: nolog | noroi | ok ; missing values are "-"
summarize() {
    local design cores model d K variant layout affinity pim fp cfg stats command
    local base state cs aff frac
    while IFS=, read -r design cores model d K variant layout affinity pim fp cfg stats command; do
        [ "$design" = design ] && continue
        [ -z "$design" ] && continue
        base="$ROOT/$stats"
        if [ ! -f "$base.log" ]; then state=nolog; cs=-; aff=-
        else
            if grep -q "ROI end" "$base.log"; then state=ok; else state=noroi; fi
            cs=$(sed -n 's/.*checksum=\([0-9.]*\).*/\1/p' "$base.log" | head -n 1)
            [ -z "$cs" ] && cs=-
            if grep -q "affinity: OK" "$base.log"; then aff=OK; else aff=-; fi
        fi
        frac=-
        if [ -f "$base.ramulator.stats" ]; then
            frac=$(awk '$1 == "ramulator.remote_vault_fraction" { print $2; exit }' "$base.ramulator.stats")
            [ -z "$frac" ] && frac=-
        fi
        echo "$design $cores $model $K $variant $pim $state $cs $aff $frac"
    done < <(tr -d '\r' < "$MANIFEST")
}

summarize | awk -v P=32 '
{
    n++
    design[n] = $1; cores[n] = $2; model[n] = $3; K[n] = $4; variant[n] = $5; pim[n] = $6
    state[n] = $7; cs[n] = $8; aff[n] = $9; frac[n] = $10
    name[n] = $3 "_K" $4 "_" $5
    prob[n] = ""
    if (state[n] == "nolog") prob[n] = prob[n] "|C1 no log"
    else if (state[n] == "noroi") prob[n] = prob[n] "|C1 ROI not finished"
    if (state[n] != "nolog") {
        if (cs[n] == "-") prob[n] = prob[n] "|C2 no checksum"
        else {
            key = $3 " K=" $4 " " $5
            if (!(key in first)) { first[key] = cs[n]; keys[++nk] = key; vals[key] = cs[n] }
            else if (index(" " vals[key] " ", " " cs[n] " ") == 0) vals[key] = vals[key] " " cs[n]
        }
    }
    if (design[n] == "ndp_aa" && aff[n] != "OK") prob[n] = prob[n] "|C3 affinity not OK"
    if (pim[n] == 1) {
        if (frac[n] == "-") prob[n] = prob[n] "|C4 no remote_vault_fraction"
        else if (design[n] == "ndp_cm" && !(frac[n] + 0 > 0.85))
            prob[n] = prob[n] sprintf("|C4 client-major fraction %.4f <= 0.85", frac[n])
        else if (design[n] == "ndp_aa") {
            t = cores[n] + 0; if (t > P) t = P
            expf = 1 - t / P
            tol = (variant[n] ~ /^sparse/) ? 0.10 : 0.05
            diff = frac[n] - expf; if (diff < 0) diff = -diff
            if (diff > tol) prob[n] = prob[n] sprintf("|C4 ALIGNAGG fraction %.4f, expected %.3f +- %.2f", frac[n], expf, tol)
        }
    } else if (frac[n] != "-" && frac[n] + 0 != 0)
        prob[n] = prob[n] sprintf("|C5 host run counted vault accesses (%.4f)", frac[n])
}
END {
    printf "%-10s %5s  %-28s %10s  %-16s %s\n", "design", "cores", "run", "remote", "checksum", "status"
    for (i = 1; i <= n; i++)
        printf "%-10s %5s  %-28s %10s  %-16s %s\n", design[i], cores[i], name[i],
               (frac[i] == "-" ? "-" : sprintf("%.4f", frac[i])), cs[i], (prob[i] == "" ? "ok" : "FAIL")
    print ""
    fails = 0
    for (j = 1; j <= nk; j++)
        if (vals[keys[j]] != first[keys[j]]) { print "FAIL  C2 checksums differ for " keys[j] ": " vals[keys[j]]; fails++ }
    for (i = 1; i <= n; i++) {
        m = split(substr(prob[i], 2), parts, "|")
        for (q = 1; q <= m; q++) { print "FAIL  " design[i] "/" cores[i] "/" name[i] ": " parts[q]; fails++ }
    }
    if (n == 0) { print "FAIL  manifest lists no runs"; fails++ }
    print (fails == 0 ? "STEP 5 RUN CHECK PASSED" : "STEP 5 RUN CHECK FAILED")
    exit (fails == 0 ? 0 : 1)
}'
