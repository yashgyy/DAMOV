# ALIGNAGG: numbers for the paper

Source: `docs/alignagg/results/final_results.csv` (576 runs; ALIGNAGG = `fedavg_v2`, tag `aav2`;
other designs from `main`). Speedup = time of the 1-core host run (same model, K, variant) / time.

## Placeholders (early draft; superseded, see "Final ESL letter" at the end)

| Placeholder | Value | Where it comes from |
|---|---|---|
| Abstract [X]x over a [16]-core host | **5.5x** (ResNet-18, K = 32, dense; ALIGNAGG 64 cores vs host 16 cores) | 37.89 / 6.86. Range over all 9 dense model/K cases: 4.2x-6.8x |
| Abstract / Sec. IV [Y%] energy | **35%** (ResNet-18, K = 32, dense; ALIGNAGG 64 cores vs host 16 cores). Dense range 33-36% | DAMOV energy model, `final_energy.csv` |
| Table I host cores [64] | 1-64 | |
| Table I NDP cores [64], P = [32] | 1-64, P = 32 | |
| Table I K | {8, 32, 128} | |
| Sec. III [t] ns | hop-based: 4.8 ns per hop (read), 4.0 ns per hop (write); mean 18.5 ns per remote access for client-major (16.6-22.6) | `remote_penalty_ns` |
| Sec. IV K = [32] | 32 | |
| Sec. IV host saturates at [c] cores | **16** (6.86x at 16, 6.84x at 64) | |
| Sec. IV client-major reaches [A]x | **20.6x** (64 cores) | |
| Sec. IV [R%] remote | **96.9%** (fraction of all DRAM requests, reads and writes) | `remote_frac` |
| Sec. IV ALIGNAGG [X]x at [16] cores | **7.5x** | |
| Sec. IV scales to [X']x at [64] | **37.9x** (remote 0.18%) | |
| Sec. IV top-k 1% speedup [Z]x | **17.3x** (ResNet-18, K = 32, 64 cores; client-major 13.7x, host best 1.38x) | |
| Sec. IV fold peak memory [M]x at K = [128] | **43x** = (K + 1) / (S + 1) with S = 2 slots | footprints |

## Fig. 2 (ResNet-18, K = 32, dense, speedup over 1-core host)

| Design | 1 | 4 | 16 | 64 |
|---|---|---|---|---|
| Host | 1.00 | 3.54 | 6.86 | 6.84 |
| Host + pref. | 1.83 | 6.36 | 6.72 | 6.20 |
| NDP client-major | 0.40 | 1.32 | 5.67 | 20.65 |
| ALIGNAGG | 0.41 | 1.73 | 7.54 | 37.89 |

The y axis must reach about 40 (log scale recommended). pgfplots:

```latex
\begin{axis}[xmode=log, log basis x=2, xtick={1,4,16,64}, xticklabels={1,4,16,64},
             ymode=log, log basis y=2, ytick={0.25,1,4,16,64}, yticklabels={0.25,1,4,16,64},
             xlabel={Cores}, ylabel={Speedup over 1-core host}, legend columns=4]
\addplot coordinates {(1,1.00) (4,3.54) (16,6.86) (64,6.84)};   \addlegendentry{Host}
\addplot coordinates {(1,1.83) (4,6.36) (16,6.72) (64,6.20)};   \addlegendentry{Host+pref.}
\addplot coordinates {(1,0.40) (4,1.32) (16,5.67) (64,20.65)};  \addlegendentry{NDP client-major}
\addplot coordinates {(1,0.41) (4,1.73) (16,7.54) (64,37.89)};  \addlegendentry{\textsc{AlignAgg}}
\end{axis}
```

## Other results worth knowing (ResNet-18, K = 32, speedup over 1-core host)

| Variant | Host 64 | Client-major 64 | ALIGNAGG 16 | ALIGNAGG 64 |
|---|---|---|---|---|
| sparse 1% | 1.32 | 13.73 | 5.33 | 17.29 |
| sparse 10% | 1.49 | 13.07 | 4.97 | 17.53 |
| fold (S = 2) | 4.62 | 31.08 | 7.96 | 28.23 |

- ALIGNAGG vs client-major NDP at 64 cores, dense: 1.22x-2.08x (all models, K).
- Fold: client-major is 6-15% faster at 64 cores (the "up to 28% at 4 cores" was an outlier run, see repeats; dropped) (in-vault row conflicts); the paper claims only
  the memory saving for fold, which holds (43x).
- Below 32 cores a core owns several vaults: ALIGNAGG is 87.5% remote at 4 cores and 50% at 16;
  at 4 cores NDP (1.73x) is behind the host (3.54x).
- 1 NDP core is 0.41x of 1 host core (same OOO core, L1 only: no L2/L3).

## Energy (DAMOV energy model)

Model and parameters from DAMOV [4], Table 1 and Section 4: L1 15/33, L2 46/93, L3 945/1904 pJ per
hit/miss; HMC 2 pJ/bit internal + 8 pJ/bit logic layer (+ 2 pJ/bit links for the host); remote-vault
network 63 pJ router + 71 pJ link per request per hop; no core pipeline energy. The host is charged
the HMC link energy instead of DDR4 energy, which understates host energy: the savings are
conservative. Results: `docs/alignagg/results/final_energy.csv` (`scripts/alignagg_energy.sh`).

ALIGNAGG 64 cores vs 16-core host / vs client-major NDP 64 cores (mean over the 9 model/K cases):

| Variant | vs 16-core host | vs client-major |
|---|---|---|
| dense | 34.7% lower (32.6-35.8%) | 7.9% lower |
| fold (S = 2) | 26.6% lower | 7.1% lower |
| sparse 10% | 27.2% lower (23.6-29.0%) | 9.2% lower |
| sparse 1%, ResNet-18/50 | 28.8-33.6% lower | 9-12% lower |
| sparse 1%, MobileNetV2 | 2.5x-4.9x **higher** | -24% to +12% |

ResNet-18, K = 32, dense: host 16 cores 206.3 mJ (DRAM 152.6, caches 53.7); client-major 64 cores
145.5 mJ (DRAM 127.5, network 12.4); ALIGNAGG 64 cores 133.6 mJ (DRAM 127.6, network 0.03).
NDP saves the host's L2/L3 and off-chip link energy; ALIGNAGG also removes the inter-vault
network energy.

Outlier (MobileNetV2, sparse 1%): the touched part of w is small enough for the host's 8 MB L3, so
the host makes 1.1M DRAM requests, while the NDP cores (32 kB L1 only) make 9.3-9.5M (each
scatter-add misses and writes back). ALIGNAGG is still faster than the 16-core host (8.1x vs 6.3x
over the 1-core host) but uses more energy. Worth one sentence as a limitation: for small sparse
updates the host's cache hierarchy captures the reuse.

Suggested text: Sec. III "We estimate energy with DAMOV's model [4] (cache, DRAM, link and
network energy); charging the host the HMC link energy underestimates its DDR4 energy, so the
reported savings are conservative." Sec. IV "...energy falls by 35%."

