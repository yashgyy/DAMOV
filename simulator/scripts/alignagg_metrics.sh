#!/bin/bash
# Extract the paper's metrics from a finished run list (Step 8).
# Needs only bash and awk (no Python).
#
# usage (from simulator/): bash scripts/alignagg_metrics.sh config_files/<tag>/manifest.csv [ROOT]
#   ROOT: folder the stats paths are relative to (default .)
# Writes <manifest dir>/results.csv and prints a summary.
#
# Per run (stats of the measured region only; ZSim fast-forwards outside it):
#   cycles      largest per-core "cycles" in the last dump of <stats>.zsim.out
#   time_ms     cycles / FREQ_MHZ (both templates run at 2400 MHz)
#   speedup     time of the 1-core host run with the same model, K and variant / time
#   instrs      sum of per-core "instrs" in the last dump
#   dram_reqs   ramulator read_requests + write_requests (64 B each)
#   words_moved words (4 B) that cross the memory channel (host: every DRAM request)
#               or a unit boundary (NDP: every remote-vault request): 16 per request
#   remote_frac, penalty_ns   from the Step 3 / Step 6 Ramulator statistics
#   hops        remote-vault hops, from network_delay_cycles (6 cycles per hop for a
#               read, 5 for a write; weighted by the run's read/write mix)
#   energy (uJ) core + DRAM array + data movement, with the parameters below
#
# Energy parameters (pJ). PLACEHOLDERS: choose values and cite their source in the
# paper; override any of them from the environment, e.g. E_OFFCHIP_BIT=15 bash ...
: "${FREQ_MHZ:=2400}"
: "${E_INSTR_HOST:=100}"   # host OOO core, per instruction (incl. its caches)
: "${E_INSTR_NDP:=50}"     # NDP core, per instruction (L1 only)
: "${E_ARRAY_BIT:=2}"      # DRAM array access, per bit (host and NDP)
: "${E_OFFCHIP_BIT:=15}"   # host: off-chip DDR4 channel I/O, per bit
: "${E_TSV_BIT:=1}"        # NDP: through-silicon vias inside the stack, per bit
: "${E_HOP_BIT:=0.5}"      # NDP: logic-layer network, per hop per bit
set -u

MANIFEST="${1:-}"
ROOT="${2:-.}"
if [ -z "$MANIFEST" ]; then sed -n '2,30p' "$0"; exit 2; fi
[ -f "$MANIFEST" ] || { echo "manifest not found: $MANIFEST"; exit 2; }
OUT="$(dirname "$MANIFEST")/results.csv"

# One line per run with the raw numbers ("-" when missing).
raw() {
    local design cores model d K variant layout affinity pim fp cfg stats command
    local zs rs zl rl
    while IFS=, read -r design cores model d K variant layout affinity pim fp cfg stats command; do
        [ "$design" = design ] && continue
        [ -z "$design" ] && continue
        zs="$ROOT/$stats.zsim.out"; rs="$ROOT/$stats.ramulator.stats"
        zl="- -"
        [ -f "$zs" ] && zl=$(awk '
            /^===/ { if (have) { c = cy; i = in_ } cy = 0; in_ = 0; have = 0; next }
            /^ *cycles:/ { have = 1; if ($2 + 0 > cy) cy = $2 + 0 }
            /^ *instrs:/ { in_ += $2 }
            END { if (have) { c = cy; i = in_ } if (c == "") print "- -"; else printf "%.0f %.0f\n", c, i }' "$zs")
        rl="- - - - - -"
        [ -f "$rs" ] && rl=$(awk '
            function v(k) { return (k in s) ? s[k] : "-" }
            $1 ~ /^ramulator\./ { k = substr($1, 11); if (!(k in s)) s[k] = $2 }
            END { print v("read_requests"), v("write_requests"), v("remote_vault_requests"),
                        v("remote_vault_fraction"), v("network_delay_cycles"), v("remote_penalty_ns_avg") }' "$rs")
        echo "$design $cores $model $d $K $variant $pim $zl $rl"
    done < <(tr -d '\r' < "$MANIFEST")
}

raw | awk -v f="$FREQ_MHZ" -v eih="$E_INSTR_HOST" -v ein="$E_INSTR_NDP" -v ea="$E_ARRAY_BIT" \
          -v eo="$E_OFFCHIP_BIT" -v et="$E_TSV_BIT" -v eh="$E_HOP_BIT" -v out="$OUT" '
function num(x) { return x == "-" ? 0 : x + 0 }
{
    n++
    design[n] = $1; cores[n] = $2; model[n] = $3; K[n] = $5; variant[n] = $6; pim[n] = $7
    cyc[n] = $8; ins[n] = $9; rd[n] = $10; wr[n] = $11; rem[n] = $12; frac[n] = $13
    dly[n] = $14; pen[n] = $15
    ok[n] = (cyc[n] != "-" && cyc[n] > 0)
    t[n] = ok[n] ? cyc[n] / (f * 1000.0) : 0               # ms
    key = model[n] " " K[n] " " variant[n]
    if (design[n] == "host" && cores[n] == 1 && ok[n]) base[key] = t[n]
}
END {
    print "design,cores,model,K,variant,cycles,time_ms,speedup,instrs,dram_reqs,words_moved,remote_frac,remote_penalty_ns,hops,E_core_uJ,E_array_uJ,E_move_uJ,E_total_uJ" > out
    printf "%-9s %5s %-24s %12s %10s %8s %12s %7s %10s\n", "design", "cores", "run", "cycles", "time_ms", "speedup", "words_moved", "remote", "E_tot_uJ"
    missing = 0
    for (i = 1; i <= n; i++) {
        key = model[i] " " K[i] " " variant[i]
        reqs = num(rd[i]) + num(wr[i])
        bits = reqs * 512
        if (pim[i] == 1) {
            words = num(rem[i]) * 16
            mix = reqs > 0 ? (6 * num(rd[i]) + 5 * num(wr[i])) / reqs : 6
            hops = num(dly[i]) / mix
            ecore = num(ins[i]) * ein
            emove = bits * et + hops * 512 * eh
        } else {
            words = reqs * 16
            hops = 0
            ecore = num(ins[i]) * eih
            emove = bits * eo
        }
        earr = bits * ea
        sp = (ok[i] && (key in base)) ? base[key] / t[i] : ""
        if (!ok[i]) missing++
        printf "%s,%s,%s,%s,%s,%s,%s,%s,%s,%.0f,%.0f,%s,%s,%.0f,%.3f,%.3f,%.3f,%.3f\n",
            design[i], cores[i], model[i], K[i], variant[i],
            ok[i] ? cyc[i] : "", ok[i] ? sprintf("%.6f", t[i]) : "", sp == "" ? "" : sprintf("%.4f", sp),
            ins[i] == "-" ? "" : ins[i], reqs, words,
            frac[i] == "-" ? "" : frac[i], pen[i] == "-" ? "" : pen[i], hops,
            ecore / 1e6, earr / 1e6, emove / 1e6, (ecore + earr + emove) / 1e6 > out
        printf "%-9s %5s %-24s %12s %10s %8s %12.0f %7s %10.1f\n", design[i], cores[i],
            model[i] "_K" K[i] "_" variant[i], ok[i] ? cyc[i] : "-", ok[i] ? sprintf("%.3f", t[i]) : "-",
            sp == "" ? "-" : sprintf("%.2f", sp), words, frac[i] == "-" ? "-" : sprintf("%.4f", frac[i]),
            (ecore + earr + emove) / 1e6
    }
    print ""
    print n " runs, " missing " without results; written to " out
    exit missing > 0 ? 1 : 0
}'
