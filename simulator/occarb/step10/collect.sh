#!/bin/bash
# Collect every finished run into occarb/results/results.csv. Run from simulator/:  bash occarb/step10/collect.sh
set -u
source "$(dirname "$0")/../lib.sh" 2>/dev/null; cd "$SIM"
CSV=occarb/results/results.csv
echo "exp,model,policy,link,rho,buf_kb,theta_lo,theta_hi,rep,rc,cycles,instrs,dram_cycles,reads,writes,row_hits,rx_arrived,rx_dropped,rx_bytes_written,tx_pkts,tx_underruns,tx_bytes_sent,relaxed_cyc,neutral_cyc,urgent_cyc,transitions,blacklistings,sim_seconds" > $CSV
n=0
for d in occarb/results/E*/*/; do
  [ -f "$d/DONE" ] || continue
  read -r e m p l r b lo hi s < "$d/PARAMS"
  rc=$(sed -E 's/rc=([0-9]+).*/\1/' "$d/DONE"); sec=$(sed -E 's/.*seconds=([0-9]+).*/\1/' "$d/DONE")
  z(){ v=$(zstat "$d" r "$1"); echo "${v:-0}"; }; q(){ v=$(rstat "$d" r "$1"); echo "${v:-0}"; }
  I=$(grep -E '^\s+instrs:' "$d/r.zsim.out" 2>/dev/null | awk '{s+=$2}END{print s+0}')
  echo "$e,$m,$p,$l,$r,$b,$lo,$hi,$s,$rc,$(max_cycles "$d" r),$I,$(q dram_cycles),$(q read_requests),$(q write_requests),$(q row_hits),$(z nicRxPktsArrived),$(z nicRxPktsDropped),$(z nicRxBytesWritten),$(z nicTxPktsSent),$(z nicTxUnderruns),$(z nicTxBytesSent),$(q occarb_relaxed_cycles_0),$(q occarb_neutral_cycles_0),$(q occarb_urgent_cycles_0),$(q occarb_transitions_0),$(q bliss_blacklistings_0),$sec" >> $CSV
  n=$((n+1))
done
echo "$n runs collected into $CSV"