## Host on the same HMC (tag hosthmc, K = 32, 4/16/64 cores; `results/hosthmc_raw.txt`)

ALIGNAGG 64 cores vs the best host (any of host/host_pref x 4/16/64 cores), K = 32:

| Case | vs best DDR4 host | vs best HMC host | DDR4 / HMC host |
|---|---|---|---|
| dense (MobileNetV2 / ResNet-18 / ResNet-50) | 5.38 / 5.52 / 5.36 | 2.59 / 2.38 / 2.55 | 2.1-2.3 |
| fold2 | 5.34-5.39 | 1.88-1.93 | 2.8-2.9 |
| sparse10 | 9.6-10.6 | 2.90-3.31 | 3.2-3.3 |
| sparse1 ResNet-18/50 | 12.5-12.7 | 3.11-3.12 | 4.0-4.1 |
| sparse1 MobileNetV2 | 1.20 | **0.42 (host 2.4x faster)** | 2.9 |

- The HMC host still scales at 64 cores (ResNet-18 dense: 7.75x at 16, 15.95x at 64 over the
  1-core DDR4 host; 84 GB/s), at 4 cores it is slower than the DDR4 host (1.89x vs 3.54x: HMC latency).
- Energy is unchanged: the energy model already charged the host HMC energy per bit
  (ResNet-18 dense host 16 cores: 206.3 mJ on both memories; ALIGNAGG 64 cores 133.6 mJ, 35% less).
- The host gets the cube's full internal bandwidth (no off-chip link limit), which favours the host.

### Host on HMC, K = 8 / 128 dense (tag hosthmc2, 16/64 cores; `results/hosthmc2_raw.txt`)

ALIGNAGG 64 cores vs the best HMC host: MobileNetV2 1.88x / 2.93x, ResNet-18 2.03x / 2.49x,
ResNet-50 2.12x / 2.77x (K = 8 / 128). All dense: 1.9-2.9x, growing with K. Energy vs the 16-core
HMC host: 32.5-35.8% lower (all dense).

