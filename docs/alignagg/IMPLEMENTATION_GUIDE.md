# ALIGNAGG on DAMOV-SIM: Implementation Guide

A step-by-step record of **every code change** needed to implement and evaluate
*"Index-Aligned Near-Data Aggregation for Federated Averaging"* (ALIGNAGG) in this
DAMOV repository. Each step lists the files to add or edit, their full contents,
and the unit tests that must pass before moving to the next step.

Progress and status are tracked separately in [`PROGRESS.md`](PROGRESS.md).

## How to use this guide

1. Do one step at a time, in order.
2. Make the changes exactly as listed (full file contents are given).
3. Run that step's tests. Move on only when they print `PASSED`.
4. Record the result in `PROGRESS.md`.

## Background: facts about DAMOV this design relies on

These come from the code in this repository and decide how the layout is built.

- **Vault interleaving is fine-grained.** `simulator/ramulator/HMC_Memory.h` (function `send`,
  default addressing `RoCoBaVa`) uses the lowest bits above the 256 B block offset as the
  vault number. With 32 vaults: `vault = (addr >> 8) & 31`. A contiguous array is striped
  across all 32 vaults every 8 KB, so "unit p's region" must be built from the 256 B blocks
  whose vault bits equal p, not from one contiguous range.
- **A PIM core's home vault is its core id.** The NoC hop model in the same function uses
  `req.coreid` as the origin vault on a 6×6 mesh, so thread t must run on core t.
- **The remote-access penalty already exists.** With `sim.networkOverhead = true`, Ramulator
  adds Manhattan-distance hops (6 cycles per hop for reads, 5 for writes). This is the
  paper's "[t] ns" penalty.
- **Code before the ROI is not simulated.** The templates set `startFastForwarded = True`, so
  input generation and placement (the "receive path") are fast-forwarded. Only the region
  between `zsim_roi_begin()` and `zsim_roi_end()` is measured, as in the paper.

---

## Step 1: Dense FedAvg workload with both layouts

**Goal:** one benchmark binary that aggregates K client updates of d parameters
(`w = Σ αₖ·uₖ`), with a switch between the client-major baseline and the ALIGNAGG
layout. Only the aggregation is inside the ROI.

### Files

| Action | File |
|---|---|
| Add | `workloads/fedavg/fedavg.c` (the benchmark) |
| Add | `workloads/fedavg/test_step1.c` (unit tests) |
| Add | `workloads/fedavg/Makefile` |

`workloads/` is the folder `get_workloads.sh` creates at the repository root, next to
`simulator/`. Create `fedavg/` inside it.

### Design

- d is rounded up to whole 256 B blocks (64 floats), then to whole rows of 32 blocks, so
  every unit gets the same share (`padded_blocks`).
- Global block `b` belongs to unit `p = b % 32`. Because `w` is 8 KB-aligned, block `b` of
  `w` already sits in vault `p`.
- **Client-major (`LAYOUT 0`):** `U[k][i]`. Thread t aggregates a contiguous slice of blocks,
  so it reads from every vault.
- **ALIGNAGG (`LAYOUT 1`):** client k's block b is stored at `((row·K + k)·32 + p)·64` floats,
  with `row = b/32` (`align_off`). That address has vault bits = p, so all K operands of a
  block and its result are in one vault.
- **Work assignment (ALIGNAGG):** with T ≤ 32 threads, thread t takes units t, t+T, …; with
  T > 32 (a multiple of 32), threads t, t+32, … share unit t % 32 and split its rows.
- Both layouts add the clients in the same order, so their results are bit-identical.
- `FEDAVG_ON_BLOCK(t, b)` is an empty macro in the benchmark. The tests redefine it to record
  which thread aggregated which block. `FEDAVG_NO_MAIN` lets the tests `#include` the file.

### `workloads/fedavg/fedavg.c`

