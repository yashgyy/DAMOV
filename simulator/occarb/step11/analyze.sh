#!/bin/bash
# OCCARB Step 11: analysis of occarb/results/results.csv (bash + awk only). Run from simulator/:
#   bash occarb/step11/analyze.sh [BUF_KB_FOR_PAPER]        (default 256)
# Writes occarb/results/analysis/: agg.csv, summary.txt, paper_numbers.txt, fig2_<model>.dat, fig2.tex, fig2.svg
set -u
cd "$(dirname "$0")/../.."
CSV=occarb/results/results.csv; A=occarb/results/analysis; PBUF=${1:-256}
[ -f $CSV ] || { echo "run occarb/step10/collect.sh first"; exit 1; }
rm -rf $A; mkdir -p $A
POLS="FRFCFS CoreFirst DMAFirst BLISS OCCARB"

# ---- 1. per-run slowdown S = cycles / T_alone(model); aggregate over repeats ----
awk -F, -v OFS=, '
NR==FNR { if (FNR>1 && $1=="E1" && $5+0==0 && $10==0) { b[$2]+=$11; nb[$2]++ } next }
FNR==1 { next }
$10!=0 { bad++; next }
{ m=$2; if (!(m in nb)) { nob[m]=1; next }
  T=b[m]/nb[m]; S=$11/T; k=$1 OFS $2 OFS $3 OFS $4+0 OFS $5+0 OFS $6 OFS $7+0 OFS $8+0
  n[k]++; s[k]+=S; if (!(k in mn) || S<mn[k]) mn[k]=S; if (!(k in mx) || S>mx[k]) mx[k]=S
  ra[k]+=$17; rd[k]+=$18; tp[k]+=$20; tu[k]+=$21; mc=$23+$24+$25; mu[k]+=$25; mt[k]+=mc; tr[k]+=$26; bl[k]+=$27; ta[k]=T }
END { for (k in n) printf "%s,%d,%.4f,%.4f,%.4f,%.3f,%.3f,%.3f,%.1f,%.1f,%.0f\n", k, n[k], s[k]/n[k], mn[k], mx[k],
        ra[k]?100*rd[k]/ra[k]:0, (tp[k]+tu[k])?100*tu[k]/(tp[k]+tu[k]):0, mt[k]?100*mu[k]/mt[k]:0, tr[k]/n[k], bl[k]/n[k], ta[k];
      if (bad) printf "WARNING: %d failed runs skipped\n", bad > "/dev/stderr";
      for (m in nob) printf "WARNING: no E1 baseline (rho=0) for model %s; its runs skipped\n", m > "/dev/stderr" }
' $CSV $CSV | sort -t, -k1,1 -k2,2 -k3,3 -k4,4n -k5,5n -k6,6n -k7,7n -k8,8n > $A/agg.body
{ echo "exp,model,policy,link,rho,buf_kb,theta_lo,theta_hi,n,S_mean,S_min,S_max,loss_pct,underrun_pct,urgent_pct,transitions,blacklistings,T_alone"; cat $A/agg.body; } > $A/agg.csv; rm -f $A/agg.body
echo "$(($(wc -l < $A/agg.csv)-1)) aggregated configurations -> $A/agg.csv"

# helper: value of column C for a config (exp model policy link rho buf [lo hi])
get(){ awk -F, -v e=$1 -v m=$2 -v p=$3 -v l=$4 -v r=$5 -v b=$6 -v lo=${8:-0.25} -v hi=${9:-0.75} -v c=$7 \
  '$1==e && $2==m && $3==p && $4+0==l && $5+0==r && $6+0==b && ($3!="OCCARB" || ($7+0==lo && $8+0==hi)) {print $c; exit}' $A/agg.csv; }
geo(){ awk '{if($1>0){s+=log($1);n++}}END{if(n)printf "%.4f", exp(s/n); else print "-"}'; }
avg(){ awk '{s+=$1;n++}END{if(n)printf "%.3f", s/n; else print "-"}'; }
MODELS=$(awk -F, 'NR>1{print $2}' $A/agg.csv | sort -u | tr '\n' ' ')

{
echo "=== OCCARB results summary ($(date)) ==="
echo "Models: $MODELS   S = cycles / T_alone (E1, NIC off), mean [min,max] over repeats"
for e in E1 E2 E3 E4; do echo; echo "---- $e ----"
  awk -F, -v e=$e 'NR==1 || $1==e' $A/agg.csv | awk -F, '{printf "%-4s %-5s %-9s %-5s %-5s %-5s %-5s %-5s %-2s %-7s %-7s %-7s %-7s %-8s %-7s\n",$1,$2,$3,$4,$5,$6,$7,$8,$9,$10,$11,$12,$13,$14,$15}'
done
} > $A/summary.txt

