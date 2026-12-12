#!/bin/bash
# Unit tests for scripts/alignagg_run_budget.sh, with a fake ZSim (sleeps, then
# prints "ROI end") and a fake /proc/meminfo. No real simulation is run.
# usage (from simulator/): bash tests/alignagg/test_step7_budget.sh
set -u
SIM="$(cd "$(dirname "$0")/../.." && pwd)"
SCRIPT="$SIM/scripts/alignagg_run_budget.sh"
[ -f "$SCRIPT" ] || { echo "missing $SCRIPT"; exit 1; }
W="$(mktemp -d "${TMPDIR:-/tmp}/budget_test.XXXXXX")"
trap 'rm -rf "$W"' EXIT
pass=0; fail=0
ok()  { echo "PASS $1"; pass=$((pass + 1)); }
bad() { echo "FAIL $1: $2"; fail=$((fail + 1)); }

mkdir -p "$W/scripts" "$W/config_files/t"
cp "$SCRIPT" "$W/scripts/"
cat > "$W/fakezsim" <<'EOF'
#!/bin/bash
cfg="$1"
s=$(sed -n 's/^ *sleep = \(.*\);/\1/p' "$cfg"); rc=$(sed -n 's/^ *rc = \(.*\);/\1/p' "$cfg")
echo "S $(date +%s%N) $cfg" >> "$EVLOG"
sleep "$s"
echo "E $(date +%s%N) $cfg" >> "$EVLOG"
[ "${rc:-0}" = 0 ] && echo "ROI end"
exit "${rc:-0}"
EOF
chmod +x "$W/fakezsim"
export ZSIM="$W/fakezsim" EVLOG="$W/events" POLL=0.05 OVERHEAD_GB=1 RESERVE_GB=10
meminfo() { printf 'MemTotal: 131072000 kB\nMemAvailable: %d kB\n' $(($1 * 1048576)) > "$W/meminfo"; }
export MEMINFO="$W/meminfo"

# runs: name footprint_GB sleep_s [rc]
mk() {  # tag then lines "name gb sleep rc"
    local tag=$1; shift
    mkdir -p "$W/config_files/$tag"
    echo "design,cores,model,d,K,variant,layout,affinity,pim,footprint_bytes,cfg,stats,command" > "$W/config_files/$tag/manifest.csv"
    local line name gb sl rc
    for line in "$@"; do
        read -r name gb sl rc <<< "$line"
        printf 'sys = {};\nstats = "zsim_stats/%s/%s";\nsleep = %s;\nrc = %s;\n' "$tag" "$name" "$sl" "${rc:-0}" \
            > "$W/config_files/$tag/$name.cfg"
        awk -v n="$name" -v g="$gb" -v t="$tag" 'BEGIN { printf "host,1,m,1,1,dense,cm,thread-id,0,%.0f,config_files/%s/%s.cfg,zsim_stats/%s/%s,cmd\n", g * 1073741824, t, n, t, n }' \
            >> "$W/config_files/$tag/manifest.csv"
    done
}
# peak of (sum of charges of runs running at once), from the event log; charge = gb + 1
peak() {  # tag
    awk -v man="$W/config_files/$1/manifest.csv" '
        BEGIN { while ((getline l < man) > 0) { split(l, f, ","); if (f[1] != "design") ch[f[11]] = f[10] / 1073741824 + 1 } }
        { ev[NR] = $1; ts[NR] = $2; cf[NR] = $3 }
        END {
            n = NR
            for (i = 1; i <= n; i++) for (j = i + 1; j <= n; j++) if (ts[j] < ts[i]) {
                t = ts[i]; ts[i] = ts[j]; ts[j] = t; t = ev[i]; ev[i] = ev[j]; ev[j] = t; t = cf[i]; cf[i] = cf[j]; cf[j] = t }
            cur = 0; pk = 0; maxn = 0; k = 0
            for (i = 1; i <= n; i++) {
                if (ev[i] == "S") { cur += ch[cf[i]]; k++ } else { cur -= ch[cf[i]]; k-- }
                if (cur > pk) pk = cur; if (k > maxn) maxn = k
            }
            printf "%.2f %d\n", pk, maxn
        }' "$EVLOG"
}
cd "$W" || exit 1