```c
/*
 * fedavg.c: FedAvg aggregation kernel for DAMOV-SIM (ALIGNAGG study).
 *   w[i] = sum_k alpha_k * u_k[i]
 * usage: ./fedavg THREADS LAYOUT D K
 *   LAYOUT 0 = client-major (baseline), 1 = ALIGNAGG (index-aligned)
 *
 * Build with -DFEDAVG_NO_MAIN to include this file in the unit tests.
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

/* Test hook: called once per aggregated block with (thread, block).
 * Empty in the real benchmark, so it adds no instructions to the ROI. */
#ifndef FEDAVG_ON_BLOCK
#define FEDAVG_ON_BLOCK(t, b) ((void)0)
#endif

static void *xalloc(size_t bytes) {
    void *ptr = NULL;
    if (posix_memalign(&ptr, ALIGN_BYTES, bytes) != 0) {
        perror("posix_memalign");
        exit(1);
    }
    memset(ptr, 0, bytes);          /* touch every page before the ROI */
    return ptr;
}

/* Vault that holds a byte offset from an 8 KB-aligned base. */
static inline size_t vault_of(size_t byte_off) {
    return (byte_off / BLOCK_BYTES) % P;
}

/* Round d up to whole rows of P blocks; returns the number of blocks. */
static inline size_t padded_blocks(size_t d) {
    size_t nblk = (d + BLOCK_W - 1) / BLOCK_W;
    return (nblk + P - 1) / P * P;
}

/* ALIGNAGG placement: offset (in floats) of block b of client k.
 * Its vault bits equal b % P, so unit p holds every client's copy of block b. */
static inline size_t align_off(size_t b, size_t k, size_t K) {
    size_t row = b / P, p = b % P;
    return ((row * K + k) * P + p) * BLOCK_W;
}

/* Offset (in floats) of block b of client k in either layout. */
static inline size_t block_off(size_t b, size_t k, size_t K, size_t dp, int layout) {
    return (layout == LAYOUT_ALIGNAGG) ? align_off(b, k, K) : k * dp + b * BLOCK_W;
}

/* Deterministic update values, so both layouts can be compared. */
static inline float gen(size_t k, size_t i) {
    return (float)((k * 31 + i * 7) % 1000) * 1e-3f;
}

/* Client weights alpha_k = n_k / n. */
static void make_alpha(float *alpha, size_t K) {
    double n = 0;
    for (size_t k = 0; k < K; k++) n += 100 + (k % 50);
    for (size_t k = 0; k < K; k++) alpha[k] = (float)((100 + (k % 50)) / n);
}

/* Receive path (not measured): write each client's update to its slots. */
static void fedavg_place(float *U, size_t K, size_t nblk, size_t dp, int layout) {
    #pragma omp parallel for schedule(static)
    for (size_t k = 0; k < K; k++)
        for (size_t b = 0; b < nblk; b++) {
            float *dst = U + block_off(b, k, K, dp, layout);
            for (size_t j = 0; j < BLOCK_W; j++) dst[j] = gen(k, b * BLOCK_W + j);
        }
}

/* Aggregate one block: dst = sum_k alpha[k] * src_k. */
static inline void agg_block(float *restrict dst, const float *restrict U,
                             const float *restrict alpha, size_t b,
                             size_t K, size_t dp, int layout) {
    float acc[BLOCK_W];
    for (size_t j = 0; j < BLOCK_W; j++) acc[j] = 0.0f;
    for (size_t k = 0; k < K; k++) {
        const float *src = U + block_off(b, k, K, dp, layout);
        const float a = alpha[k];
        for (size_t j = 0; j < BLOCK_W; j++) acc[j] += a * src[j];
    }
    for (size_t j = 0; j < BLOCK_W; j++) dst[j] = acc[j];
}

/* The measured kernel. T > P requires T to be a multiple of P. */
static void fedavg_aggregate(float *w, const float *U, const float *alpha,
                             size_t K, size_t nblk, size_t dp, int T, int layout) {
    size_t rows = nblk / P;
    if (layout == LAYOUT_CLIENT_MAJOR) {
        /* Baseline: contiguous slice of blocks per thread; operands in every vault. */
        #pragma omp parallel for schedule(static) num_threads(T)
        for (size_t b = 0; b < nblk; b++) {
            FEDAVG_ON_BLOCK(omp_get_thread_num(), b);
            agg_block(w + b * BLOCK_W, U, alpha, b, K, dp, layout);
        }
    } else {
        /* ALIGNAGG: thread t works on the unit(s) in its own vault. */
        #pragma omp parallel num_threads(T)
        {
            int t = omp_get_thread_num();
            size_t share = (T > P) ? (size_t)(T / P) : 1;  /* threads per unit   */
            size_t sub   = (T > P) ? (size_t)(t / P) : 0;  /* this thread's rows */
            size_t step  = (T < P) ? (size_t)T : P;
            for (size_t p = t % P; p < P; p += step)
                for (size_t r = sub; r < rows; r += share) {
                    size_t b = r * P + p;
                    FEDAVG_ON_BLOCK(t, b);
                    agg_block(w + b * BLOCK_W, U, alpha, b, K, dp, layout);
                }
        }
    }
}

#ifndef FEDAVG_NO_MAIN
int main(int argc, char **argv) {
    if (argc < 5) {
        fprintf(stderr, "usage: %s THREADS LAYOUT(0=client-major,1=alignagg) D K\n", argv[0]);
        return 1;
    }
    int    T      = atoi(argv[1]);
    int    layout = atoi(argv[2]);
    size_t d      = strtoull(argv[3], NULL, 10);
    size_t K      = strtoull(argv[4], NULL, 10);

    if (T < 1 || (T > P && T % P != 0)) {
        fprintf(stderr, "THREADS must be 1..%d or a multiple of %d\n", P, P);
        return 1;
    }

    size_t nblk = padded_blocks(d);
    size_t dp   = nblk * BLOCK_W;
    omp_set_num_threads(T);
    printf("fedavg: layout=%s T=%d d=%zu (padded %zu) K=%zu, %.1f MB of updates\n",
           layout == LAYOUT_ALIGNAGG ? "alignagg" : "client-major",
           T, d, dp, K, (double)K * dp * sizeof(float) / 1e6);

    float *alpha = malloc(K * sizeof(float));
    make_alpha(alpha, K);
    float *U = xalloc(K * dp * sizeof(float));
    float *w = xalloc(dp * sizeof(float));

    fedavg_place(U, K, nblk, dp, layout);

    double t0 = omp_get_wtime();
    zsim_roi_begin();
    fedavg_aggregate(w, U, alpha, K, nblk, dp, T, layout);
    zsim_roi_end();
    double t1 = omp_get_wtime();

    /* Checksum (not measured): must be identical for both layouts. */
    double sum = 0;
    for (size_t i = 0; i < d; i++) sum += w[i];
    printf("checksum=%.6f time=%.3f ms\n", sum, (t1 - t0) * 1e3);

    free(U); free(w); free(alpha);
    return 0;
}
#endif
```

