# Paper changes: original .tex → current .tex

Original: `paper1_phase_aware_scheduling.orig.tex` · Current: `paper1_phase_aware_scheduling.tex`
(5-workload intermediate version: `paper1_phase_aware_scheduling.5wl.tex`). Status as of 2026-11-25.

Unchanged: title, author block, keywords, Introduction paragraph 1, the three Ingress/Train/Egress bullets
(incl. the ResNet citation), Fig. 1 except one label, Table I rows IDLE and INGRESS, the Ingress paragraph,
Sec. II-C (Cost), Sec. V (Conclusion), bibliography. Every number now in the paper comes from the DAMOV-SIM runs
recorded in `docs/phasched/PROGRESS_LOG.md`. All `% CHANGED` / `% FILLED` lines are notes — delete before submission.

## 1. Abstract (last sentence)
- Was: "Evaluated in DAMOV-SIM on [N] FL workloads, it reduces round time by [X%] and average read latency by [Y%] over FR-FCFS."
- Now: "Evaluated in DAMOV-SIM on three dense-model FL clients, it reduces round time by 0.5% on average (up to 1.1%)
  and average training read latency by 1.7% (up to 2.8%) over FR-FCFS, and never lengthens a round."

## 2. Introduction, last sentence of paragraph "A conventional controller…"
- Was: "As a result the controller toggles between read and write mode at the wrong moments, pays bus-turnaround
  delays, and interrupts row-hit streaks on streams that are perfectly sequential."
- Now: "As a result a single write-drain policy must serve both the bulk NIC transfers and local training, where
  gradient and weight write-backs interleave with the reads that determine progress: in our measurements training
  issues one bus turnaround every nine requests and its average read latency is 2.7× that of a read-only stream."
- Why: measured NIC-only phases have 1–8 turnarounds and ≈99 % row hits under every scheduler; the measured
  interference is in training (MLP: 788 k turnarounds / 6.9 M requests; read latency 146 vs 55 DRAM cycles).

## 3. Contribution paragraph
- "requires three register writes per round" → "requires four register writes per round".

## 4. Fig. 1
- FL-runtime box label "3 writes/round" → "4 writes/round". Nothing else.

## 5. Sec. II-A Phase Interface
- Added after "…before it starts sending the update": "; a fourth write returns it to IDLE at the end of the round."
  Rest of the paragraph unchanged.

## 6. Table I (presets)
- TRAIN write drain: "lazy: drain when reads idle or W_hi" → "baseline + age bound T_max".
- TRAIN intent: "reads never wait behind writes" → "no write backlog blocks reads".
- EGRESS row-hit cap: "raised" → "unlimited".
- Why: lazy drain was the worst tested variant (+0.3 % round vs FR-FCFS, more turnarounds); baseline drain +
  T_max age bound was best (−1.13 % on MLP, robust for T_max 1000–8000). Baseline FR-FCFS has no cap, so
  "raised" was meaningless.

## 7. Sec. II-B paragraphs
- Train (rewritten). Was: "Train favours reads. Writes of gradients and weights are buffered and drained when the
  read queue is empty or the write queue reaches W_hi. The cap stays at its baseline value to preserve fairness
  among training threads."
  Now: "Train keeps the baseline watermarks, so gradient and weight writes are drained in batches, but bounds their
  age: a write that has waited longer than T_max triggers a drain. This prevents a backlog of write-backs from later
  blocking the reads in a long burst. Leaving write mode as soon as a read arrives performed worse, because it splits
  the drain into many short bursts that each pay a turnaround. The cap stays at its baseline value."
- Egress: "with a raised cap" → "without a row-hit cap".
- Starvation guard. Was: "In every phase a request that has waited longer than T_max is served next. This bounds…"
  Now: "In every FL phase a request that has waited longer than T_max is served next, and the controller switches to
  its queue if needed. This bounds… We use T_max = 2000 DRAM cycles (1.7 µs)."