# T1: budget respected, all runs done
meminfo 120; rm -f "$EVLOG"
mk t1 "a 13 0.6" "b 13 0.6" "c 6 0.5" "d 6 0.5" "e 3 0.3" "f 3 0.3" "g 2 0.3" "h 1 0.2" "i 1 0.2" "j 0.5 0.2"
out=$(bash scripts/alignagg_run_budget.sh config_files/t1/manifest.csv 20 16 2>&1); rc=$?
read -r pk mx <<< "$(peak t1)"
if [ $rc = 0 ] && echo "$out" | grep -q "finished: 10 of 10" && awk -v p="$pk" 'BEGIN { exit !(p <= 20) }'; then
    ok "T1 budget 20 GB: 10/10 done, peak $pk GB at once ($mx runs)"
else bad "T1" "rc=$rc peak=$pk; $(echo "$out" | tail -n 2)"; fi

# T2: MAX_JOBS respected
rm -f "$EVLOG"; rm -rf zsim_stats/t1
bash scripts/alignagg_run_budget.sh config_files/t1/manifest.csv 1000 3 > /dev/null 2>&1
read -r pk mx <<< "$(peak t1)"
[ "$mx" -le 3 ] && ok "T2 MAX_JOBS 3: at most $mx at once" || bad "T2" "$mx at once"

# T3: finished runs are skipped
rm -f "$EVLOG"
out=$(bash scripts/alignagg_run_budget.sh config_files/t1/manifest.csv 20 16 2>&1)
[ "$(echo "$out" | grep -c '^skip')" = 10 ] && [ ! -s "$EVLOG" ] && ok "T3 rerun skips the 10 done runs" || bad "T3" "$(echo "$out" | tail -n 2)"

# T4: order from ranked.txt is followed (strict order, budget lets one run at a time)
mk t4 "x 1 0.1" "y 1 0.1" "z 1 0.1"
printf '9 small config_files/t4/z.cfg\n8 small config_files/t4/x.cfg\n7 small config_files/t4/y.cfg\n' > config_files/t4/ranked.txt
rm -f "$EVLOG"
bash scripts/alignagg_run_budget.sh config_files/t4/manifest.csv 2 16 > /dev/null 2>&1
o=$(awk '$1 == "S" { sub(/.*\//, "", $3); sub(/\.cfg$/, "", $3); printf "%s", $3 }' "$EVLOG")
[ "$o" = zxy ] && ok "T4 order from ranked.txt (z x y)" || bad "T4" "order $o"

# T5: a run larger than the budget runs alone, then the rest
mk t5 "huge 50 0.4" "s1 1 0.2" "s2 1 0.2"
rm -f "$EVLOG"
out=$(bash scripts/alignagg_run_budget.sh config_files/t5/manifest.csv 20 16 2>&1); rc=$?
first_end=$(awk '$1 == "E" && $3 ~ /huge/ { print $2 }' "$EVLOG")
s_start=$(awk '$1 == "S" && $3 ~ /s[12]/ { print $2 }' "$EVLOG" | sort -n | head -n 1)
[ $rc = 0 ] && [ -n "$first_end" ] && [ "$s_start" -gt "$first_end" ] && ok "T5 over-budget run (50 GB) ran alone" || bad "T5" "rc=$rc"

