# ALIGNAGG: numbers for the paper

Source: `docs/alignagg/results/final_results.csv` (576 runs; ALIGNAGG = `fedavg_v2`, tag `aav2`;
other designs from `main`). Speedup = time of the 1-core host run (same model, K, variant) / time.

## Placeholders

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
- Fold: client-major is 6-15% faster at 64 cores (up to 28% at 4 cores) (in-vault row conflicts); the paper claims only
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
- Bandwidth (ResNet-18, K=32, 64 cores): host on HMC 84 GB/s (26% of 320 GB/s internal),
  ALIGNAGG 201 GB/s (63%). Client-major remote share 96.9% (31/32).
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
Two 400 Gb/s ports = 0.8 Tb/s. Configurations in the letter: 744 + 12 = 756.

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
