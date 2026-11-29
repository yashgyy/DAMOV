#!/bin/bash
# OCCARB Step 10: experiment sweep. Run from simulator/:
#   bash occarb/step10/sweep.sh jobs   [pilot|all|E1|E2|E3|E4]   -> writes occarb/step10/jobs.txt (prints the count)
#   bash occarb/step10/sweep.sh run    [PARALLEL]                -> runs all jobs in jobs.txt (default 12 at a time)
#   bash occarb/step10/sweep.sh status                           -> done / total, failures, mean minutes per run
# Safe to stop (Ctrl-C) and restart: finished runs are skipped.
set -u
cd "$(dirname "$0")/../.."
J=occarb/step10/jobs.txt
MODELS="dnn rnn lstm gru"; POLS="FRFCFS CoreFirst DMAFirst BLISS OCCARB"; REPS="1 2 3"
gen(){  # EXP MODEL POLICY LINK RHO BUF LO HI REP
  echo "$@" >> $J; }
jobs(){
  local which=${1:-all}; : > $J
  if [ "$which" = pilot ]; then
    gen E1 lstm FRFCFS 10.0 0.0 256 0.25 0.75 1
    for p in $POLS; do gen E1 lstm $p 10.0 1.0 256 0.25 0.75 1; done
  fi
  if [ "$which" = all ] || [ "$which" = E1 ]; then   # Fig. 2: slowdown vs rho at 10 GbE
    for m in $MODELS; do for s in $REPS; do
      gen E1 $m FRFCFS 10.0 0.0 256 0.25 0.75 $s
      for r in 0.25 0.5 0.75 1.0; do for p in $POLS; do gen E1 $m $p 10.0 $r 256 0.25 0.75 $s; done; done
    done; done
  fi
  if [ "$which" = all ] || [ "$which" = E2 ]; then   # link rate 1 and 25 GbE (10 GbE is in E1)
    for m in $MODELS; do for s in $REPS; do for l in 1.0 25.0; do for p in $POLS; do gen E2 $m $p $l 1.0 256 0.25 0.75 $s; done; done; done; done
  fi
  if [ "$which" = all ] || [ "$which" = E3 ]; then   # buffer size (256 KB is in E1)
    for m in $MODELS; do for s in $REPS; do for b in 32 64 1024; do for p in $POLS; do gen E3 $m $p 10.0 1.0 $b 0.25 0.75 $s; done; done; done; done
  fi
  if [ "$which" = all ] || [ "$which" = E4 ]; then   # OCCARB thresholds on 2-bit levels
    for m in $MODELS; do for s in $REPS; do
      for t in "0.25 0.25" "0.25 0.5" "0.25 0.75" "0.5 0.5" "0.5 0.75" "0.75 0.75"; do gen E4 $m OCCARB 10.0 1.0 256 $t $s; done
    done; done
  fi
  echo "$(wc -l < $J) jobs written to $J"
}
case "${1:-}" in
  jobs)   jobs "${2:-all}" ;;
  run)    P=${2:-12}; [ -f $J ] || { echo "run 'jobs' first"; exit 1; }
          echo "running $(wc -l < $J) jobs, $P in parallel (log: occarb/step10/run.log)"
          xargs -P "$P" -L 1 bash occarb/step10/run_one.sh < $J >> occarb/step10/run.log 2>&1
          bash "$0" status ;;
  status) T=$(wc -l < $J); D=0; F=0; S=0
          while read -r e m p l r b lo hi s; do
            f="occarb/results/$e/${e}_${m}_${p}_l${l}_r${r}_b${b}_t${lo}-${hi}_s${s}/DONE"
            if [ -f "$f" ]; then D=$((D+1)); grep -q "rc=0" "$f" || F=$((F+1)); S=$((S + $(sed -E 's/.*seconds=([0-9]+).*/\1/' "$f"))); fi
          done < $J
          echo "done $D / $T   failed(rc!=0) $F   mean $( [ $D -gt 0 ] && awk "BEGIN{printf \"%.1f\", $S/$D/60}" || echo -) min/run" ;;
  *) sed -n 2,6p "$0" ;;
esac
