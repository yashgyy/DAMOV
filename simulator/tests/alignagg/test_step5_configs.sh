#!/bin/bash
# Step 5 unit tests: config generator (scripts/alignagg_configs.sh) and result
# checker (tests/alignagg/check_step5.sh). Needs only bash, sed and awk.
#
# usage (from simulator/): bash tests/alignagg/test_step5_configs.sh
set -u

SIM="$(cd "$(dirname "$0")/../.." && pwd)"
GEN="$SIM/scripts/alignagg_configs.sh"
CHK="$SIM/tests/alignagg/check_step5.sh"
TMP="$(mktemp -d "${TMPDIR:-/tmp}/alignagg_step5_XXXXXX")"
trap 'rm -rf "$TMP"' EXIT
PASS=0; FAIL=0

CHECK() {  # CHECK <0 if ok> <message>
    if [ "$1" = 0 ]; then PASS=$((PASS + 1)); else FAIL=$((FAIL + 1)); echo "   FAIL: $2"; fi
}
ok() { "$@" >/dev/null 2>&1; echo $?; }

gen() {  # gen ROOT TAG [options]: run the generator quietly
    local root="$1" tag="$2"; shift 2
    bash "$GEN" --root "$root" --tag "$tag" --fedavg /x/fedavg "$@" > "$root/gen_$tag.out" 2>&1
}
manifest_rows() { tail -n +2 "$1/config_files/$2/manifest.csv" | tr -d '\r'; }

# ---------------------------------------------------------------------------
echo "T1 full default matrix"
R="$TMP/t1"; mkdir -p "$R"
gen "$R" t; CHECK $? "generator failed: $(cat "$R/gen_t.out")"
M="$R/config_files/t/manifest.csv"
n=$(manifest_rows "$R" t | wc -l)
CHECK $([ "$n" = 576 ]; echo $?) "expected 576 configs, got $n"
cmp -s <(manifest_rows "$R" t | awk -F, '{print $11}') "$R/config_files/t/runlist.txt"
CHECK $? "runlist does not list the configs in manifest order"
CHECK $([ "$(manifest_rows "$R" t | awk -F, '{print $12}' | sort -u | wc -l)" = 576 ]; echo $?) "stats paths are not unique"
CHECK $([ "$(manifest_rows "$R" t | awk -F, '{print $11}' | sort -u | wc -l)" = 576 ]; echo $?) "config paths are not unique"
missing=0
while IFS=, read -r _ _ _ _ _ _ _ _ _ _ cfg stats _; do
    [ -d "$R/$(dirname "$stats")" ] || missing=$((missing + 1))
    [ -f "$R/$cfg" ] || missing=$((missing + 1))
done < <(manifest_rows "$R" t)
CHECK $([ "$missing" = 0 ]; echo $?) "$missing config files or stats folders missing"