# ---- 2. Fig. 2 data: S vs rho at 10 GbE, 256 KB (per model + geometric mean over models) ----
for m in $MODELS all; do
  { printf "rho"; for p in $POLS; do printf " %s %s_em %s_ep" $p $p $p; done; echo
    for r in 0 0.25 0.5 0.75 1; do printf "%s" $r
      for p in $POLS; do
        if [ $r = 0 ]; then printf " 1.0000 0.0000 0.0000"; continue; fi
        if [ $m = all ]; then
          me=$(for mm in $MODELS; do get E1 $mm $p 10 $r 256 10; done | geo)
          lo=$(for mm in $MODELS; do get E1 $mm $p 10 $r 256 11; done | geo); hi=$(for mm in $MODELS; do get E1 $mm $p 10 $r 256 12; done | geo)
        else me=$(get E1 $m $p 10 $r 256 10); lo=$(get E1 $m $p 10 $r 256 11); hi=$(get E1 $m $p 10 $r 256 12); fi
        [ -z "$me" ] || [ "$me" = - ] && { printf " nan nan nan"; continue; }
        printf " %s %.4f %.4f" $me $(awk "BEGIN{print $me-$lo}") $(awk "BEGIN{print $hi-$me}")
      done; echo; done; } > $A/fig2_$m.dat
done

# ---- 3. paper numbers (10 GbE, rho = 1, buffer PBUF; geometric mean over models for S, mean for %) ----
pn(){ local e=$1 p=$2 l=$3 b=$4 c=$5 f=$6; for m in $MODELS; do get $e $m $p $l 1 $b $c; done | $f; }
E=E1; [ "$PBUF" != 256 ] && E=E3
best=$(for t in "0.25 0.25" "0.25 0.5" "0.25 0.75" "0.5 0.5" "0.5 0.75" "0.75 0.75"; do set -- $t
  S=$(for m in $MODELS; do get E4 $m OCCARB 10 1 256 10 $1 $2; done | geo); L=$(for m in $MODELS; do get E4 $m OCCARB 10 1 256 13 $1 $2; done | avg)
  echo "$1 $2 $S $L"; done | awk '$3!="-"' | sort -k4,4n -k3,3n | head -1)
{
echo "=== Paper placeholders (10 GbE, rho = 1, buffer $PBUF KB; S = geometric mean over models: $MODELS) ==="
echo "[A]  FR-FCFS slowdown          = $(pn $E FRFCFS 10 $PBUF 10 geo)x"
echo "[A'] DMA-first slowdown        = $(pn $E DMAFirst 10 $PBUF 10 geo)x"
echo "[D]  Core-first slowdown       = $(pn $E CoreFirst 10 $PBUF 10 geo)x"
echo "[L%] Core-first packet loss    = $(pn $E CoreFirst 10 $PBUF 13 avg)%   (TX underruns $(pn $E CoreFirst 10 $PBUF 14 avg)%)"
echo "[B]  OCCARB slowdown           = $(pn $E OCCARB 10 $PBUF 10 geo)x"
echo "[C%] OCCARB packet loss        = $(pn $E OCCARB 10 $PBUF 13 avg)%   (TX underruns $(pn $E OCCARB 10 $PBUF 14 avg)%)"
echo "[U%] OCCARB time in URGENT     = $(pn $E OCCARB 10 $PBUF 15 avg)%"
echo "     BLISS slowdown / loss     = $(pn $E BLISS 10 $PBUF 10 geo)x / $(pn $E BLISS 10 $PBUF 13 avg)%"
echo "[x],[y] best thresholds (E4: lowest loss, then lowest S): theta_lo=$(echo $best | cut -d' ' -f1) theta_hi=$(echo $best | cut -d' ' -f2)  (S=$(echo $best | cut -d' ' -f3), loss=$(echo $best | cut -d' ' -f4)%)"
echo "[range] thresholds swept: 0.25-0.75 of the buffer (2-bit levels)"
echo "[S]  buffer size used above: $PBUF KB (see E3 table in summary.txt for 32/64/256/1024 KB)"
echo
echo "Per model (S / loss% / underrun% / URGENT%):"
for m in $MODELS; do printf "  %-5s" $m; for p in $POLS; do printf "  %s=%s/%s/%s" $p "$(get $E $m $p 10 1 $PBUF 10)" "$(get $E $m $p 10 1 $PBUF 13)" "$(get $E $m $p 10 1 $PBUF 14)"; done
  printf "  URGENT=%s%%\n" "$(get $E $m OCCARB 10 1 $PBUF 15)"; done
echo
echo "Link rate (E2/E1, rho = 1, 256 KB), geometric-mean S | mean loss%:"
for l in 1 10 25; do e=E2; [ $l = 10 ] && e=E1; printf "  %2s GbE:" $l
  for p in $POLS; do printf "  %s=%s|%s" $p "$(pn $e $p $l 256 10 geo)" "$(pn $e $p $l 256 13 avg)"; done; echo; done
echo
echo "Buffer size (E3/E1, 10 GbE, rho = 1), geometric-mean S | mean loss% | mean underrun%:"
for b in 32 64 256 1024; do e=E3; [ $b = 256 ] && e=E1; printf "  %4s KB:" $b
  for p in $POLS; do printf "  %s=%s|%s|%s" $p "$(pn $e $p 10 $b 10 geo)" "$(pn $e $p 10 $b 13 avg)" "$(pn $e $p 10 $b 14 avg)"; done; echo; done
} > $A/paper_numbers.txt