## In-order NDP cores (tags inorder_cm / inorder_aa, K = 32; `results/inorder_raw.txt`)

ALIGNAGG in-order, 64 cores: vs the best (OOO) host on HMC dense 1.96-2.18x, sparse10 1.86-2.15x,
sparse1 ResNet 1.82-1.87x, MobileNetV2 sparse1 0.24x, fold 1.07-1.09x; vs in-order client-major dense
1.65-1.71x, sparse10 1.30-1.37x, sparse1 1.17-1.19x (MobileNetV2 0.82x), fold 0.92x. Slowdown vs OOO
NDP: dense 17-21%, sparse/fold 54-77%. Energy within 1% of OOO NDP except sparse1 (+1.4% to +11.2%).

## Throughput, bandwidth and sparse-path analysis (second review)
- Throughput = update data / aggregation time, dense, 64 NDP cores vs best host on HMC (Tb/s):
  MobileNetV2 K=8/32/128: host 0.50/0.57/0.56, ALIGNAGG 0.94/1.47/1.63;
  ResNet-18: 0.56/0.63/0.66 vs 1.13/1.51/1.63; ResNet-50: 0.52/0.57/0.59 vs 1.09/1.46/1.62.
  Two 400 Gb/s ports = 0.8 Tb/s = 100 GB/s. ResNet-18 K=32: 1.5 GB/round, host 18.9 ms, ALIGNAGG 7.9 ms.
- Bandwidth (ResNet-18, K=32, 64 cores, DAMOV clocking): host on HMC 84 GB/s (26% of 320 GB/s;
  14% of the 614 GB/s the cube reaches at 1.92x its rated clock, as in the letter),
  ALIGNAGG 201 GB/s (63%; 33% of 614 GB/s, as in the letter). Client-major remote share 96.9% (31/32).
- Cycles per (K+1)*d word, ResNet-18: ALIGNAGG 0.060/0.049/0.047 (K=8/32/128); client-major
  0.090-0.092; HMC host (64 cores) 0.116-0.123.
- Sparse bucketing on the server (`workloads/fedavg/analysis/bucket_cost.c`): generic 46 instr/pair,
  T=64 specialized 34; aggregation 9.0 (client-major) / 9.7 (ALIGNAGG) instr/pair.
- Skew (`analysis/skew.c`, ResNet-18 layer sizes): max/mean pairs per unit uniform 1.010,
  small-layers-denser 1.029, 90%-in-3-layers 1.015, runs-of-16 1.032.

## Arrival writes charged (tags arrive_host / arrive_ndp, binary fedavg_arrive; `results/arrive_raw.txt`)
Dense, K = 32, 64 cores. After reading a block, the core writes the next round's block in place,
so every word is written once and read once in the ROI (DRAM requests double vs plain dense).
Rate = 32 * d * 4 bytes / time, 2.4 GHz.
| Model | best host HMC | client-major | ALIGNAGG | AA DRAM GB/s | AA vs host | AA vs CM |
|---|---|---|---|---|---|---|
| MobileNetV2 | 0.25 Tb/s (pref) | 0.60 | 0.80 | 206 | 3.22x | 1.34x |
| ResNet-18   | 0.29 Tb/s (pref) | 0.66 | 0.78 | 202 | 2.74x | 1.18x |
| ResNet-50   | 0.32 Tb/s (no pref) | 0.60 | 0.79 | 204 | 2.44x | 1.32x |
Without writes (same K, 64 cores): host 0.57/0.63/0.57, ALIGNAGG 1.47/1.51/1.46 Tb/s.
Two 400 Gb/s ports = 0.8 Tb/s. Configurations in the letter at that point: 744 + 12 = 756 (final letter: 786, with the 30 rated-clock runs).