# ---------------------------------------------------------------------------
# T2 and T3 in one awk pass: read every config listed in the manifest.
check_configs() {  # ROOT TAG MEM(hmc|ddr4) NET(true|false) INSTRS
    tr -d '\r' < "$1/config_files/$2/manifest.csv" |
    awk -F, -v root="$1" -v mem="$3" -v net="$4" -v instrs="$5" '
    NR == 1 { next }
    {
        design = $1; cores = $2; model = $3; d = $4; K = $5; variant = $6; pim = $9
        cfg = root "/" $11; stats = $12; mcmd = $13
        ph = 0; ncores = 0; badcores = 0; cachesok = 0; pimv = ""; netv = ""; pref = 0
        tot = ""; off = ""; statsok = 0; open_b = 0; close_b = 0; memv = ""; cmd = ""
        while ((getline line < cfg) > 0) {
            if (line ~ /NUMBER_CORES|STATS_PATH|COMMAND_STRING|THREADS|PIM_ROOT/) ph = 1
            s = line; sub(/^[ \t]+/, "", s)
            if (s ~ /^cores = [0-9]+;/) { v = s; gsub(/[^0-9]/, "", v); ncores++; if (v != cores) badcores = 1 }
            if (s ~ /^caches = [0-9]+;/) { v = s; gsub(/[^0-9]/, "", v); if (v == cores) cachesok = 1 }
            if (s ~ /^pimMode = /) { pimv = s; sub(/^pimMode = /, "", pimv); sub(/;.*/, "", pimv) }
            if (s ~ /^networkOverhead = /) { netv = s; sub(/^networkOverhead = /, "", netv); sub(/;.*/, "", netv) }
            if (line ~ /l2prefetcher/) pref = 1
            if (s ~ /^maxTotalInstrs = /) { tot = s; sub(/^maxTotalInstrs = /, "", tot) }
            if (s ~ /^maxOffloadInstrs = /) { off = s; sub(/^maxOffloadInstrs = /, "", off) }
            if (index(line, "stats = \"" stats "\";")) statsok = 1
            open_b += gsub(/\{/, "{", line); close_b += gsub(/\}/, "}", line)
            if (s ~ /^ramulatorConfig = /) { memv = s; sub(/^ramulatorConfig = "/, "", memv); sub(/".*/, "", memv) }
            if (s ~ /^command = "/) { cmd = s; sub(/^command = "/, "", cmd); sub(/";.*/, "", cmd) }
        }
        close(cfg)
        p = ""
        if (ph) p = p " placeholder-left"
        if (ncores == 0 || badcores) p = p " cores"
        if (!cachesok) p = p " per-core-caches"
        if (pimv != (pim == 1 ? "true" : "false")) p = p " pimMode=" pimv
        if (pim == 1 && netv != net) p = p " networkOverhead=" netv
        if (pim == 0 && netv != "") p = p " networkOverhead-on-host"
        if (pref != (design == "host_pref")) p = p " prefetcher"
        if (tot != instrs "L;" || off != instrs "L;") p = p " instruction-limits"
        if (!statsok) p = p " stats-path"
        if (open_b != close_b) p = p " braces"
        want_mem = (pim == 0 && mem == "ddr4") ? "ramulator-configs/DDR4-config.cfg" : "ramulator-configs/HMC-config.cfg"
        if (memv != want_mem) p = p " memory=" memv
        if (p != "") { nbad2++; if (nbad2 <= 5) print "   T2 " $11 ":" p }
        # T3: the command line
        layout = (design == "ndp_aa") ? 1 : 0
        vv = (variant == "dense") ? "0 0" : (variant == "fold2") ? "1 2" : (variant == "sparse1") ? "2 1" : "2 10"
        dm = (model == "tiny") ? 1000000 : (model == "mobilenetv2") ? 3504872 : (model == "resnet18") ? 11689512 : 25557032
        want = "/x/fedavg " cores " " layout " " dm " " K " " layout " " vv
        if (cmd != want || mcmd != want) { nbad3++; if (nbad3 <= 3) print "   T3 " $11 ": [" cmd "], expected [" want "]" }
    }
    END { print "RESULT " nbad2 + 0 " " nbad3 + 0 }'
}

echo "T2 placeholders filled, per-design settings"
out=$(check_configs "$R" t hmc true 200000000000)
echo "$out" | grep -v '^RESULT' | grep 'T2'
read -r _ bad2 bad3 <<< "$(echo "$out" | grep '^RESULT')"
CHECK $([ "$bad2" = 0 ]; echo $?) "$bad2 config problems"
echo "T3 command line per design"
echo "$out" | grep -v '^RESULT' | grep 'T3'
CHECK $([ "$bad3" = 0 ]; echo $?) "$bad3 wrong command lines"

# ---------------------------------------------------------------------------
echo "T4 footprint estimate matches fedavg's formula"
fp_of() { awk -F, -v m="$2" -v k="$3" -v v="$4" '$3 == m && $5 == k && $6 == v { print $10; exit }' "$1"; }
d=11689512
dp=$(( ( (d + 63) / 64 + 31) / 32 * 32 * 64 ))
CHECK $([ $((dp % 2048)) = 0 ] && [ "$dp" -ge "$d" ]; echo $?) "padding"
CHECK $([ "$(fp_of "$M" resnet18 32 dense)" = $((33 * dp * 4)) ]; echo $?) "dense footprint"
CHECK $([ "$(fp_of "$M" resnet18 128 fold2)" = $((3 * dp * 4)) ]; echo $?) "fold footprint"
m=$(( (d + 50) / 100 ))
CHECK $([ "$(fp_of "$M" resnet18 8 sparse1)" = $((8 * m * 8 + dp * 4)) ]; echo $?) "sparse footprint"
R4="$TMP/t4"; mkdir -p "$R4"; gen "$R4" t --models tiny --clients 8 --variants dense --designs host --cores 1
CHECK $([ "$(fp_of "$R4/config_files/t/manifest.csv" tiny 8 dense)" = 36052992 ]; echo $?) \
      "dense d=1M K=8 equals fedavg's printed 36052992"

# ---------------------------------------------------------------------------
echo "T5 options: ddr4 host, no network overhead, max-gb, repo-path, bad input"
R5="$TMP/t5"; mkdir -p "$R5"
gen "$R5" a --host-mem ddr4 --no-network-overhead --max-instrs 5000 --designs host,ndp_aa \
    --cores 4 --models tiny --clients 8 --variants dense
CHECK $([ "$(manifest_rows "$R5" a | wc -l)" = 2 ]; echo $?) "expected 2 configs"
out=$(check_configs "$R5" a ddr4 false 5000)
echo "$out" | grep -v '^RESULT'
read -r _ bad2 bad3 <<< "$(echo "$out" | grep '^RESULT')"
CHECK $([ "$bad2" = 0 ] && [ "$bad3" = 0 ]; echo $?) "--host-mem ddr4 / --no-network-overhead / --max-instrs not applied"
gen "$R5" b --models resnet50 --clients 8,128 --variants dense --designs ndp_aa --cores 32 --max-gb 4
CHECK $([ "$(manifest_rows "$R5" b | awk -F, '{print $5}' | tr '\n' ' ')" = "8 " ]; echo $?) \
      "max-gb should keep K=8 (0.9 GB) and skip K=128 (13 GB)"
grep -q "skipped" "$R5/gen_b.out"; CHECK $? "skipped config not reported"
# generating on the host for the container: paths relative, command uses the container repo
bash "$GEN" --root "$R5" --tag h --repo-path /DAMOV --designs ndp_aa --cores 4 --models tiny \
     --clients 8 --variants dense > "$R5/gen_h.out" 2>&1
hlist=$(cat "$R5/config_files/h/runlist.txt")
CHECK $([ "$hlist" = "config_files/h/ndp_aa/4/tiny_K8_dense.cfg" ]; echo $?) \
      "run list paths must be relative to simulator/, got $hlist"
grep -q 'command = "/DAMOV/workloads/fedavg/fedavg 4 1 1000000 8 1 0 0";' "$R5/$hlist"
CHECK $? "--repo-path not used in the command"
CHECK $(! grep -q "$R5" "$R5/$hlist"; echo $?) "config contains a host path"
for bad in "--cores 48" "--models vgg" "--variants top5" "--designs gpu" "--host-mem ddr3" "--bogus 1"; do
    CHECK $([ "$(ok bash "$GEN" --root "$R5" --tag bad $bad)" = 2 ]; echo $?) "'$bad' accepted"
done

# ---------------------------------------------------------------------------
echo "T6 result checker"
R6="$TMP/t6"; mkdir -p "$R6"
gen "$R6" t --models tiny --clients 8 --variants dense,sparse1 --cores 4,32
M6="$R6/config_files/t/manifest.csv"

# write_fake_run STATS DESIGN CHECKSUM FRAC(- = no stats file) AFFINITY ROI(1/0)
write_fake_run() {
    local base="$R6/$1"
    {
        echo "[HOOKS] ROI begin"
        [ "$6" = 1 ] && echo "[HOOKS] ROI end"
        [ "$2" = ndp_aa ] && echo "affinity: $5 (migrated=0)"
        echo "checksum=$3 time=1.0 ms"
    } > "$base.log"
    if [ "$4" = - ]; then rm -f "$base.ramulator.stats"
    else printf "         ramulator.remote_vault_fraction            %s   # x\n" "$4" > "$base.ramulator.stats"; fi
}
# scenario MUTATION: writes all runs; MUTATION is a shell snippet that may change
# cs/frac/aff/roi based on design/cores/variant. Prints the checker output.
scenario() {
    local design cores model d K variant layout affinity pim fp cfg stats command cs frac aff roi t
    while IFS=, read -r design cores model d K variant layout affinity pim fp cfg stats command; do
        t=$cores; [ "$t" -gt 32 ] && t=32
        case "$design" in
            host) frac=0.000000 ;; host_pref) frac=- ;; ndp_cm) frac=0.968000 ;;
            ndp_aa) frac=$(awk -v t="$t" 'BEGIN{printf "%.6f", 1 - t/32 + 0.01}') ;;
        esac
        if [ "$variant" = dense ]; then cs=499.500000; else cs=4.990000; fi
        aff=OK; roi=1
        eval "${1:-:}"
        write_fake_run "$stats" "$design" "$cs" "$frac" "$aff" "$roi"
    done < <(manifest_rows "$R6" t)
    bash "$CHK" "$M6" "$R6" 2>&1
}
expect_fail() {  # expect_fail PATTERN MUTATION MESSAGE
    local out; out=$(scenario "$2"); local rc=$?
    echo "$out" | grep -q "^FAIL .*$1" && echo "$out" | grep -q "STEP 5 RUN CHECK FAILED"
    CHECK $? "$3"
}
out=$(scenario ""); rc=$?
CHECK $([ "$rc" = 0 ] && echo "$out" | grep -q "STEP 5 RUN CHECK PASSED"; echo $?) \
      "correct runs reported failures: $(echo "$out" | grep FAIL | head -3)"