# ---- 4. Fig. 2 as pgfplots (data inline) ----
{
echo "% Fig. 2: training slowdown vs overlap ratio at 10 GbE (geometric mean over: $MODELS; bars = min/max over repeats)"
echo "\\pgfplotstableread{"; cat $A/fig2_all.dat; echo "}\\figtwodata"
echo "\\begin{tikzpicture}\\begin{axis}[width=\\columnwidth,height=4.2cm,xlabel={Overlap ratio \$\\rho\$},ylabel={Training slowdown},"
echo "  xmin=0,xmax=1,ymin=1,legend style={font=\\scriptsize,at={(0.5,1.02)},anchor=south},legend columns=5,grid=major,"
echo "  error bars/y dir=both,error bars/y explicit]"
for p in FRFCFS CoreFirst DMAFirst BLISS OCCARB; do
  n=$p; [ $p = FRFCFS ] && n=FR-FCFS; [ $p = CoreFirst ] && n=Core-first; [ $p = DMAFirst ] && n=DMA-first; [ $p = OCCARB ] && n="\\textsc{OccArb}"
  echo "\\addplot+[] table[x=rho,y=$p,y error minus=${p}_em,y error plus=${p}_ep]{\\figtwodata}; \\addlegendentry{$n}"
done
echo "\\end{axis}\\end{tikzpicture}"
} > $A/fig2.tex

# ---- 5. Fig. 2 as SVG (awk-drawn) ----
awk -v pols="$POLS" 'BEGIN{np=split(pols,P," "); split("#1f77b4 #d62728 #8c564b #7f7f7f #2ca02c",C," "); W=640;H=360;L=70;R=150;T=20;B=50}
NR==1{next} {nr++; x[nr]=$1; for(i=1;i<=np;i++){y[nr,i]=$(2+3*(i-1)); em[nr,i]=$(3+3*(i-1)); ep[nr,i]=$(4+3*(i-1)); if(y[nr,i]+ep[nr,i]>ym) ym=y[nr,i]+ep[nr,i]}}
END{ ym=(ym<1.05?1.05:ym); ym=int(ym*20+1)/20; pw=W-L-R; ph=H-T-B
  printf "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"%d\" height=\"%d\" font-family=\"sans-serif\" font-size=\"12\">\n<rect width=\"100%%\" height=\"100%%\" fill=\"white\"/>\n",W,H
  for(g=0;g<=4;g++){gy=1+(ym-1)*g/4; py=T+ph-(gy-1)/(ym-1)*ph; printf "<line x1=\"%d\" y1=\"%.1f\" x2=\"%d\" y2=\"%.1f\" stroke=\"#ddd\"/><text x=\"%d\" y=\"%.1f\" text-anchor=\"end\">%.3f</text>\n",L,py,L+pw,py,L-6,py+4,gy}
  for(g=0;g<=4;g++){gx=g/4; px=L+gx*pw; printf "<text x=\"%.1f\" y=\"%d\" text-anchor=\"middle\">%.2f</text>\n",px,T+ph+18,gx}
  printf "<rect x=\"%d\" y=\"%d\" width=\"%d\" height=\"%d\" fill=\"none\" stroke=\"black\"/>\n",L,T,pw,ph
  printf "<text x=\"%d\" y=\"%d\" text-anchor=\"middle\">Overlap ratio rho</text>\n",L+pw/2,H-10
  printf "<text transform=\"translate(18,%d) rotate(-90)\" text-anchor=\"middle\">Training slowdown</text>\n",T+ph/2
  for(i=1;i<=np;i++){pts=""; for(r=1;r<=nr;r++){ if(y[r,i]=="nan")continue; px=L+x[r]*pw; py=T+ph-(y[r,i]-1)/(ym-1)*ph; pts=pts sprintf("%.1f,%.1f ",px,py)
      y1=T+ph-(y[r,i]-em[r,i]-1)/(ym-1)*ph; y2=T+ph-(y[r,i]+ep[r,i]-1)/(ym-1)*ph
      printf "<line x1=\"%.1f\" y1=\"%.1f\" x2=\"%.1f\" y2=\"%.1f\" stroke=\"%s\"/><circle cx=\"%.1f\" cy=\"%.1f\" r=\"3\" fill=\"%s\"/>\n",px,y1,px,y2,C[i],px,py,C[i]}
    printf "<polyline points=\"%s\" fill=\"none\" stroke=\"%s\" stroke-width=\"2\"/>\n",pts,C[i]
    printf "<line x1=\"%d\" y1=\"%d\" x2=\"%d\" y2=\"%d\" stroke=\"%s\" stroke-width=\"2\"/><text x=\"%d\" y=\"%d\">%s</text>\n",L+pw+12,T+14+i*20,L+pw+32,T+14+i*20,C[i],L+pw+38,T+18+i*20,P[i]}
  print "</svg>"}' $A/fig2_all.dat > $A/fig2.svg

echo "Wrote: $A/{agg.csv, summary.txt, paper_numbers.txt, fig2_*.dat, fig2.tex, fig2.svg}"
echo; cat $A/paper_numbers.txt
