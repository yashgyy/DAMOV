# ALIGNAGG on DAMOV-SIM: Implementation Guide

A running log of every change needed to implement and evaluate
*"Index-Aligned Near-Data Aggregation for Federated Averaging"* (ALIGNAGG)
in this DAMOV repository. Steps are added one at a time, as each is completed.

## Progress

| Step | What | Status |
|---|---|---|
| 1 | Dense FedAvg workload: client-major and ALIGNAGG layouts | In progress |
| 2 | Verify the address-to-vault mapping and thread-to-core pinning | Pending |
| 3 | Extensions: fold-on-arrival and sparse top-k | Pending |
| 4 | Register the workload with DAMOV-SIM (command file, configs) | Pending |
| 5 | Remote-access accounting and the 64-core mapping in Ramulator | Pending |
| 6 | Run the sweep | Pending |
| 7 | Extract metrics and energy, fill in the paper | Pending |

## Background: facts about DAMOV this design relies on

These come from the code in this repository and decide how the layout must be built.

- **Vault interleaving is fine-grained.** `simulator/ramulator/HMC_Memory.h` (function `send`,
  default addressing `RoCoBaVa`) takes the lowest bits above the 256 B block offset as the
  vault number. With 32 vaults: `vault = (addr >> 8) & 31`. A contiguous array is therefore
  striped across all 32 vaults every 8 KB, so "a region of d/P words in unit p" must be
  built from 256 B blocks whose vault bits equal p, not from one contiguous range.
- **A PIM core's home vault is its core id.** The NoC hop model in the same function uses
  `req.coreid` as the origin vault on a 6×6 mesh. Thread t must run on core t.
- **The remote-access penalty already exists.** When `sim.networkOverhead = true`, Ramulator
  adds Manhattan-distance hops (6 cycles/hop for reads, 5 for writes). This is the paper's
  "[t] ns" penalty.
- **Code before the ROI is not simulated.** The templates use `startFastForwarded = True`, so
  input generation and placement (the "receive path") run fast-forwarded and only the
  region between `zsim_roi_begin()` and `zsim_roi_end()` is measured. This matches the paper,
  which writes updates into memory before the measured region.

---

## Step 1: Dense FedAvg workload with both layouts

**Goal:** one benchmark binary that aggregates K client updates of d parameters, with a
command-line switch between the client-major baseline and the ALIGNAGG layout. Only the
aggregation loop is inside the ROI.

### Files to add

```
workloads/fedavg/fedavg.c
workloads/fedavg/Makefile
```

`workloads/` is the folder created by `get_workloads.sh` at the repository root
(next to `simulator/`). Create `fedavg/` inside it.

### Layout design

- d is rounded up to whole blocks (64 floats = 256 B), then to whole rows of 32 blocks,
  so every unit gets the same share.
- Global block `b` belongs to unit `p = b % 32`. Because the result buffer `w` is
  8 KB-aligned, block `b` of `w` already sits in vault `p`.
- **Client-major:** `U[k][i]`. Thread t aggregates a contiguous slice of blocks, so it reads
  from every vault.
- **ALIGNAGG:** client k's block b is stored at
  `((row*K + k)*32 + p) * 64` floats, where `row = b / 32`. That address has vault bits = p,
  so all K operands of a block and its result are in the same vault.
- Work assignment in ALIGNAGG: with T ≤ 32 threads, thread t takes units t, t+T, …
  With T > 32 (T a multiple of 32), threads t, t+32, … share unit t%32 and split its rows.
- Both layouts sum the clients in the same order, so their checksums are bit-identical.

### `workloads/fedavg/fedavg.c`