## Rated memory clock (sys.mem.ratedMemClock = true; dense, K = 32, 64 cores; `results/rated_raw.txt`)
DAMOV's default ticks Ramulator per 2.4 GHz core cycle (DDR4 2.0x, HMC 1.92x above rated).
| | MobileNetV2 | ResNet-18 | ResNet-50 | main sweep (DAMOV clocking) |
|---|---|---|---|---|
| AA vs best host on HMC | 2.78x | 2.55x | 2.83x | 2.6 / 2.4 / 2.6x |
| AA vs best host on DDR4 | 6.12x | 6.41x | 6.37x | 5.4 / 5.5 / 5.4x |
| AA vs client-major | 1.80x | 1.93x | 1.87x | 1.73 / 1.83 / 1.73x |
| Energy vs host on HMC / vs CM | 35.2 / 8.0% | 35.3 / 8.3% | 35.3 / 8.1% | unchanged |
| AA Tb/s, no writes | 0.83 | 0.87 | 0.86 | 1.47 / 1.51 / 1.46 |
| AA Tb/s, arrival writes | 0.42 | 0.41 | 0.42 | 0.80 / 0.78 / 0.79 |
| best host Tb/s, arrival writes | 0.13 | 0.15 | 0.12 | 0.25 / 0.29 / 0.32 |
| AA vs host / vs CM, arrival writes | 3.25 / 1.35x | 2.84 / 1.20x | 3.39 / 1.34x | 3.2 / 2.7 / 2.4x; 1.34 / 1.18 / 1.32x |
| GB/s: AA, host on HMC, host DDR4 | 111, 40, 18.1 | 116, 45, 18.1 | 115, 41, 18.1 | |
Bandwidth shares at the rated clock: AA 35-36% of 320 GB/s, host on HMC 12-14%, DDR4 host 94% of
19.2 GB/s. Best hosts: plain host except ResNet-18 with arrival writes (prefetcher).

## Final ESL letter (`paper/esl/main.tex`, 4 pages): every number and its source

Conventions used in the letter:
- Speed comparisons between designs are in x (> 1x = faster); percentages only for energy,
  bandwidth and remote-access shares, and for a design compared with itself.
- "The host" in comparisons = its fastest configuration (4/16/64 cores, with or without prefetcher)
  for speed, and the 16-core host for energy (host energy differs by < 1% between 16 and 64 cores).
  For dense updates on HMC the fastest host is the 64-core one in all 9 model/K cases.
- Speedups such as 37.9x are over the 1-core DDR4 host running the same update type.
- Main results use DAMOV's clocking (memory ticked per core cycle); key cases repeated at the rated clock.

| Where | Claim | Source |
|---|---|---|
| Abstract, I | 97% of accesses remote for client-major, 64 cores | `remote_frac` 96.9% (31/32) |
| Abstract, IV-A, Table II | 1.9-2.9x vs the 64-core host on HMC, dense, K = 8/32/128 | `hosthmc_raw.txt`, `hosthmc2_raw.txt` (1.88-2.93x) |
| Abstract, Table II | 1.2-2.1x vs client-major, 64 cores | `final_results.csv` (1.22-2.08x) |
| Abstract, Table II | 32-36% less energy than the host on that memory | 16-core HMC host: 32.5-35.8% (64-core host: 32.9-35.9%) |
| Abstract, IV-A | rated clock, arrival writes: 0.41-0.42 Tb/s, 2.8-3.4x the host's rate (0.12-0.15 Tb/s), 1.20-1.35x client-major | `rated_raw.txt` |
| IV-A, Fig. 2 | DDR4 host 6.9x at 16 cores; HMC host 16.0x at 64; client-major 20.6x; ALIGNAGG 37.9x (2.4x the HMC host), 0.2% remote | `final_results.csv`, `hosthmc_raw.txt` |
| IV-A | bandwidth: host 14%, ALIGNAGG 33% of internal bandwidth (DAMOV clocking, 614 GB/s effective) | 84 and 201 GB/s, see bandwidth note above |
| IV-A | fewer cores than units: 87.5% remote at 4 cores, 50% at 16; at 16 cores 7.5x vs 7.8x (HMC host) | `final_results.csv`, `hosthmc_raw.txt` |
| IV-A, Table II | 4.2-5.7x vs the DDR4 host; ALIGNAGG time per word -22% from K = 8 to 128, others within 6% | `final_results.csv` |
| IV-A | rated clock: 2.55-2.83x vs HMC host, 6.1-6.4x vs DDR4 (DDR4 at 94% of 19.2 GB/s), 1.80-1.93x vs client-major | `rated_raw.txt` |
| IV-B | 397 M words (host 16 cores), 386 of 398 M (client-major), 0.73 M (ALIGNAGG); 133.6 / 145.5 / 206.3 mJ; prefetcher adds up to 14% | `final_energy.csv` |
| IV-C, Fig. 3 | top-k ResNet-18: 17.3x / 17.5x; 3.1-3.2x vs HMC host; 1.26-1.34x vs client-major; 29-30% less energy | `final_results.csv`, `hosthmc_raw.txt`, `final_energy.csv` |
| IV-C | all models/K: 1.23-1.38x vs client-major at 10%, 1.15-1.27x at 1% (ResNets) | `final_results.csv` |
| IV-C | MobileNetV2 1%: HMC host 2.4x faster, ALIGNAGG 2.5-4.9x more energy, client-major 1.05-1.15x faster | `hosthmc_raw.txt`, `final_energy.csv` |
| IV-C | fold: 43x less peak memory at K = 128; 1.9x vs HMC host; 26.5% less energy; client-major 1.06-1.15x faster at 64 cores; ALIGNAGG 0.83x at 16 cores | `final_results.csv`, Table III |
| IV-D, Table III | medians of 3 runs where marked; dense 2% at 4 cores; v1 5.74 / 5.88 M cycles; fold row conflicts -63%, time -12%, 0.96x of client-major; sparse -26-28% cycles; 0.65x -> 0.89x (4 cores), 0.95x -> 1.28x (64 cores) | `repeats.csv`, v1ab/v2ab/v1sp/v2sp runs |
| IV-E | in-order: slowdown 17-21% dense, 54-77% sparse/fold; 2.0-2.2x vs OOO HMC host; 1.65-1.71x vs in-order client-major; top-k 1.8-2.2x (ResNets); fold 1.07-1.09x; energy < 1% change except top-k 1% (up to 11%) | `inorder_raw.txt` |
| III | 786 configurations = 576 + 72 + 24 + 72 + 12 + 30 | main, hosthmc, hosthmc2, in-order, arrival, rated |
| III | NDP cores use 15-20% fewer core-seconds than the 16-core host (ResNet-18 508 vs 621 core-ms) | `final_results.csv` |
| III | run-to-run: ALIGNAGG <= 1.4%, client-major <= 3.4%, one fold run 18% fast | `repeats.csv` |
| III | hop penalty 6 / 5 memory cycles (4.8 / 4.0 ns rated), 3.9 hops average for client-major | Step 6, `final_results.csv` |

