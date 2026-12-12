#!/bin/bash
# Run every config of a manifest (from alignagg_configs.sh) under a memory budget.
#
# usage (inside the container, from simulator/):
#   bash scripts/alignagg_run_budget.sh config_files/<tag>/manifest.csv [BUDGET_GB] [MAX_JOBS]
#     BUDGET_GB  memory the sweep may use in total (default 68)
#     MAX_JOBS   at most this many simulations at once (default 16)
#
# Each run is charged its footprint (manifest column footprint_bytes) plus
# OVERHEAD_GB for ZSim and Pin. A run starts only when
#   - the charges of the running runs plus its own charge fit in BUDGET_GB,
#   - the memory really used since the start of this script (MemAvailable at
#     start minus MemAvailable now) plus its charge fits in BUDGET_GB, and
#   - at least RESERVE_GB stays available on the machine after its charge.
# A run whose charge alone exceeds BUDGET_GB runs on its own.
# Runs go in the order of <dir>/ranked.txt (from alignagg_split.sh: longest
# first), else manifest order, and strictly in that order (a big run is never
# overtaken by smaller ones, so it cannot starve).
# Like alignagg_run.sh: output of a run goes to <stats>.log; a run that reaches
# "ROI end" leaves <stats>.done and is skipped next time.
#
# Environment (all optional): OVERHEAD_GB (1), RESERVE_GB (10), POLL (5 s),
#   MEMINFO (/proc/meminfo; for tests), ZSIM (build/opt/zsim).
set -u

MANIFEST="${1:?usage: bash scripts/alignagg_run_budget.sh MANIFEST [BUDGET_GB] [MAX_JOBS]}"
BUDGET_GB="${2:-68}"
MAX_JOBS="${3:-16}"
OVERHEAD_GB="${OVERHEAD_GB:-1}"
RESERVE_GB="${RESERVE_GB:-10}"
POLL="${POLL:-5}"
MEMINFO="${MEMINFO:-/proc/meminfo}"
export SIM="$(cd "$(dirname "$0")/.." && pwd)"
export ZSIM="${ZSIM:-$SIM/build/opt/zsim}"

die() { echo "error: $*"; exit 1; }
[ -f "$MANIFEST" ] || die "manifest not found: $MANIFEST"
MANIFEST="$(cd "$(dirname "$MANIFEST")" && pwd)/$(basename "$MANIFEST")"
DIR="$(dirname "$MANIFEST")"
[ -x "$ZSIM" ] || die "ZSim not built: $ZSIM"
[ -r "$MEMINFO" ] || die "cannot read $MEMINFO"
cd "$SIM" || exit 1

to_mb() { awk -v g="$1" 'BEGIN { printf "%d\n", g * 1024 }'; }
BUDGET=$(to_mb "$BUDGET_GB"); OVERHEAD=$(to_mb "$OVERHEAD_GB"); RESERVE=$(to_mb "$RESERVE_GB")
[ "$BUDGET" -gt 0 ] || die "BUDGET_GB must be > 0"
[ "$MAX_JOBS" -ge 1 ] 2>/dev/null || die "MAX_JOBS must be >= 1"

avail_mb() { awk '/^MemAvailable:/ { printf "%d\n", $2 / 1024 }' "$MEMINFO"; }

# --- the runs, in order, with their charge in MB ------------------------------
declare -A CHARGE
while IFS=, read -r design cores model d K variant layout aff pim fp cfg rest; do
    [ "$design" = design ] && continue
    [ -z "$design" ] && continue
    CHARGE["$cfg"]=$(awk -v b="$fp" -v o="$OVERHEAD" 'BEGIN { printf "%d\n", b / 1048576 + o }')
done < <(tr -d '\r' < "$MANIFEST")
[ "${#CHARGE[@]}" -gt 0 ] || die "no runs in $MANIFEST"

ORDER=()
if [ -f "$DIR/ranked.txt" ]; then
    while read -r _ _ cfg; do [ -n "${CHARGE[$cfg]+x}" ] && ORDER+=("$cfg"); done < "$DIR/ranked.txt"
fi
if [ "${#ORDER[@]}" != "${#CHARGE[@]}" ]; then      # no or stale ranking: manifest order
    ORDER=()
    while IFS=, read -r design _ _ _ _ _ _ _ _ _ cfg _; do
        [ "$design" = design ] || [ -z "$design" ] && continue
        ORDER+=("$cfg")
    done < <(tr -d '\r' < "$MANIFEST")
fi

stats_of() { sed -n 's/^ *stats = "\(.*\)";/\1/p' "$1"; }