### `workloads/fedavg/test_step1.c`

```c
/*
 * test_step1.c: unit tests for Step 1 (layouts and dense aggregation).
 * Build and run: make test
 */
#include <math.h>

/* Record which thread aggregated each block, and how many times. */
static int *g_owner;
static int *g_count;
#define FEDAVG_ON_BLOCK(t, b) do {                 \
        g_owner[(b)] = (t);                        \
        _Pragma("omp atomic") g_count[(b)]++;      \
    } while (0)

#define FEDAVG_NO_MAIN
#include "fedavg.c"

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...) do {                                        \
        if (cond) { g_pass++; }                                      \
        else { g_fail++; printf("  FAIL %s:%d: ", __FILE__, __LINE__); \
               printf(__VA_ARGS__); printf("\n"); }                  \
    } while (0)

/* T1: padding gives whole rows of P blocks and covers d. */
static void test_padding(void) {
    printf("T1 padding\n");
    size_t ds[] = {1, 63, 64, 65, 2048, 2049, 1000000, 11689512};
    for (size_t i = 0; i < sizeof ds / sizeof *ds; i++) {
        size_t nblk = padded_blocks(ds[i]);
        CHECK(nblk % P == 0, "d=%zu: nblk=%zu not a multiple of P", ds[i], nblk);
        CHECK(nblk * BLOCK_W >= ds[i], "d=%zu: padded size too small", ds[i]);
        CHECK(nblk * BLOCK_W < ds[i] + P * BLOCK_W, "d=%zu: padded more than one row", ds[i]);
    }
}

/* T2: every ALIGNAGG operand block of block b sits in vault b % P,
 *     and so does block b of the result w. */
static void test_vault_locality(void) {
    printf("T2 vault locality\n");
    size_t Ks[] = {1, 3, 8, 32};
    size_t nblk = 4 * P;
    for (size_t ki = 0; ki < 4; ki++) {
        size_t K = Ks[ki], bad = 0;
        for (size_t b = 0; b < nblk; b++)
            for (size_t k = 0; k < K; k++) {
                size_t byte = align_off(b, k, K) * sizeof(float);
                for (size_t j = 0; j < BLOCK_BYTES; j += 64)   /* every cache line */
                    if (vault_of(byte + j) != b % P) bad++;
            }
        CHECK(bad == 0, "K=%zu: %zu operand lines outside their unit", K, bad);
    }
    size_t bad = 0;
    for (size_t b = 0; b < nblk; b++)
        if (vault_of(b * BLOCK_BYTES) != b % P) bad++;
    CHECK(bad == 0, "%zu result blocks outside their unit", bad);
}

/* T3: the client-major baseline really is spread: a client's buffer covers all vaults. */
static void test_client_major_spread(void) {
    printf("T3 client-major spreads over all vaults\n");
    size_t K = 8, nblk = 4 * P, dp = nblk * BLOCK_W;
    int seen[P] = {0};
    for (size_t b = 0; b < nblk; b++)
        seen[vault_of(block_off(b, 0, K, dp, LAYOUT_CLIENT_MAJOR) * sizeof(float))] = 1;
    int n = 0;
    for (int p = 0; p < P; p++) n += seen[p];
    CHECK(n == P, "client 0 touches %d vaults, expected %d", n, P);
}

/* T4: ALIGNAGG placement is a bijection onto [0, K*dp): no overlap, no gap. */
static void test_bijection(void) {
    printf("T4 placement is a bijection\n");
    size_t Ks[] = {1, 5, 16};
    for (size_t ki = 0; ki < 3; ki++) {
        size_t K = Ks[ki], nblk = 3 * P, slots = K * nblk;
        char *used = calloc(slots, 1);
        size_t dup = 0, oob = 0, misaligned = 0;
        for (size_t b = 0; b < nblk; b++)
            for (size_t k = 0; k < K; k++) {
                size_t off = align_off(b, k, K);
                if (off % BLOCK_W) { misaligned++; continue; }
                size_t s = off / BLOCK_W;
                if (s >= slots) { oob++; continue; }
                if (used[s]++) dup++;
            }
        size_t unused = 0;
        for (size_t s = 0; s < slots; s++) unused += !used[s];
        CHECK(dup == 0 && oob == 0 && misaligned == 0 && unused == 0,
              "K=%zu: dup=%zu oob=%zu misaligned=%zu unused=%zu",
              K, dup, oob, misaligned, unused);
        free(used);
    }
}

/* Run both layouts for (d, K, T) and compare with a double-precision reference. */
static void check_aggregate(size_t d, size_t K, int T) {
    size_t nblk = padded_blocks(d), dp = nblk * BLOCK_W;
    float *alpha = malloc(K * sizeof(float));
    make_alpha(alpha, K);
    float *w[2];
    g_owner = malloc(nblk * sizeof(int));
    g_count = malloc(nblk * sizeof(int));

    for (int layout = 0; layout < 2; layout++) {
        float *U = xalloc(K * dp * sizeof(float));
        w[layout] = xalloc(dp * sizeof(float));
        for (size_t i = 0; i < dp; i++) w[layout][i] = NAN;   /* catch missed blocks */
        memset(g_count, 0, nblk * sizeof(int));
        fedavg_place(U, K, nblk, dp, layout);
        fedavg_aggregate(w[layout], U, alpha, K, nblk, dp, T, layout);

        size_t twice = 0, missed = 0, remote = 0;
        for (size_t b = 0; b < nblk; b++) {
            if (g_count[b] == 0) missed++;
            if (g_count[b] > 1) twice++;
            /* ALIGNAGG ownership: unit p goes to thread p % T (T < P)
             * or to a thread t with t % P == p (T >= P). */
            if (layout == LAYOUT_ALIGNAGG && g_count[b] == 1) {
                int t = g_owner[b];
                int ok = (T >= P) ? ((size_t)t % P == b % P) : ((size_t)t == (b % P) % T);
                if (!ok) remote++;
            }
        }
        CHECK(missed == 0 && twice == 0,
              "layout=%d d=%zu K=%zu T=%d: missed=%zu twice=%zu", layout, d, K, T, missed, twice);
        if (layout == LAYOUT_ALIGNAGG)
            CHECK(remote == 0, "d=%zu K=%zu T=%d: %zu blocks on the wrong thread", d, K, T, remote);

        double maxerr = 0;
        for (size_t i = 0; i < d; i++) {
            double ref = 0;
            for (size_t k = 0; k < K; k++) ref += (double)alpha[k] * gen(k, i);
            double e = fabs(ref - w[layout][i]);
            if (!(e <= maxerr)) maxerr = e;   /* also catches NaN */
        }
        CHECK(maxerr < 1e-5, "layout=%d d=%zu K=%zu T=%d: max error %g", layout, d, K, T, maxerr);
        free(U);
    }
    CHECK(memcmp(w[0], w[1], d * sizeof(float)) == 0,
          "d=%zu K=%zu T=%d: layouts differ bitwise", d, K, T);
    free(w[0]); free(w[1]); free(alpha); free(g_owner); free(g_count);
}

/* T5: aggregation is correct, every block done exactly once, on the right thread. */
static void test_aggregate(void) {
    printf("T5 aggregation correctness and work assignment\n");
    int Ts[] = {1, 3, 4, 16, 31, 32, 64};
    size_t ds[] = {1, 1000, 100003};
    size_t Ks[] = {1, 7, 32};
    for (int ti = 0; ti < 7; ti++)
        for (int di = 0; di < 3; di++)
            for (int ki = 0; ki < 3; ki++)
                check_aggregate(ds[di], Ks[ki], Ts[ti]);
}

int main(void) {
    test_padding();
    test_vault_locality();
    test_client_major_spread();
    test_bijection();
    test_aggregate();
    printf("\n%d checks passed, %d failed\n", g_pass, g_fail);
    printf(g_fail ? "STEP 1 TESTS FAILED\n" : "STEP 1 TESTS PASSED\n");
    return g_fail != 0;
}
```

