#!/bin/bash
# Run ONE experiment point. Called by sweep.sh; can also be run by hand:
#   bash occarb/step10/run_one.sh EXP MODEL POLICY LINK_GBPS RHO BUF_KB THETA_LO THETA_HI REP
# Skips the run if it already finished (DONE file present). DRYRUN=1 only writes the configs.
set -u
EXP=$1 M=$2 POL=$3 LINK=$4 RHO=$5 BUF=$6 LO=$7 HI=$8 REP=$9
source "$(dirname "$0")/../lib.sh" 2>/dev/null; cd "$SIM"
ID="${EXP}_${M}_${POL}_l${LINK}_r${RHO}_b${BUF}_t${LO}-${HI}_s${REP}"
D="occarb/results/$EXP/$ID"
[ -f "$D/DONE" ] && exit 0
rm -rf "$D"; mkdir -p "$D"
FL="$SIM/occarb/workloads/fltrain/fltrain"
if [ "$POL" = OCCARB_DMAQ ]; then ram_policy "$D" OCCARB; ram_set "$D" occarb_source dmaq; else ram_policy "$D" "$POL"; fi
[ "${POL%_DMAQ}" = OCCARB ] && { ram_set "$D" occarb_theta_lo "$LO"; ram_set "$D" occarb_theta_hi "$HI"; }
gen_cfg "$D/run.cfg" 4 r "$FL $M iters=1 warmup=1" 100000000000L ramulator-configs/DDR4-occarb.cfg
if awk "BEGIN{exit !($RHO > 0)}"; then
  nic_set "$D/run.cfg" enable true; nic_set "$D/run.cfg" linkGbps "$LINK"; nic_set "$D/run.cfg" rho "$RHO"; nic_set "$D/run.cfg" bufKB "$BUF"
else
  nic_set "$D/run.cfg" enable false
fi
echo "$EXP $M $POL $LINK $RHO $BUF $LO $HI $REP" > "$D/PARAMS"
[ "${DRYRUN:-0}" = 1 ] && exit 0
START=$(date +%s)
rc=$(run_dir "$D")
echo "rc=$rc seconds=$(( $(date +%s) - START ))" > "$D/DONE"