expect_fail "C4 ALIGNAGG" '[ $design = ndp_aa ] && [ $cores = 32 ] && [ $variant = dense ] && frac=0.5' \
            "high ALIGNAGG fraction not reported"
expect_fail "C4 client-major" '[ $design = ndp_cm ] && frac=0.3' "low client-major fraction not reported"
expect_fail "C2 checksums differ" '[ $design = host ] && [ $variant = dense ] && cs=123.4' "checksum mismatch not reported"
expect_fail "C3" '[ $design = ndp_aa ] && aff=BROKEN' "affinity BROKEN not reported"
expect_fail "C1 ROI" '[ $design = host_pref ] && roi=0' "unfinished ROI not reported"
expect_fail "C5" '[ $design = host ] && frac=0.4' "host vault counts not reported"
expect_fail "C4 no remote" '[ $design = ndp_cm ] && frac=-' "missing stats not reported"
expect_fail "C4 ALIGNAGG" '[ $design = ndp_aa ] && [ $cores = 4 ] && frac=0.01' \
            "ALIGNAGG at 4 cores must be ~0.875, not ~0"
out=$(scenario '[ $design = ndp_aa ] && [ $cores = 4 ] && [ $variant = sparse1 ] && frac=0.96')
CHECK $(echo "$out" | grep -q "STEP 5 RUN CHECK PASSED"; echo $?) "sparse tolerance 0.10 not applied"
rm -f "$R6/zsim_stats/t/host/4/tiny_K8_dense.log"
out=$(bash "$CHK" "$M6" "$R6" 2>&1)
CHECK $(echo "$out" | grep -q "C1 no log"; echo $?) "missing log not reported"
# Windows line endings in the manifest must not matter
scenario "" > /dev/null; sed 's/$/\r/' "$M6" > "$R6/crlf.csv"
CHECK $(bash "$CHK" "$R6/crlf.csv" "$R6" > /dev/null 2>&1; echo $?) "CRLF manifest not handled"

echo
echo "$PASS checks passed, $FAIL failed"
if [ "$FAIL" = 0 ]; then echo "STEP 5 TESTS PASSED"; exit 0; else echo "STEP 5 TESTS FAILED"; exit 1; fi