## 8. Sec. III Methodology
Unchanged from the original (2026-11-25: the added sentences on the clock divider, synthetic clients and round
measurement were removed at the user's request).

## 9. Table II (configuration)
| Row | Was | Now |
|---|---|---|
| Cores | [4] × 4-wide OOO x86-64 | 4 × 4-wide OOO x86-64, 2.4 GHz |
| Caches | 32 kB L1, 256 kB L2, 8 MB L3 | unchanged |
| Memory | DDR4-2400, [1] channel, [64]-entry queues | DDR4-2400, 1 channel, 1 rank, 32-entry queues |
| Network | [10] GbE, DMA injector | 10 GbE (1.25 GB/s), DMA injector |
| Workloads | ResNet-18, MobileNetV2, 2-layer LSTM | MLP 1024-2048-2048-10 (24 MB); 2-layer LSTM / GRU, hidden 512 (14 / 11 MB) |
| Round | [E] local epochs, batch [B] | one round; K = 2/1/1 minibatches of 32/8/8 samples (MLP/LSTM/GRU) |

## 10. Sec. IV Results paragraph
- Was: "…shortens the round by [X%] on average (up to [Xmax%]). Ingress and egress shrink by [A%] and [B%] because bus
  turnarounds drop by [T%]; average read latency during training falls by [Y%]. BLISS gains [Z%], confirming that
  thread-level fairness does not capture phase behaviour. DRAM energy changes by [E%]."
- Now: "…shortens the round by 0.5% on average (geometric mean) and by up to 1.1% (MLP), and is never slower than
  FR-FCFS. At 10 GbE, ingress and egress are bounded by the link and take the same time under every scheduler; the
  gain comes from training, where gradient and weight write-backs compete with reads: average read latency falls by
  1.7% on average and by up to 2.8% (GRU), and the median read latency of the MLP drops by 20%. Scheduling matters on
  these clients: FCFS lengthens the round by 7.6% on average. The row-hit cap costs 1.0%, and BLISS lengthens the
  round by 1.3%, confirming that thread-level fairness does not capture phase behaviour. DRAM energy, estimated from
  the DRAM command counts and DDR4 datasheet currents, falls by 0.5% on average and by up to 1.2% (MLP), from the
  shorter round and up to 11% fewer row activations."
- Removed [A%], [B%], [T%]: NIC transfer time is identical for all schedulers (DMA timestamps).

## 11. Fig. 2
| Item | Was | Now |
|---|---|---|
| x-axis | ResNet-18, MobileNetV2, LSTM, Geomean (symbolic) | positions 1–4 labelled MLP, LSTM, GRU, **Geomean** (bold) |
| y-axis | 0 – 1.2 | 0.97 – 1.04, ticks every 0.01 |
| FR-FCFS | 0 | 1 / 1 / 1 / 1 |
| FR-FCFS-Cap | 0 | 1.0079 / 1.0120 / 1.0094 / 1.0098 |
| BLISS | 0 | 1.0301 / 1.0042 / 1.0047 / 1.0129 |
| PhaSched | 0 | 0.9887 / 0.9984 / 0.9985 / 0.9952 |
| Separator | — | dashed grey vertical line at x = 3.5 (between GRU and Geomean) |
| Red note | "[RESULTS TO BE INSERTED]" | removed |
| Caption | "…(lower is better)." | "…(lower is better; y-axis starts at 0.97). Geomean: geometric mean over the three clients (right of the dashed line)." |

## Open items
- Compile and check Fig. 2 rendering (not compiled here — no LaTeX installed).
- Runs used EGRESS cap 64; text says "unlimited" (no effect at 10 GbE, link-bound). Re-run PhaSched_final with
  `phasched_egress_cap = 1000000`, or change the text.
- Reviewer risk: phase-agnostic control (FR-FCFS + age bound without phases) not yet run.
- Energy uses typical (not exact-datasheet) DDR4 IDD values (`phasched/scripts/energy.py`).

## 2-page version (2026-11-28): `main_2p.tex` + `refs_short.bbl` → `main_2p.pdf` (2 pages, verified with pdflatex)
Starting point: user's `main.tex` (3 pages; saved as `main_user_3p.tex`). Changes:
1. References: `refs_short.bbl` — venue abbreviations (ISCA, HPCA, MICRO, ICCD, AISTATS, MLSys, IEEE Access, IEEE
   Comput. Archit. Lett.), "et al." for ≥ 3 authors except 2–3-author papers, dropped vol/pages; ResNet ref removed.
   `\input{refs_short.bbl}` (do NOT re-run bibtex into this file).
2. Intro: the three bullets merged into one paragraph; "for common vision networks [ResNet]" dropped.
3. Table I: header "Row-hit cap C" → "Cap C"; one line per phase; intents shortened (unchanged / long write bursts /
   no write backlog / long read runs).
4. Ingress, Train, Egress, Starvation-guard paragraphs tightened (same content; T_max value moved into the guard
   sentence; lazy-drain sentence kept in one line).
5. "C. Cost" subsection → run-in paragraph "Cost." (same content).
6. Methodology: "Workloads:." typo fixed; workloads sentence shortened (same facts).
7. Results paragraph tightened (all numbers kept).
8. Fig. 2: height 3.3 → 3.2 cm, y ticks 0.98/1.00/1.02/1.04, shorter caption.
9. Conclusion shortened (same two ongoing-work items).
10. All `%` note comments removed (notes are kept in this file and in PROGRESS_LOG.md).
11. Results: re-added "Scheduling matters on these clients:" (user request); still 2 pages.

## CNN added (2026-11-28): `main_2p_cnn.tex` → 2 pages (verified)
CNN (single run, 10 GbE, K=2, batch 16, 32.3 MB) normalised to FR-FCFS: FCFS 1.0752, Cap 1.0087, BLISS 1.0071,
PhaSched 0.9988; TRAIN read latency PhaSched/FR-FCFS 1.0016; energy 0.9990; ACT 0.9974.
4-client geomeans (MLP/CNN/LSTM/GRU, single runs): PhaSched 0.9961 (−0.4 %), Cap 1.0095 (+0.9 %), BLISS 1.0115
(+1.1 %), FCFS 1.0759 (+7.6 %); read latency 0.9877 (−1.2 %); energy 0.9958 (−0.4 %).
Edits: abstract (three→four, 0.5→0.4 %, 1.7→1.2 %), methodology workloads list, Table II Workloads (+CNN row) and Round
(K=2/2/1/1, 32/16/8/8), results (0.5→0.4, 1.7→1.2, Cap 1.0→0.9, BLISS 1.3→1.1, energy 0.5→0.4), Fig. 2 (CNN group,
new geomeans, separator at 4.5).

## v3 (2026-11-28): results paragraph — removed "and is never slower than FR-FCFS" and the ingress/egress link-bound clause (user request). Abstract unchanged. 2 pages.

## v7 (2026-11-29): `main_v7.tex` = v6 + "Sensitivity and QoS" paragraph (T_max sweep, 136x starvation bound, egress mixed-traffic -87% turnarounds / -4.9%) + "(34% of the MLP's requests)". Page 2 full, all references on page 3 (verified).

## v8 (2026-11-29): `main_v8.tex` = v6 with the results paragraph split into 3 paragraphs and explained (no new numbers) + one-sentence summary in the conclusion (numbers already in abstract/Cost). Page 2 full, references on page 3 (verified). v7 (new results) not used.

## v9 (2026-11-29): `main_v9.tex` = v8 + Table III with all four schedulers (train time + avg read latency, from flsum single runs) + energy sentence clarified ("lower than under FR-FCFS"); conclusion summary sentence removed to stay at 2 pages. Refs on page 3 (verified).