## Aligned client-major baseline `ndp_cmv` (Step 14, CAL review issue 1; `results/cmv_raw.txt`, `results/cmv_rowstats.txt`)
CMV = client-major buffers (8 kB-aligned, padded) walked by vault (layout 2). CM and AA from `final_results.csv`.
CM/CMV = gain from vault-aware work assignment; CMV/AA = extra gain from Eq. 2's intra-vault order (>1 means AA faster).
| cores | model | K | CM cycles | CMV cycles | AA cycles | CM/CMV | CMV/AA | CMV remote |
|---|---|---|---|---|---|---|---|---|
| 4 | mobilenetv2 | 128 | 649958826 | 498909096 | 495768662 | 1.303 | 1.006 | 87.5% |
| 4 | mobilenetv2 | 32 | 163648705 | 127128610 | 125488536 | 1.287 | 1.013 | 87.5% |
| 4 | mobilenetv2 | 8 | 42658428 | 34158653 | 32948515 | 1.249 | 1.037 | 87.5% |
| 4 | resnet18 | 128 | 2084978814 | 1660698753 | 1651378647 | 1.255 | 1.006 | 87.5% |
| 4 | resnet18 | 32 | 548018762 | 422908396 | 418508547 | 1.296 | 1.011 | 87.5% |
| 4 | resnet18 | 8 | 131458585 | 113048640 | 109928567 | 1.163 | 1.028 | 87.5% |
| 4 | resnet50 | 128 | 5341648869 | 3637298739 | 3610658603 | 1.469 | 1.007 | 87.5% |
| 4 | resnet50 | 32 | 1306748668 | 927038736 | 915088651 | 1.410 | 1.013 | 87.5% |
| 4 | resnet50 | 8 | 262068589 | 249278679 | 240398368 | 1.051 | 1.037 | 87.5% |
| 16 | mobilenetv2 | 128 | 149689146 | 114188118 | 113158003 | 1.311 | 1.009 | 50.1% |
| 16 | mobilenetv2 | 32 | 38749110 | 29328776 | 28738824 | 1.321 | 1.021 | 50.2% |
| 16 | mobilenetv2 | 8 | 10338773 | 8108515 | 7838369 | 1.275 | 1.034 | 50.5% |
| 16 | resnet18 | 128 | 505528782 | 380038339 | 377358003 | 1.330 | 1.007 | 50.1% |
| 16 | resnet18 | 32 | 127318948 | 97348591 | 95858472 | 1.308 | 1.016 | 50.2% |
| 16 | resnet18 | 8 | 32548366 | 26918591 | 26188435 | 1.209 | 1.028 | 50.4% |
| 16 | resnet50 | 128 | 1067959249 | 832698200 | 825137990 | 1.283 | 1.009 | 50.1% |
| 16 | resnet50 | 32 | 276039063 | 221758435 | 210128382 | 1.245 | 1.055 | 49.9% |
| 16 | resnet50 | 8 | 73509008 | 59358547 | 57288357 | 1.238 | 1.036 | 50.4% |
| 64 | mobilenetv2 | 128 | 43968794 | 26248031 | 21088324 | 1.675 | 1.245 | 0.1% |
| 64 | mobilenetv2 | 32 | 10158796 | 6328488 | 5867916 | 1.605 | 1.078 | 0.3% |
| 64 | mobilenetv2 | 8 | 2808987 | 2128048 | 2298106 | 1.320 | 0.926 | 0.7% |
| 64 | resnet18 | 128 | 139378951 | 69918134 | 70358042 | 1.993 | 0.994 | 0.1% |
| 64 | resnet18 | 32 | 34989085 | 18988248 | 19068072 | 1.843 | 0.996 | 0.2% |
| 64 | resnet18 | 8 | 9478714 | 6468420 | 6338049 | 1.465 | 1.021 | 0.5% |
| 64 | resnet50 | 128 | 294879344 | 174318643 | 154847933 | 1.692 | 1.126 | 0.1% |
| 64 | resnet50 | 32 | 74449051 | 49708434 | 43098781 | 1.498 | 1.153 | 0.2% |
| 64 | resnet50 | 8 | 20649012 | 14468142 | 14358111 | 1.427 | 1.008 | 0.5% |

