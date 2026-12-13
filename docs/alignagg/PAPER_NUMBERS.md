# ALIGNAGG: numbers for the paper

Source: `docs/alignagg/results/final_results.csv` (576 runs; ALIGNAGG = `fedavg_v2`, tag `aav2`;
other designs from `main`). Speedup = time of the 1-core host run (same model, K, variant) / time.

## Placeholders

| Placeholder | Value | Where it comes from |
|---|---|---|
| Abstract [X]x over a [16]-core host | **5.5x** (ResNet-18, K = 32, dense; ALIGNAGG 64 cores vs host 16 cores) | 37.89 / 6.86. Range over all 9 dense model/K cases: 4.2x-6.8x |
| Abstract / Sec. IV [Y%] energy | **open** (see Energy) | |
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
- Fold: client-major is 6-13% faster at 64 cores (in-vault row conflicts); the paper claims only
  the memory saving for fold, which holds (43x).
- Below 32 cores a core owns several vaults: ALIGNAGG is 87.5% remote at 4 cores and 50% at 16;
  at 4 cores NDP (1.73x) is behind the host (3.54x).
- 1 NDP core is 0.41x of 1 host core (simple in-order-class core, L1 only).

## Energy (open)

Model: E = instructions x E_instr + DRAM bits x E_array + movement (host: bits x E_offchip;
NDP: bits x E_tsv + hops x 512 x E_hop). The reduction depends strongly on the parameters
(ResNet-18, K = 32, dense, ALIGNAGG 64 cores vs host 16 cores):

| Set | E_instr host/NDP | E_array | E_offchip | E_tsv | E_hop | Reduction | Dense range |
|---|---|---|---|---|---|---|---|
| A placeholders | 100 / 50 | 2 | 15 | 1 | 0.5 | 75.6% | 69.8-76.1% |
| B HMC paper (DDR3 65 pJ/bit total, HMC DRAM 3.7) | 100 / 50 | 3.7 | 61.3 | 0 | 0.5 | 91.7% | 90.0-91.8% |
| C conservative | 100 / 50 | 3.7 | 10 | 2 | 2 | 55.1% | 47.6-55.9% |

Needed: parameters verified in the primary sources (DAMOV [4] energy model; Jeddeloh & Keeth,
VLSI 2012), then one value for [Y%].