### `workloads/fedavg/Makefile`

Recipe lines (the indented ones) must start with a **tab**, not spaces.

```make
CC      ?= gcc
HOOKS   := ../../simulator/misc/hooks
# Plain x86-64 (SSE2): the Pin version used by ZSim may not decode AVX/AVX-512.
CFLAGS  := -O3 -fopenmp -march=x86-64 -Wall -I$(HOOKS)

fedavg: fedavg.c
	$(CC) $(CFLAGS) -o $@ $<

test_step1: test_step1.c fedavg.c
	$(CC) $(CFLAGS) -o $@ $< -lm

test: fedavg test_step1
	./test_step1
	./fedavg 4 0 1000000 8 | grep checksum > out_cm.txt
	./fedavg 4 1 1000000 8 | grep checksum > out_aa.txt
	@if [ "$$(cut -d' ' -f1 out_cm.txt)" = "$$(cut -d' ' -f1 out_aa.txt)" ]; \
	  then echo "END-TO-END: checksums match"; \
	  else echo "END-TO-END: checksums DIFFER"; exit 1; fi

clean:
	rm -f fedavg test_step1 out_cm.txt out_aa.txt

.PHONY: test clean
```

### Step 1 unit tests

| Test | What it checks | Why it matters |
|---|---|---|
| T1 padding | padded size is whole rows of 32 blocks, covers d, and adds less than one row | every unit gets an equal share |
| T2 vault locality | every cache line of every ALIGNAGG operand of block b, and block b of `w`, is in vault b % 32 | the core claim: no operand outside its unit |
| T3 client-major spread | one client's buffer touches all 32 vaults | the baseline really has the problem the paper describes |
| T4 bijection | ALIGNAGG placement maps every (block, client) to a distinct, aligned, in-bounds slot with no gaps | placement neither overwrites nor wastes memory ("each word written once") |
| T5 aggregation | for T ∈ {1,3,4,16,31,32,64}, d ∈ {1, 1000, 100003}, K ∈ {1,7,32}: both layouts match a double-precision reference (error < 1e-5); every block is aggregated exactly once; each ALIGNAGG block is processed by its unit's thread; both layouts agree bit for bit | the kernel is correct and the work split is the intended one |
| End-to-end | `./fedavg` prints the same checksum for both layouts | the real binary, not only the test build, is correct |

Run:

```bash
cd workloads/fedavg && make clean && make test
```

**Pass condition:** the output ends with

```
411 checks passed, 0 failed
STEP 1 TESTS PASSED
...
END-TO-END: checksums match
```

The tests were checked against planted bugs: storing a block in the neighbouring vault fails
T2 (4 checks), and skipping units when T < 32 fails T5 (90 checks).

### Notes and known limitations

- **Memory size:** K × d × 4 bytes. ResNet-50 (d ≈ 25.6M) with K = 128 is about 13 GB. The
  sweep (Step 6) will scale the largest configurations down and say so.
- **Fewer threads than vaults (T < 32):** in ALIGNAGG, thread t also handles units t+T, …,
  whose data is in other vaults, so those reads are remote. This follows from having fewer
  NDP cores than units, not from the layout, and must be stated with the results.
- **Native speed means nothing here:** on an ordinary CPU, ALIGNAGG is not faster. The
  benefit only appears in the NDP model.
- **Model sizes for D** (torchvision parameter counts): MobileNetV2 3,504,872;
  ResNet-18 11,689,512; ResNet-50 25,557,032.