Geomeans CM/CMV: 1.270 (4 cores), 1.279 (16), 1.601 (64), 1.375 (all 27). CMV/AA: 1.017, 1.024, 1.057, 1.033.
Share of AA's gain over CM (log scale) that comes from work assignment: 93% (4), 91% (16), 89% (64 cores).
CMV/AA range: 1.006-1.037 (4), 1.007-1.055 (16), 0.926-1.245 (64; above 1.1 only MobileNetV2 K=128 and ResNet-50 K=32/128).
Run-to-run variation (11a) is about 1.4-3.4%, so 4- and 16-core CMV/AA differences are mostly within noise.
Rated clock (K = 32, 64 cores), cycles CM / CMV / AA: MobileNetV2 18609577 / 11099067 / 10338912,
ResNet-18 63519379 / 34998927 / 32958925, ResNet-50 135889227 / 79419045 / 72638988;
CM/CMV 1.68 / 1.81 / 1.71, CMV/AA 1.074 / 1.062 / 1.093.
Row-buffer hit rate, summed over models and K (hits / (hits+misses+conflicts)):
CM 24.5% / 50.4% / 44.4% (4/16/64 cores), CMV 74.5% / 74.9% / 74.4%, AA 74.6% / 75.0% / 73.8%; rated 64 cores CM 47.0%, CMV 74.5%, AA 73.1%.
So the row-locality gain belongs to the work assignment; CMV and AA have the same hit rate, and at
64 cores CMV even has fewer conflicts (ResNet-50 K=32: AA 13.34M, CMV 12.79M) yet is 15% slower.
Eq. 2's 64-core advantage is not row-buffer locality; likely bank-level parallelism or queueing (not yet measured).

## Energy of AlignAgg (= ndp_cmv; Step 15a; `results/cmv_energy.csv`)
64 cores, dense. Reduction vs the 16-core host on HMC (K = 32: hosthmc; K = 8/128: hosthmc2, both 16
cores without prefetcher) and vs client-major at 64 cores (`final_energy.csv`):
| model | K | AlignAgg mJ | AlignAgg-I mJ | vs host-16 | vs CM |
|---|---|---|---|---|---|
| MobileNetV2 | 8 / 32 / 128 | 12.01 / 40.29 / 153.39 | 12.01 / 40.12 / 152.67 | 32.5 / 34.9 / 35.5% | 6.3 / 7.8 / 8.2% |
| ResNet-18 | 8 / 32 / 128 | 39.78 / 133.71 / 508.97 | 39.63 / 133.56 / 509.03 | 33.3 / 35.2 / 35.8% | 7.1 / 8.1 / 8.5% |
| ResNet-50 | 8 / 32 / 128 | 87.05 / 292.45 / 1112.84 | 86.77 / 292.34 / 1113.18 | 33.2 / 35.2 / 35.8% | 7.0 / 8.0 / 8.4% |
Range 32.5-35.8% ("32-36%"); AlignAgg and AlignAgg-I differ by under 0.5%. ResNet-18 K = 32: AlignAgg
127.7 mJ DRAM of 133.71; at 25 pJ/bit DDR the host uses 371.6 mJ, AlignAgg 64.0% less.
Rated clock (r_cmv): 40.50 / 134.23 / 292.44 mJ (MobileNetV2 / ResNet-18 / ResNet-50, K = 32).

