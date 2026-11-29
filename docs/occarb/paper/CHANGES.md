# Paper 3 (OCCARB): changes from the submitted draft

Files:
- `paper3_async_io_core_arbitration.tex` / `.bbl`: the filled-in paper.
- `original_paper3.tex` / `.bbl`: the draft as uploaded.

All numbers come from the Step 10 sweep (624 runs, 0 failures), analysed by `simulator/occarb/step11/analyze.sh`.
See `docs/occarb/PROGRESS.md` → "RESULTS".

## Placeholders filled (10 GbE, ρ = 1, 256 kB buffers; S = geometric mean over 4 workloads, mean of 3 runs)
| placeholder | value | source |
|---|---|---|
| [A]  FR-FCFS slowdown | 1.046× | E1 |
| [A'] DMA-first slowdown | 1.050× | E1 |
| [D]  Core-first slowdown | 1.034× | E1 |
| [L%] Core-first loss | 0.008% (0.33% TX underruns); 0.24% at 32 kB | E1, E3 |
| [B]  OCCARB slowdown | 1.034× | E1 |
| [C%] OCCARB loss | 0% (also 0 underruns, at every buffer size) | E1, E3 |
| [U%] time in URGENT | 0.04% | E1 |
| [x], [y] best thresholds | 0.25, 0.75 | E4 |
| [range] | 0.25–0.75 of the buffer (2-bit levels) | E4 |
| [S] buffer | 256 kB RX + TX (32 kB–1 MB swept) | E1/E3 |
| Table II [4] [1] [64] | 4 cores, 1 channel, 64-entry queues | simulated system |
| Fig. 2 | real data, 5 policies (BLISS added), min/max error bars, y-axis 1.00–1.07 | E1 |

The results section also reports 25 GbE (1.169× → 1.127×, 0 loss) from E2.

## Text changes (and why)
1. **Workloads:** "ResNet-18, MobileNetV2" → MLP, RNN, LSTM, GRU training (the user's decision;
   own C++/OpenMP kernels because Python and frameworks can't run under Pin 2.14). The ResNet
   citation was removed from the text and from the .bbl.
2. **Methodology additions:**
   - Ramulator runs at the DRAM clock (DAMOV-SIM's default runs it at the core clock, 2× too fast; Step 5a).
   - NIC model details: full duplex; 256 kB RX + TX; 1500 B packets with tail drop; 64 B DMA, 64 outstanding per direction; underruns.
   - Workload sizes; one simulated training iteration after a warm-up.
   - BLISS treats the NIC as one more source.
   - Metrics: geometric mean, 3 runs with min/max bars, link underruns.
3. **Results paragraph:** adds BLISS (1.054×), Core-first's 0.24% loss at 32 kB and its 0.33% idle
   upload slots, and 25 GbE (1.169× → 1.127×, 0 loss). Per-workload details (LSTM 1.063 → 1.029,
   RNN 1.040 → 1.026, GRU < 2%, MLP not significant) were cut for space; they are in PROGRESS.md.
4. **Conclusion:** one clause stating the main finding (matches core-first slowdown, no loss).

## Claims deliberately NOT made (not supported by the data)
- "OCCARB is faster than Core-first". The difference (1.0335 vs 1.0343) is within the ~0.5%
  cross-batch noise.
- Per-model gains for the MLP. Its run-to-run spread is several percent.

## Length
- The paper compiles with pdflatex (TeX Live, IEEEtran) to **2 pages**, like the original draft,
  with no errors, no overfull boxes and no undefined references. PDF:
  `docs/occarb/paper/paper3_async_io_core_arbitration.pdf`.
- To fit 2 pages: added text was compressed; Fig. 2 is 3.0 cm tall (the draft had 3.4 cm). The
  authors' original text in §I–§II and §II-C is unchanged.

## Revision 2 (user request: strengthen the paper; references may use a third page; positive framing)
1. **§II-B fix** (contradicted by the data, since Core-first = always-RELAXED still slows training 3.4%):
   "training sees the memory system as if the network were absent: DMA requests are issued only to banks with
   no ready core request" → "a DMA request never takes a slot that a ready core request could use" (matches
   the implementation and Table I).
2. **§II-C fix** (URGENT is only 0.04% of the time, while the slowdown is 3.4%): "the slowdown is governed by the
   fraction of time spent there" → "OccArb's slowdown exceeds that of core-first priority only by the time
   spent there" (supported: 1.0335 vs 1.0343).
3. **New Table III**: S (geometric mean) at 1/10/25 GbE (256 kB) and 32 kB / 1 MB (10 GbE); * = packet loss;
   bold = lowest per column. Data: E1, E2, E3.
4. **New results paragraph** (every sentence checked against the data):
   - only policy with no loss in any configuration *and* within 0.4% of the lowest slowdown in every column
     (largest gap 0.38 points, at 1 GbE); fastest at 10 GbE and at 1 MB. FR-FCFS and DMA-first are also
     lossless, but up to 4.4 points slower, so the claim is the conjunction.
   - LSTM 1.063 → 1.029, RNN 1.040 → 1.026 vs FR-FCFS.
   - threshold robustness: no pair loses packets; RNN/LSTM/GRU vary < 1% (0.6 / 0.8 / 0.3 points).
   - URGENT < 0.2% at every buffer size (0.004% at 32 kB, 0.16% at 1 MB, means over workloads);
     1.025× at 1 MB = the lowest of all policies.
5. Fig. 2 height restored to 3.4 cm.
- Result: body text ends on page 2; page 3 holds only references [3]–[12]. Compiles with no errors,
  no overfull boxes and no undefined references.

## Revision 3: DMA-queue proxy result (E5)
- Added at the end of the second results paragraph: "Without the sideband, using the occupancy of the
  controller's DMA queue as a proxy, OccArb still loses no packets and never idles the link (1.049×); the NIC
  occupancy signal lowers the slowdown further to 1.034×, confirming buffer occupancy as the right measure of
  I/O slack."
- Data: E5, 12 runs. Geometric-mean S = 1.0491; 0 loss and 0 underruns in all runs.
- The body still ends on page 2; references are on page 3.

## Revision 4 (reviewer-style comments)
- "BLISS is slowest (1.054×)" → "BLISS is slowest at 10 GbE (1.054×)". At 25 GbE BLISS is the fastest (1.124, bold
  in Table III), so the unqualified clause looked contradictory.
- The Table III claim is reworded to compare only against valid (lossless) alternatives:
  - Old: "only policy that loses no packets in any configuration and stays within 0.4% of the lowest slowdown in
    every column, and it is the fastest policy at 10 GbE and with 1 MB buffers".
  - New: "only policy that loses no packets in any configuration; among the lossless policies it is the fastest at
    10 GbE and with 32 kB and 1 MB buffers, and within 0.4% of the fastest elsewhere".
  - Check (per-column fastest lossless policy):
    - 1 GbE: DMA-first 1.0061 (OCCARB +0.38 points);
    - 10 GbE: OCCARB;
    - 25 GbE: BLISS 1.1235, lossless at 25 GbE (OCCARB +0.33);
    - 32 kB: OCCARB (Core-first 1.0297 is lossy);
    - 1 MB: OCCARB.
  - Note: the reviewer comment named Core-first (1.125) as the 25 GbE best; the actual best is BLISS (1.124).
- The body still ends on page 2.

## Revision 5 — packet-loss rows in Table III

- Table III gains a "Packet loss (%)" block under the slowdown rows:
  Core-first 0 / 0.008 / 0.10 / 0.24 / 0 and OCCARB 0 in every column (bold).
  Values come from the E2/E3 sweep (occarb/step11 agg.csv, nic loss %).
- The asterisks that marked lossy cells were removed (the numbers now say it directly),
  so the BLISS 32 kB cell is unmarked; its loss is not in the new rows.
- Caption shortened to: "Slowdown and packet loss across link rates (256 kB) and buffer
  sizes (10 GbE), rho=1; bold: best". This keeps the body on 2 pages; references stay on page 3.

## Revision 6 — Fig. 2 colour
- OCCARB's curve used pgfplots' 5th default style (blue), the same colour as FR-FCFS.
  It is now teal with a diamond marker (`\addplot+[mark size=1.2pt,thick,teal,mark=diamond*]`).

## Revision 7 — metrics defined precisely (Section III)
- Old: "training slowdown S = T_overlap/T_alone (geometric mean of workloads; three runs), packet loss,
  link underruns and time in each mode."
- New: "slowdown S = T_overlap/T_alone (T_alone: rho=0; geometric mean over workloads of three-run means),
  packet loss (dropped/received), link underruns (idle upload slots) and time in URGENT mode."
- Matches analyze.sh: T_alone = mean cycles of the E1 rho=0 runs per model; S averaged over the 3 runs,
  then geometric mean over models; loss = rx_dropped/rx_arrived; underruns = tx_underruns/(tx_sent+tx_underruns);
  only URGENT residency is reported in the paper.
- Baselines shortened to "static core-first and DMA-first priority" to keep the body on 2 pages.

## Revision 8 — FR-FCFS as the single reference point
User request: S = T_overlap/T_alone (1.046x, 1.034x) compared each policy with a no-network run, which is confusing;
compare every scheduler against one reference scheduler instead, and separate link-rate and buffer-size results.
- Metric: training time normalised to FR-FCFS in the same configuration (ratio of geometric means = geometric
  mean of per-workload ratios). T_alone no longer appears.
- Table III: FR-FCFS = 1; two column groups, "Link rate (256 kB buffers)" 1/10/25 G and "Buffer size (10 GbE)"
  32 kB / 256 kB / 1 MB (256 kB = the 10 G point, so the buffer sweep is complete). Loss rows kept (+256 kB).
  Values: CF .998/.989/.962/.984/.989/.992, DF .995/1.004/1.000/1.003/1.004/1.005,
  BLISS 1.028/1.008/.961/1.013/1.008/1.018, OCCARB .999/.988/.964/.987/.988/.984.
  (DMA-first and BLISS at 32 kB / 1 MB were computed from 3-decimal S values: last digit may differ by 1.)
- Fig. 2: every curve divided by FR-FCFS at the same rho (bars scaled the same way); y axis "Time vs. FR-FCFS".
- Text: abstract "shortens training iterations by 1.2% relative to FR-FCFS (3.6% at 25 GbE)"; results in % faster/slower
  than FR-FCFS; LSTM 3.2%, RNN 1.3%; 1 MB 1.6% faster; DMA-queue proxy 1.003 (FR-FCFS speed), NIC signal 1.2% faster.
- Fig. 2 height 3.4 -> 3.0 cm and shorter captions to keep the body on 2 pages.

## Revision 9 — overhead context, wording, full number audit
- Added: "Under full overlap, network traffic lengthens FR-FCFS iterations by 4.6% (16.9% at 25 GbE)";
  OCCARB "is 1.2% faster, removing over a quarter of that overhead" ((1.0460-1.0335)/0.0460 = 27.2%).
- "Minimal core slowdown" -> "Minimal core delay".
- Fixed ambiguity: "the NIC occupancy signal makes it 1.2% faster" (read as vs. the proxy, which is really 1.5%)
  -> "with the NIC occupancy signal it is 1.2% faster than FR-FCFS".
- Space: "Table III extends this result across link rates and buffer sizes:" -> "Across Table III,";
  dropped "0.004% at 32 kB" from the URGENT-residency parenthesis (keeps "0.16% at 1 MB").
- Audit: every number in the text and in Table III/Fig. 2 recomputed from the 4-decimal geometric means
  (FR 1.0113/1.0460/1.1690; CF 1.0091/1.0343/1.1247; DF 1.0061/1.0497/1.1686; BLISS 1.0399/1.0540/1.1235;
  OCC 1.0099/1.0335/1.1268; buffers and per-model values from PROGRESS.md); all match after rounding.

## Revision 10 — Fig. 2 markers, robustness sentence
- Fig. 2: markers get a black border (`every mark/.append style={draw=black,line width=0.4pt}` in the axis options)
  and are slightly larger (mark size 1.2pt -> 1.5pt).
- "fastest at 10 GbE and with 32 kB and 1 MB buffers, and within 0.4% of the fastest elsewhere" ->
  "fastest at 10 GbE for every buffer size, and within 0.4% of the fastest at 1 and 25 GbE" (user edited locally too).

## Revision 11 — Fig. 2 restyled for legibility
- Lines 0.5pt (OCCARB 0.9pt); filled markers with a black outline, one shape per policy:
  FR-FCFS circle (blue), Core-first square (red), DMA-first triangle (brown), BLISS pentagon (grey), OCCARB diamond (teal).
- Error bars thinner (0.3pt, 75% opacity) with small caps; light horizontal grid lines.
- Points dodged horizontally (-0.016 .. +0.016 in rho) so overlapping points and bars stay visible;
  caption says "points offset slightly for clarity". x ticks at 0, 0.25, 0.5, 0.75, 1.

## Revision 12 — no sideways shift in Fig. 2
- Removed the horizontal dodge (all points at their exact rho again) and the caption note
  "points offset slightly for clarity". x range -0.03..1.03 so the end markers are not clipped.
  Other Rev. 11 styling (thin lines, outlined distinct markers, light error bars, grid) kept.
