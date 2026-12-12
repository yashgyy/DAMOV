# ALIGNAGG on DAMOV-SIM: Progress

Tracks where the implementation stands. The code and tests for each step are in
[`IMPLEMENTATION_GUIDE.md`](IMPLEMENTATION_GUIDE.md).

**Status key:** Not started · In progress · Waiting for you · Done

## Steps

| # | Step | Status | Tests | Done on |
|---|---|---|---|---|
| 1 | Dense FedAvg workload: client-major and ALIGNAGG layouts | Waiting for you | `make test` → 411 checks + end-to-end | — |
| 2 | Verify the address-to-vault mapping and thread-to-core pinning in ZSim | Not started | — | — |
| 3 | Extensions: fold-on-arrival and sparse top-k | Not started | — | — |
| 4 | Register the workload with DAMOV-SIM (command file, configs) | Not started | — | — |
| 5 | Remote-access accounting and 64-core mapping in Ramulator | Not started | — | — |
| 6 | Run the sweep | Not started | — | — |
| 7 | Extract metrics and energy, fill in the paper | Not started | — | — |

## Step log

### Step 1: Dense FedAvg workload

- **Prepared:** 2026-12-10. Code and tests written, and verified in the cloud session:
  `411 checks passed, 0 failed`, end-to-end checksums match.
- **Planted-bug check:** a block placed in the wrong vault fails 4 checks; skipping units
  when T < 32 fails 90 checks. The tests catch both.
- **Reference files on this branch:** `workloads/fedavg/` (identical to the guide).
- **Your local run:** _pending: paste the last lines of `make test` here._
- **Changes made:**
  - Added `workloads/fedavg/fedavg.c`
  - Added `workloads/fedavg/test_step1.c`
  - Added `workloads/fedavg/Makefile`

## Decisions

| Date | Decision | Reason |
|---|---|---|
| 2026-12-10 | Keep DAMOV's default address mapping (`RoCoBaVa`) and build ALIGNAGG's unit regions from 256 B blocks with vault bits = p | needs no simulator change, and leaves the baselines exactly as DAMOV defines them |
| 2026-12-10 | Use DAMOV's existing NoC hop model (`sim.networkOverhead`) as the remote-access penalty | it already exists; no new penalty code |
| 2026-12-10 | Compile with `-march=x86-64` (SSE2 only) | the Pin version ZSim uses may not decode AVX |

## Open issues

- Thread t must run on core t inside ZSim (to be verified in Step 2).
- 64 NDP cores with 32 vaults: the hop model assumes one core per vault (to be fixed in Step 5).
- ResNet-50 with K = 128 needs about 13 GB; the configurations will be scaled down in Step 6.
- DAMOV prints no energy directly; an energy model is needed in Step 7.