## Static power break-even (CAL round 2; superseded in round 3, see below)
At DAMOV clocking (NOT used in the letter, which mixed runtimes in round 2). Extra static power that would erase AlignAgg's energy saving vs the 16-core host on HMC, none charged
to the host: dE = E_AA x r / (1 - r), P = dE / (64 x T_AA), T_AA = cycles / 2.4 GHz.
| model | K = 8 / 32 / 128 (mW per NDP core) |
|---|---|
| MobileNetV2 | 102 / 128 / 121 |
| ResNet-18 | 115 / 143 / 152 |
| ResNet-50 | 112 / 120 / 133 |
Vs the DDR estimate (371.6 mJ) at DDR5 speed: (371.6 - 134.2) / (64 x 14.6 ms) = 254 mW per core.

Round 3 (used in the letter): one runtime for both limits, AlignAgg at the rated clock, K = 32
(r_cmv cycles / 2.4 GHz: 4.62 / 14.58 / 33.09 ms), none charged to the hosts:
| model | margin vs 16-core host (mJ) | limit (mW per NDP core) |
|---|---|---|
| MobileNetV2 | 21.6 | 73.0 (letter: worst model) |
| ResNet-18 | 72.6 | 77.8 |
| ResNet-50 | 158.9 | 75.0 |
DDR estimate: (371.6 - 134.2) mJ / (64 x 14.58 ms) = 254 mW. Not run: K = 8 at the rated clock
(about 58 mW if scaled by the K = 32 rated/DAMOV time ratio 1.75; not in the letter).

## Final CAL letter (`paper/cal/main.tex`, 4 pages, sent for internal review 22 Dec 2026): every number and its source

Names: AlignAgg = `ndp_cmv` (layout 2, aligned client-major buffers, per-unit traversal; dense only);
AlignAgg-I = `ndp_aa` (layout 1, Eq. 2); AlignAgg (buckets) = the sparse runs of `ndp_aa`;
client-major (CM) = `ndp_cm`. "The host" = fastest host configuration for speed, 16-core host for
energy. Speedups are over the 1-core DDR4 host running the same update type unless a ratio is given.
Ranges for dense 64-core results exclude the K = 128 ResNet rows (dagger, need more than one cube).

