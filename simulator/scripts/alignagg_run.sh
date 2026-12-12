#!/bin/bash
# Run ZSim on every config listed in a run list (from scripts/alignagg_configs.py).
#
# usage (inside the container, from simulator/):
#   bash scripts/alignagg_run.sh config_files/<tag>/runlist.txt [JOBS]
#
# JOBS simulations run at once (default 1). Each ZSim instance reserves
# gmMBytes (8 GB in the templates) of shared memory and the program's own
# footprint, so raise JOBS only if the machine has the memory.
# Output of a run goes to <stats>.log; a run that reaches "ROI end" leaves
# <stats>.done and is skipped next time (delete the .done file to rerun it).
set -u

RUNLIST="${1:?usage: bash scripts/alignagg_run.sh RUNLIST [JOBS]}"
JOBS="${2:-1}"
export SIM="$(cd "$(dirname "$0")/.." && pwd)"
export ZSIM="${ZSIM:-$SIM/build/opt/zsim}"

[ -f "$RUNLIST" ] || { echo "run list not found: $RUNLIST"; exit 1; }
[ -x "$ZSIM" ] || { echo "ZSim not built: $ZSIM"; exit 1; }
cd "$SIM" || exit 1

run_one() {
    local cfg="$1" stats
    stats=$(sed -n 's/^ *stats = "\(.*\)";/\1/p' "$cfg")
    if [ -z "$stats" ]; then echo "FAILED $cfg (no stats path in config)"; return 1; fi
    if [ -f "$stats.done" ]; then echo "skip   $cfg (already done)"; return 0; fi
    mkdir -p "$(dirname "$stats")"
    rm -f "$stats".*                                  # no stale results
    local t0=$(date +%s)
    "$ZSIM" "$cfg" > "$stats.log" 2>&1
    local rc=$? t1=$(date +%s)
    if [ "$rc" = 0 ] && grep -q "ROI end" "$stats.log"; then
        touch "$stats.done"
        echo "done   $cfg ($((t1 - t0)) s)"
    else
        echo "FAILED $cfg (exit $rc, $((t1 - t0)) s; see $SIM/$stats.log)"
        return 1
    fi
}
export -f run_one

total=$(grep -c . "$RUNLIST")
echo "running $total configs, $JOBS at a time"
grep . "$RUNLIST" | xargs -P "$JOBS" -I{} bash -c 'run_one "$1"' _ {}
failed=$?
done_count=0
while read -r cfg; do
    [ -z "$cfg" ] && continue
    s=$(sed -n 's/^ *stats = "\(.*\)";/\1/p' "$cfg")
    [ -f "$s.done" ] && done_count=$((done_count + 1))
done < "$RUNLIST"
echo "finished: $done_count of $total configs done"
[ "$done_count" = "$total" ] && [ "$failed" = 0 ]