```c
/*
 * fedavg.c: FedAvg aggregation kernel for DAMOV-SIM (ALIGNAGG study).
 *   w[i] = sum_k alpha_k * u_k[i]
 * usage: ./fedavg THREADS LAYOUT D K
 *   LAYOUT 0 = client-major (baseline), 1 = ALIGNAGG (index-aligned)
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <omp.h>
#include "zsim_hooks.h"

#define P           32                        /* HMC vaults = NDP units      */
#define BLOCK_BYTES 256                       /* vault interleave (maxblock) */
#define BLOCK_W     (BLOCK_BYTES / sizeof(float))   /* 64 floats per block  */
#define ALIGN_BYTES (P * BLOCK_BYTES)         /* 8 KB: one block per vault   */

enum { LAYOUT_CLIENT_MAJOR = 0, LAYOUT_ALIGNAGG = 1 };

static void *xalloc(size_t bytes) {
    void *ptr = NULL;
    if (posix_memalign(&ptr, ALIGN_BYTES, bytes) != 0) {
        perror("posix_memalign");
        exit(1);
    }
    memset(ptr, 0, bytes);          /* touch every page before the ROI */
    return ptr;
}

/* ALIGNAGG placement: offset (in floats) of block b of client k.
 * Its vault bits equal b % P, so unit p holds every client's copy of block b. */
static inline size_t align_off(size_t b, size_t k, size_t K) {
    size_t row = b / P, p = b % P;
    return ((row * K + k) * P + p) * BLOCK_W;
}

/* Deterministic update values, so both layouts can be compared. */
static inline float gen(size_t k, size_t i) {
    return (float)((k * 31 + i * 7) % 1000) * 1e-3f;
}

/* Aggregate one block: dst = sum_k alpha[k] * src_k. */
static inline void agg_block(float *restrict dst, const float *restrict U,
                             const float *restrict alpha, size_t b,
                             size_t K, size_t dp, int layout) {
    float acc[BLOCK_W];
    for (size_t j = 0; j < BLOCK_W; j++) acc[j] = 0.0f;
    for (size_t k = 0; k < K; k++) {
        const float *src = (layout == LAYOUT_ALIGNAGG)
                         ? U + align_off(b, k, K)
                         : U + k * dp + b * BLOCK_W;
        const float a = alpha[k];
        for (size_t j = 0; j < BLOCK_W; j++) acc[j] += a * src[j];
    }
    for (size_t j = 0; j < BLOCK_W; j++) dst[j] = acc[j];
}

int main(int argc, char **argv) {
    if (argc < 5) {
        fprintf(stderr, "usage: %s THREADS LAYOUT(0=client-major,1=alignagg) D K\n", argv[0]);
        return 1;
    }
    int    T      = atoi(argv[1]);
    int    layout = atoi(argv[2]);
    size_t d      = strtoull(argv[3], NULL, 10);
    size_t K      = strtoull(argv[4], NULL, 10);

    if (T > P && T % P != 0) {
        fprintf(stderr, "THREADS above %d must be a multiple of %d\n", P, P);
        return 1;
    }

    /* Round d up to whole rows of P blocks. */
    size_t nblk = (d + BLOCK_W - 1) / BLOCK_W;
    nblk = (nblk + P - 1) / P * P;
    size_t dp   = nblk * BLOCK_W;
    size_t rows = nblk / P;

    omp_set_num_threads(T);
    printf("fedavg: layout=%s T=%d d=%zu (padded %zu) K=%zu, %.1f MB of updates\n",
           layout == LAYOUT_ALIGNAGG ? "alignagg" : "client-major",
           T, d, dp, K, (double)K * dp * sizeof(float) / 1e6);

    /* Client weights alpha_k = n_k / n. */
    float *alpha = malloc(K * sizeof(float));
    double n = 0;
    for (size_t k = 0; k < K; k++) n += 100 + (k % 50);
    for (size_t k = 0; k < K; k++) alpha[k] = (float)((100 + (k % 50)) / n);

    float *U = xalloc(K * dp * sizeof(float));
    float *w = xalloc(dp * sizeof(float));

    /* Receive path (not measured): write each client's update to its slots. */
    #pragma omp parallel for schedule(static)
    for (size_t k = 0; k < K; k++) {
        for (size_t b = 0; b < nblk; b++) {
            float *dst = (layout == LAYOUT_ALIGNAGG)
                       ? U + align_off(b, k, K)
                       : U + k * dp + b * BLOCK_W;
            for (size_t j = 0; j < BLOCK_W; j++) dst[j] = gen(k, b * BLOCK_W + j);
        }
    }

    double t0 = omp_get_wtime();
    zsim_roi_begin();

    if (layout == LAYOUT_CLIENT_MAJOR) {
        /* Baseline: contiguous slice of blocks per thread; operands in every vault. */
        #pragma omp parallel for schedule(static)
        for (size_t b = 0; b < nblk; b++)
            agg_block(w + b * BLOCK_W, U, alpha, b, K, dp, layout);
    } else {
        /* ALIGNAGG: thread t works on the unit(s) in its own vault. */
        #pragma omp parallel
        {
            int t = omp_get_thread_num();
            size_t share = (T > P) ? (size_t)(T / P) : 1;  /* threads per unit */
            size_t sub   = (T > P) ? (size_t)(t / P) : 0;  /* this thread's share */
            size_t step  = (T < P) ? (size_t)T : P;
            for (size_t p = t % P; p < P; p += step)
                for (size_t r = sub; r < rows; r += share) {
                    size_t b = r * P + p;
                    agg_block(w + b * BLOCK_W, U, alpha, b, K, dp, layout);
                }
        }
    }

    zsim_roi_end();
    double t1 = omp_get_wtime();

    /* Checksum (not measured): must be identical for both layouts. */
    double sum = 0;
    for (size_t i = 0; i < d; i++) sum += w[i];
    printf("checksum=%.6f time=%.3f ms\n", sum, (t1 - t0) * 1e3);

    free(U); free(w); free(alpha);
    return 0;
}
```

### `workloads/fedavg/Makefile`

```make
CC      ?= gcc
HOOKS   := ../../simulator/misc/hooks
# Plain x86-64 (SSE2): the Pin version used by ZSim may not decode AVX/AVX-512.
CFLAGS  := -O3 -fopenmp -march=x86-64 -I$(HOOKS)

fedavg: fedavg.c
	$(CC) $(CFLAGS) -o $@ $<

clean:
	rm -f fedavg
```

The recipe lines under `fedavg:` and `clean:` must start with a **tab**, not spaces.

### Check it (natively, no simulator yet)

```bash
cd workloads/fedavg && make
```

```bash
./fedavg 4 0 1000000 8
```

```bash
./fedavg 4 1 1000000 8
```

**Pass condition:** both runs print the same `checksum`. Outside ZSim the hooks only print
`[HOOKS] ROI begin/end`, which is expected.

### Notes and known limitations

- **Memory size:** K × d × 4 bytes. ResNet-50 (d ≈ 25.6M) with K = 128 is ≈ 13 GB.
  Simulations are capped by instruction count anyway, so the large configurations can use a
  smaller K or be documented as scaled down.
- **Fewer threads than vaults (T < 32):** in ALIGNAGG, thread t also handles units t+T, …,
  whose data sits in other vaults. Those accesses are remote. This follows from having fewer
  NDP cores than units, not from the layout, and should be stated when reporting results.
- **Model sizes for D:** MobileNetV2 ≈ 3,504,872; ResNet-18 ≈ 11,689,512;
  ResNet-50 ≈ 25,557,032 (torchvision parameter counts).