# T6: low available memory: waits until memory is freed elsewhere
mk t6 "m 5 0.1"
meminfo 12; rm -f "$EVLOG"
( sleep 1; meminfo 120 ) &
t0=$(date +%s%N)
out=$(bash scripts/alignagg_run_budget.sh config_files/t6/manifest.csv 20 16 2>&1)
st=$(awk '$1 == "S" { print $2 }' "$EVLOG")
wait
if echo "$out" | grep -q "^wait" && [ $(( (st - t0) / 1000000 )) -ge 900 ] && echo "$out" | grep -q "finished: 1 of 1"; then
    ok "T6 waits while only 12 GB available (needs 6 + 10 reserve), starts after"
else bad "T6" "$(echo "$out" | head -n 3)"; fi

# T7: memory really used elsewhere counts against the budget. p (charge 5) runs; b (charge 8)
# waits for p by charge (5 + 8 > 12); at 0.15 s 11 GB disappear elsewhere. When p ends, b starts
# alone. q (charge 2) would fit by charges (8 + 2 <= 12) but not by measured use (11 + 2 > 12),
# so it must wait for b to end.
mk t7 "p 4 0.4" "b 7 0.4" "q 1 0.1"
meminfo 120; rm -f "$EVLOG"
( sleep 0.15; meminfo 109 ) &
out=$(bash scripts/alignagg_run_budget.sh config_files/t7/manifest.csv 12 16 2>&1)
wait
be=$(awk '$1 == "E" && $3 ~ /\/b\.cfg/ { print $2 }' "$EVLOG"); qs=$(awk '$1 == "S" && $3 ~ /\/q\.cfg/ { print $2 }' "$EVLOG")
[ -n "$qs" ] && [ -n "$be" ] && [ "$qs" -gt "$be" ] && echo "$out" | grep -q "finished: 3 of 3" \
    && ok "T7 measured use (11 GB elsewhere) + charge 2 > 12 GB: q waits for b" || bad "T7" "b end $be q start $qs"

# T8: a failed run is reported and the exit code is non-zero
mk t8 "ok1 1 0.1" "bad 1 0.1 2"
meminfo 120
out=$(bash scripts/alignagg_run_budget.sh config_files/t8/manifest.csv 20 16 2>&1); rc=$?
echo "$out" | grep -q "^FAILED config_files/t8/bad.cfg (exit 2" && [ $rc != 0 ] && echo "$out" | grep -q "finished: 1 of 2" \
    && ok "T8 failure reported, exit $rc" || bad "T8" "rc=$rc $(echo "$out" | tail -n 2)"

# T9: a simulation already running (started by an earlier runner whose main process was stopped)
# is adopted: charged, not started again, waited for. Budget 8: b (charge 5) must wait for a (5).
mk t9 "a 4 1.0" "b 4 0.2"
meminfo 120; rm -f "$EVLOG"; mkdir -p zsim_stats/t9
( "$ZSIM" config_files/t9/a.cfg > zsim_stats/t9/a.log 2>&1; grep -q "ROI end" zsim_stats/t9/a.log && touch zsim_stats/t9/a.done ) &
sleep 0.2
out=$(bash scripts/alignagg_run_budget.sh config_files/t9/manifest.csv 8 16 2>&1); rc=$?
wait
na=$(grep -c '^S .*/a\.cfg' "$EVLOG"); ae=$(awk '$1 == "E" && $3 ~ /\/a\.cfg/ { print $2 }' "$EVLOG"); bs=$(awk '$1 == "S" && $3 ~ /\/b\.cfg/ { print $2 }' "$EVLOG")
if [ $rc = 0 ] && [ "$na" = 1 ] && [ -n "$bs" ] && [ "$bs" -gt "$ae" ] && echo "$out" | grep -q "^adopted 1 running" \
   && echo "$out" | grep -q "^adopt  config_files/t9/a.cfg" && echo "$out" | grep -q "finished: 2 of 2"; then
    ok "T9 running simulation adopted: started once, charged (b waits for it), counted when done"
else bad "T9" "rc=$rc a started $na times; $(echo "$out" | tail -n 3 | tr '\n' ' ')"; fi

echo "$pass passed, $fail failed"
[ "$fail" = 0 ]