| Where | Claim | Source |
|---|---|---|
| Abstract, IV-B, V | 32-36% less energy than the 16-core host on HMC | `results/cmv_energy.csv` vs hosthmc/hosthmc2 energy; table "Energy of AlignAgg" above (32.5-35.8%) |
| Abstract, V | 2.0-2.4x vs the host on HMC, 1.3-1.8x vs CM (64 cores) | `results/cmv_raw.txt` vs `results/hosthmc_raw.txt`, `results/hosthmc2_raw.txt`, `results/final_results.csv`; exact 1.99-2.40 and 1.320-1.843 |
| Table II | per-model speedups vs HMC host, DDR4 host, CM; I = ndp_cmv cycles / ndp_aa cycles; energy reductions | same files; Step 14 and 15a sections above |
| I | ResNet-50 is 102 MB | 25.6 M params x 4 B |
| II-A | 12.5 k scatter-gather entries for ResNet-50 | 102 MB / 8 kB |
| II-D | bucketing on the server 3.5-5x the instructions (34-46 vs 9-10 per pair) | `workloads/fedavg/analysis/bucket_cost.c` (section "Throughput, bandwidth and sparse-path analysis") |
| II-D | most loaded unit at most 3.2% above average | `analysis/skew.c` (max/mean 1.010-1.032) |
| III, footnote | 816 configurations = 576 + 96 + 72 + 12 + 30 + 30 | main sweep; hosthmc + hosthmc2; inorder; arrive; rated; cmv + r_cmv |
| III | 2.0x / 1.92x faster than rated (DDR4 / HMC) | Step 12 clock test |
| III | NDP cores use 15-20% fewer core-seconds than the 16-core host | `results/final_results.csv` time x cores |
| III | runs vary by at most 3.4% (one fold run 18%) | `results/repeats.csv` |
| Fig. 2 | host DDR4 1.00/3.54/6.86/6.84; +pref 1.83/6.36/6.72/6.20; host HMC 3.90/7.75/15.95; CM 0.40/1.32/5.67/20.65; AlignAgg-I 0.41/1.73/7.54/37.89; AlignAgg 1.71/7.42/38.05 | `results/final_results.csv`, `results/hosthmc_raw.txt`, `results/cmv_raw.txt` |
| IV-A | DDR4 host saturates at 16 cores (6.9x); HMC host 16.0x at 64 cores, 14% of internal bandwidth | Fig. 2 data; section "Throughput, bandwidth ..." |
| IV-A | CM remote accesses 31 of 32 (96.9%) | `final_results.csv` remote_frac |
| IV-A | AlignAgg 2.4x the host, 33% of internal bandwidth | 38.05 / 15.95; bandwidth from words moved / time vs 320 GB/s |
| IV-A | 50 requests in the vault controllers (1.6 per vault), 2.8 cycles queueing | `results/limits_15b.txt` |
| IV-A | 16 cores: AlignAgg 4% slower than the HMC host (7.4x vs 7.8x) | Fig. 2 data (7.42 vs 7.75) |
| IV-A | rated clock: 2.40-2.59x over the best host on HMC | `results/rated_raw.txt` and r_cmv lines of `results/cmv_raw.txt` |
| IV-A | in-order (AlignAgg-I only): 2.0-2.2x vs HMC host, 1.65-1.71x vs in-order CM | `results/inorder_raw.txt` |
| IV-A | AlignAgg-I over AlignAgg 0.93-1.25x, mean 1.06x | Table II column I |
| IV-B | host moves every word over its interface; CM 97% between units; AlignAgg 0.2% of requests remote | `final_results.csv` words_moved (397 M host, 386 of 398 M CM); `cmv_raw.txt` remote_frac 0.0023 |
| IV-B | AlignAgg 127.7 of 133.7 mJ in DRAM/logic layer; CM 12.4 of 145.5 mJ on the network; host 127.2 DRAM + 25.4 links + 53.7 caches = 206.3 mJ | `cmv_energy.csv`, `final_energy.csv`; host split: 12.72 Gbit x 10 pJ/bit and x 2 pJ/bit |
| IV-B | 25 pJ/bit DDRx -> host 371.6 mJ, AlignAgg 64% less | Larimi et al. [23]; 12.72 Gbit x 25 pJ + 53.7 mJ caches |
| IV-C, Fig. 3 | top-k ResNet-18: 3.1-3.2x vs host, 1.26-1.34x vs CM (17.3 / 17.5 vs 5.6 / 5.5 and 13.7 / 13.1) | `final_results.csv` |
| IV-C | MobileNetV2 top-k 1%: host 2.4x faster | `final_results.csv` |
| IV-C, Fig. 3 | fold: AlignAgg-I 1.9x the host (28.2 / 14.9); CM 1.06-1.15x faster than AlignAgg-I at 64 cores (exact 1.069-1.146: the letter should say 1.07-1.15, not yet changed); AlignAgg-I 6.4-7.3% less energy than CM fold | `final_results.csv`, `final_energy.csv` (64 cores, 9 cases) |
| Fig. 3 | normalized to the best host: CM 1.29 / 2.45 / 2.38 / 2.09; AlignAgg 2.38 / 3.09 / 3.18 / 1.89 (dense, top-k 1%, top-k 10%, fold) | 20.6, 38.1 / 16.0; 13.7, 17.3 / 5.6; 13.1, 17.5 / 5.5; 31.1, 28.2 / 14.9 |
| Table III, IV-D | v1 vs rules cycles; fold row conflicts -63%, time -12%, 0.96x of CM; sparse -26-28% cycles, 0.65 -> 0.89x (4 cores), 0.95 -> 1.28x (64 cores) | Step 9 A/B runs (v1ab, v2ab, v1sp, v2sp, v2sp2); `results/repeats.csv` for the medians |
| IV-E | DDR5-4800 x 12 = 461 GB/s; 1.5 GB in 3.3 ms; AlignAgg 14.6 ms at the rated clock | 1.5 GB / 461 GB/s; r_cmv ResNet-18 34.999 M cycles / 2.4 GHz |
| IV-E | 400 Gb/s port = 50 GB/s read, 11% of the socket | 50 / 461 |
| IV-E | static power limits 73 mW and 254 mW | round-3 table above |
| IV-E | K = 128 ResNet: 6.0 and 13.2 GB | (K + 1) x padded d x 4 B |