run_one() {
    local cfg="$1" stats t0 t1 rc
    stats=$(stats_of "$cfg")
    mkdir -p "$(dirname "$stats")"
    rm -f "$stats".*                                  # no stale results
    t0=$(date +%s)
    "$ZSIM" "$cfg" > "$stats.log" 2>&1
    rc=$?; t1=$(date +%s)
    if [ "$rc" = 0 ] && grep -q "ROI end" "$stats.log"; then
        touch "$stats.done"
        echo "done   $cfg ($((t1 - t0)) s)"
    else
        echo "FAILED $cfg (exit $rc, $((t1 - t0)) s; see $SIM/$stats.log)"
    fi
}

# --- scheduler ------------------------------------------------------------------
BASE=$(avail_mb)
declare -A RUN_CHARGE                                  # pid -> charge
PIDS=""                                               # running pids
CHARGED=0; PEAK=0
reap() {
    local p
    local keep=""
    for p in $PIDS; do
        if ! kill -0 "$p" 2>/dev/null; then
            wait "$p" 2>/dev/null
            CHARGED=$((CHARGED - RUN_CHARGE[$p])); unset "RUN_CHARGE[$p]"
        else
            keep="$keep $p"
        fi
    done
    PIDS=$keep
}

# Adopt simulations of this manifest that are already running (e.g. started by an earlier
# runner whose main process was stopped): charge them, do not start them again, and wait
# for them at the end. Their own runner helper still writes <stats>.done.
declare -A ADOPTED                                     # cfg -> pid
while read -r pid cfg; do
    [ -n "${CHARGE[$cfg]+x}" ] || continue
    [ -n "${ADOPTED[$cfg]+x}" ] && continue
    ADOPTED[$cfg]=$pid; RUN_CHARGE[$pid]=${CHARGE[$cfg]}; PIDS="$PIDS $pid"
    CHARGED=$((CHARGED + CHARGE[$cfg]))
done < <(ps -eo pid=,args= | awk '{ for (i = 2; i < NF; i++) if ($i ~ /zsim$/ && $NF ~ /\.cfg$/) { print $1, $NF; break } }')
PEAK=$CHARGED

echo "running ${#ORDER[@]} configs: budget ${BUDGET_GB} GB, at most $MAX_JOBS at once," \
     "overhead ${OVERHEAD_GB} GB per run, keep ${RESERVE_GB} GB free (available now $((BASE / 1024)) GB)"
[ "$(echo $PIDS | wc -w)" -gt 0 ] && echo "adopted $(echo $PIDS | wc -w) running simulations (charged $((CHARGED / 1024)) GB)"
for cfg in "${ORDER[@]}"; do
    stats=$(stats_of "$cfg")
    if [ -z "$stats" ]; then echo "FAILED $cfg (no stats path in config)"; continue; fi
    if [ -f "$stats.done" ]; then echo "skip   $cfg (already done)"; continue; fi
    if [ -n "${ADOPTED[$cfg]+x}" ]; then echo "adopt  $cfg (already running, pid ${ADOPTED[$cfg]})"; continue; fi
    need=${CHARGE[$cfg]}
    [ "$need" -gt "$BUDGET" ] && need=$BUDGET     # too big for the budget: runs alone
    waited=0
    while :; do
        reap
        now=$(avail_mb); used=$((BASE - now)); [ "$used" -lt "$CHARGED" ] && used=$CHARGED
        n=$(echo $PIDS | wc -w)
        if [ "$((now - need))" -ge "$RESERVE" ] && [ "$n" -lt "$MAX_JOBS" ] &&
           { [ "$n" = 0 ] || [ "$((used + need))" -le "$BUDGET" ]; }; then
            break
        fi
        if [ "$n" = 0 ] && [ "$waited" = 0 ]; then
            echo "wait   only $((now / 1024)) GB available, need $(((need + RESERVE) / 1024)) GB for $cfg"
        fi
        waited=1
        sleep "$POLL"
    done
    run_one "$cfg" &
    RUN_CHARGE[$!]=$need; PIDS="$PIDS $!"; CHARGED=$((CHARGED + need))
    [ "$CHARGED" -gt "$PEAK" ] && PEAK=$CHARGED
    echo "start  $cfg (charge $((need / 1024)).$(((need % 1024) * 10 / 1024)) GB, charged $((CHARGED / 1024)) GB, $((n + 1)) running)"
done
wait
reap
while [ -n "$(echo $PIDS)" ]; do sleep "$POLL"; reap; done   # adopted runs are not our children

done_count=0
for cfg in "${ORDER[@]}"; do
    s=$(stats_of "$cfg"); [ -n "$s" ] && [ -f "$s.done" ] && done_count=$((done_count + 1))
done
echo "finished: $done_count of ${#ORDER[@]} configs done (peak charged $((PEAK / 1024)) GB)"
[ "$done_count" = "${#ORDER[@]}" ]
