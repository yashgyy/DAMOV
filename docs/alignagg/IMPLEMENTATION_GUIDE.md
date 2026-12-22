# ALIGNAGG on DAMOV-SIM: Implementation Guide

A step-by-step record of **every code change** needed to implement and evaluate
*"Index-Aligned Near-Data Aggregation for Federated Averaging"* (ALIGNAGG) in this
DAMOV repository. Each step lists the files to add or edit, their full contents,
and the unit tests that must pass before moving to the next step.

Progress and status are tracked separately in [`PROGRESS.md`](PROGRESS.md).

## How to use this guide

1. Do one step at a time, in order.
2. Make the changes exactly as listed. **New files** are given in full. **Existing files** are
   given as edits only: the line(s) to find, then what to add, change or remove. (Step 2
   predates this rule and gives `fedavg.c` in full, with a diff.)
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
  `req.coreid` as the origin vault on a 6×6 mesh, so the thread doing unit p's work
  must run on core p. ZSim does not guarantee thread t runs on core t; Step 2 handles this.
- **The remote-access penalty already exists.** With `sim.networkOverhead = true`, Ramulator
  adds Manhattan-distance hops (6 cycles per hop for reads, 5 for writes). This is the
  paper's "[t] ns" penalty.
- **Code before the ROI is not simulated.** The templates set `startFastForwarded = True`, so
  input generation and placement (the "receive path") are fast-forwarded. Only the region
  between `zsim_roi_begin()` and `zsim_roi_end()` is measured, as in the paper.

## Working environment (as used for this implementation)

- The repository lives on the server at `/home/neardata_fedavg/DAMOV` and is mounted into
  the Docker container `damov_neardata_fedavg` at `/DAMOV`. Builds, tests and simulations
  run inside the container:

  ```bash
  docker exec -it damov_neardata_fedavg /bin/bash
  ```

- **File ownership:** the container runs as `root`, so every file it creates (binaries,
  `zsim_stats/`, outputs) is owned by root on the host, and VS Code (running as
  `neardata_fedavg`) then cannot save over it (`EACCES: permission denied`). Fix it from a
  host shell, not inside the container:

  ```bash
  sudo chown -R neardata_fedavg:"$(id -gn neardata_fedavg)" /home/neardata_fedavg/DAMOV
  ```

  Edit files in VS Code on the host; build and run inside the container.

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

---

## Step 2: Choose ALIGNAGG work by the core a thread runs on

**Problem found while reading ZSim:** Step 1 gives OpenMP thread t the units of vault t,
assuming thread t runs on simulated core t. ZSim does not guarantee that:

- `simulator/src/scheduler.h` (`schedThread`) gives a waking thread its previous core if that
  core is free, otherwise the first free core. Threads are fast-forwarded before the ROI, so
  when they join the simulation inside the ROI, the order they wake in decides their cores.
- So thread t may run on any core, and the "local" vault accesses of Step 1 could all be
  remote in the simulator, silently.

**What ZSim does provide:** it intercepts the `getcpu` system call and returns the simulated
core id (`simulator/src/virt/cpu.cpp`, `PatchGetcpu`). Once a thread is on a core, the
scheduler keeps it there while the core is free, and the aggregation loop makes no system
calls, so the thread stays put.

**Fix:** a new `AFFINITY` argument. With `AFFINITY=1` (used under ZSim), each ALIGNAGG thread
calls `getcpu` once at the start of the parallel region and works on the units of the
vault belonging to its core. It calls `getcpu` again at the end. After the ROI, the program
prints the thread-to-core map and `affinity: OK` only if the cores formed a permutation of
0..T-1 and no thread changed core. Any simulation that prints `affinity: BROKEN` is invalid.

### Files

| Action | File |
|---|---|
| Replace | `workloads/fedavg/fedavg.c` (full new version below) |
| Add | `workloads/fedavg/test_step2.c` |
| Replace | `workloads/fedavg/Makefile` (runs all tests; pattern rule for `test_*`) |
| Unchanged | `workloads/fedavg/test_step1.c` (must still pass) |

### Changes to `fedavg.c`, summarised

1. New includes: `<unistd.h>` and `<sys/syscall.h>`.
2. New `enum { AFFINITY_THREAD_ID = 0, AFFINITY_CORE_ID = 1 }`.
3. New `fedavg_getcpu()`: calls `syscall(SYS_getcpu, ...)` directly. `sched_getcpu()` is not
   used because newer glibc answers it from rseq without a system call, which ZSim would
   not intercept. The macro `FEDAVG_GET_CORE(t)` wraps it so the tests can fake cores.
4. `fedavg_aggregate` becomes `fedavg_aggregate_ex(..., affinity, slot_begin, core_end)`:
   ALIGNAGG computes a slot `s` (thread id or core id) and uses `s` instead of `t` for the
   unit and row split. `FEDAVG_ON_BLOCK` now receives the slot. The old `fedavg_aggregate`
   remains as a wrapper using thread ids, so `test_step1.c` needs no change.
5. New `affinity_ok(slot_begin, core_end, T, &migrated)`: checks for a permutation and no
   migration.
6. `main`: optional 5th argument `AFFINITY`; after the ROI, ALIGNAGG prints
   `slot map (thread:slot): ...` and `affinity: OK|BROKEN (migrated=N)`.
7. The client-major baseline is unchanged: it is meant to use the natural layout and the
   natural OpenMP split, whatever cores the threads land on.

### `workloads/fedavg/fedavg.c` (full file, Step 2 version)

```c
/*
 * fedavg.c: FedAvg aggregation kernel for DAMOV-SIM (ALIGNAGG study).
 *   w[i] = sum_k alpha_k * u_k[i]
 * usage: ./fedavg THREADS LAYOUT D K [AFFINITY]
 *   LAYOUT   0 = client-major (baseline), 1 = ALIGNAGG (index-aligned)
 *   AFFINITY 0 = unit chosen by OpenMP thread id (default, use natively)
 *            1 = unit chosen by the core the thread runs on (use under ZSim)
 *
 * Build with -DFEDAVG_NO_MAIN to include this file in the unit tests.
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <omp.h>
#include "zsim_hooks.h"

#define P           32                        /* HMC vaults = NDP units      */
#define BLOCK_BYTES 256                       /* vault interleave (maxblock) */
#define BLOCK_W     (BLOCK_BYTES / sizeof(float))   /* 64 floats per block  */
#define ALIGN_BYTES (P * BLOCK_BYTES)         /* 8 KB: one block per vault   */

enum { LAYOUT_CLIENT_MAJOR = 0, LAYOUT_ALIGNAGG = 1 };
enum { AFFINITY_THREAD_ID = 0, AFFINITY_CORE_ID = 1 };

/* Test hook: called once per aggregated block with (slot, block).
 * Empty in the real benchmark, so it adds no instructions to the ROI. */
#ifndef FEDAVG_ON_BLOCK
#define FEDAVG_ON_BLOCK(s, b) ((void)0)
#endif

/* Core the calling thread runs on. Under ZSim the getcpu system call returns the
 * simulated core id (simulator/src/virt/cpu.cpp). The raw system call is used
 * because newer glibc answers sched_getcpu() from rseq without a system call,
 * which ZSim would not intercept. The tests override FEDAVG_GET_CORE. */
static inline int fedavg_getcpu(void) {
    unsigned cpu = 0;
    if (syscall(SYS_getcpu, &cpu, NULL, NULL) != 0) return -1;
    return (int)cpu;
}
#ifndef FEDAVG_GET_CORE
#define FEDAVG_GET_CORE(t) fedavg_getcpu()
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

/* The measured kernel. T > P requires T to be a multiple of P.
 * ALIGNAGG gives each thread a slot s in 0..T-1: its OpenMP thread id, or (with
 * AFFINITY_CORE_ID) the core it runs on. Slot s works on unit(s) s, s+T, ...
 * (T < P) or on unit s % P (T >= P). slot_begin[t] and core_end[t] (may be NULL)
 * record the slot at the start and the core at the end, for affinity_ok(). */
static void fedavg_aggregate_ex(float *w, const float *U, const float *alpha,
                                size_t K, size_t nblk, size_t dp, int T, int layout,
                                int affinity, int *slot_begin, int *core_end) {
    size_t rows = nblk / P;
    if (layout == LAYOUT_CLIENT_MAJOR) {
        /* Baseline: contiguous slice of blocks per thread; operands in every vault. */
        #pragma omp parallel for schedule(static) num_threads(T)
        for (size_t b = 0; b < nblk; b++) {
            FEDAVG_ON_BLOCK(omp_get_thread_num(), b);
            agg_block(w + b * BLOCK_W, U, alpha, b, K, dp, layout);
        }
    } else {
        #pragma omp parallel num_threads(T)
        {
            int t = omp_get_thread_num();
            int s = (affinity == AFFINITY_CORE_ID) ? FEDAVG_GET_CORE(t) : t;
            if (slot_begin) slot_begin[t] = s;
            if (s < 0 || s >= T) s = t;        /* invalid core: reported after the ROI */
            size_t share = (T > P) ? (size_t)(T / P) : 1;  /* slots per unit   */
            size_t sub   = (T > P) ? (size_t)(s / P) : 0;  /* this slot's rows */
            size_t step  = (T < P) ? (size_t)T : P;
            for (size_t p = s % P; p < P; p += step)
                for (size_t r = sub; r < rows; r += share) {
                    size_t b = r * P + p;
                    FEDAVG_ON_BLOCK(s, b);
                    agg_block(w + b * BLOCK_W, U, alpha, b, K, dp, layout);
                }
            if (core_end) core_end[t] = (affinity == AFFINITY_CORE_ID) ? FEDAVG_GET_CORE(t) : t;
        }
    }
}

/* Step 1 interface: slots by OpenMP thread id. */
static inline void fedavg_aggregate(float *w, const float *U, const float *alpha,
                                    size_t K, size_t nblk, size_t dp, int T, int layout) {
    fedavg_aggregate_ex(w, U, alpha, K, nblk, dp, T, layout, AFFINITY_THREAD_ID, NULL, NULL);
}

/* 1 if the slots are a permutation of 0..T-1 and no thread changed core.
 * *migrated (may be NULL) receives the number of threads that changed core. */
static inline int affinity_ok(const int *slot_begin, const int *core_end, int T, int *migrated) {
    char *seen = calloc((size_t)T, 1);
    int ok = 1, moved = 0;
    for (int t = 0; t < T; t++) {
        int s = slot_begin[t];
        if (s < 0 || s >= T || seen[s]++) ok = 0;
        if (core_end[t] != s) moved++;
    }
    free(seen);
    if (migrated) *migrated = moved;
    return ok && moved == 0;
}

#ifndef FEDAVG_NO_MAIN
int main(int argc, char **argv) {
    if (argc < 5) {
        fprintf(stderr, "usage: %s THREADS LAYOUT(0=client-major,1=alignagg) D K "
                        "[AFFINITY(0=thread id,1=core id)]\n", argv[0]);
        return 1;
    }
    int    T        = atoi(argv[1]);
    int    layout   = atoi(argv[2]);
    size_t d        = strtoull(argv[3], NULL, 10);
    size_t K        = strtoull(argv[4], NULL, 10);
    int    affinity = (argc > 5) ? atoi(argv[5]) : AFFINITY_THREAD_ID;

    if (T < 1 || (T > P && T % P != 0)) {
        fprintf(stderr, "THREADS must be 1..%d or a multiple of %d\n", P, P);
        return 1;
    }

    size_t nblk = padded_blocks(d);
    size_t dp   = nblk * BLOCK_W;
    omp_set_num_threads(T);
    printf("fedavg: layout=%s T=%d d=%zu (padded %zu) K=%zu affinity=%s, %.1f MB of updates\n",
           layout == LAYOUT_ALIGNAGG ? "alignagg" : "client-major", T, d, dp, K,
           affinity == AFFINITY_CORE_ID ? "core-id" : "thread-id",
           (double)K * dp * sizeof(float) / 1e6);

    float *alpha = malloc(K * sizeof(float));
    make_alpha(alpha, K);
    float *U = xalloc(K * dp * sizeof(float));
    float *w = xalloc(dp * sizeof(float));
    int *slot_begin = calloc((size_t)T, sizeof(int));
    int *core_end   = calloc((size_t)T, sizeof(int));

    fedavg_place(U, K, nblk, dp, layout);

    double t0 = omp_get_wtime();
    zsim_roi_begin();
    fedavg_aggregate_ex(w, U, alpha, K, nblk, dp, T, layout, affinity, slot_begin, core_end);
    zsim_roi_end();
    double t1 = omp_get_wtime();

    /* Affinity report (not measured). Only ALIGNAGG depends on it. */
    if (layout == LAYOUT_ALIGNAGG) {
        int migrated = 0;
        int ok = affinity_ok(slot_begin, core_end, T, &migrated);
        printf("slot map (thread:slot):");
        for (int t = 0; t < T; t++) printf(" %d:%d", t, slot_begin[t]);
        printf("\naffinity: %s (migrated=%d)\n", ok ? "OK" : "BROKEN", migrated);
    }

    /* Checksum (not measured): must be identical for both layouts. */
    double sum = 0;
    for (size_t i = 0; i < d; i++) sum += w[i];
    printf("checksum=%.6f time=%.3f ms\n", sum, (t1 - t0) * 1e3);

    free(U); free(w); free(alpha); free(slot_begin); free(core_end);
    return 0;
}
#endif
```

<details><summary>Same change as a diff against the Step 1 version</summary>

```diff
diff --git a/workloads/fedavg/fedavg.c b/workloads/fedavg/fedavg.c
index b05ded1..4bbe9d4 100644
--- a/workloads/fedavg/fedavg.c
+++ b/workloads/fedavg/fedavg.c
@@ -1,8 +1,10 @@
 /*
  * fedavg.c: FedAvg aggregation kernel for DAMOV-SIM (ALIGNAGG study).
  *   w[i] = sum_k alpha_k * u_k[i]
- * usage: ./fedavg THREADS LAYOUT D K
- *   LAYOUT 0 = client-major (baseline), 1 = ALIGNAGG (index-aligned)
+ * usage: ./fedavg THREADS LAYOUT D K [AFFINITY]
+ *   LAYOUT   0 = client-major (baseline), 1 = ALIGNAGG (index-aligned)
+ *   AFFINITY 0 = unit chosen by OpenMP thread id (default, use natively)
+ *            1 = unit chosen by the core the thread runs on (use under ZSim)
  *
  * Build with -DFEDAVG_NO_MAIN to include this file in the unit tests.
  */
@@ -10,6 +12,8 @@
 #include <stdlib.h>
 #include <stdint.h>
 #include <string.h>
+#include <unistd.h>
+#include <sys/syscall.h>
 #include <omp.h>
 #include "zsim_hooks.h"
 
@@ -19,11 +23,25 @@
 #define ALIGN_BYTES (P * BLOCK_BYTES)         /* 8 KB: one block per vault   */
 
 enum { LAYOUT_CLIENT_MAJOR = 0, LAYOUT_ALIGNAGG = 1 };
+enum { AFFINITY_THREAD_ID = 0, AFFINITY_CORE_ID = 1 };
 
-/* Test hook: called once per aggregated block with (thread, block).
+/* Test hook: called once per aggregated block with (slot, block).
  * Empty in the real benchmark, so it adds no instructions to the ROI. */
 #ifndef FEDAVG_ON_BLOCK
-#define FEDAVG_ON_BLOCK(t, b) ((void)0)
+#define FEDAVG_ON_BLOCK(s, b) ((void)0)
+#endif
+
+/* Core the calling thread runs on. Under ZSim the getcpu system call returns the
+ * simulated core id (simulator/src/virt/cpu.cpp). The raw system call is used
+ * because newer glibc answers sched_getcpu() from rseq without a system call,
+ * which ZSim would not intercept. The tests override FEDAVG_GET_CORE. */
+static inline int fedavg_getcpu(void) {
+    unsigned cpu = 0;
+    if (syscall(SYS_getcpu, &cpu, NULL, NULL) != 0) return -1;
+    return (int)cpu;
+}
+#ifndef FEDAVG_GET_CORE
+#define FEDAVG_GET_CORE(t) fedavg_getcpu()
 #endif
 
 static void *xalloc(size_t bytes) {
@@ -95,9 +113,14 @@ static inline void agg_block(float *restrict dst, const float *restrict U,
     for (size_t j = 0; j < BLOCK_W; j++) dst[j] = acc[j];
 }
 
-/* The measured kernel. T > P requires T to be a multiple of P. */
-static void fedavg_aggregate(float *w, const float *U, const float *alpha,
-                             size_t K, size_t nblk, size_t dp, int T, int layout) {
+/* The measured kernel. T > P requires T to be a multiple of P.
+ * ALIGNAGG gives each thread a slot s in 0..T-1: its OpenMP thread id, or (with
+ * AFFINITY_CORE_ID) the core it runs on. Slot s works on unit(s) s, s+T, ...
+ * (T < P) or on unit s % P (T >= P). slot_begin[t] and core_end[t] (may be NULL)
+ * record the slot at the start and the core at the end, for affinity_ok(). */
+static void fedavg_aggregate_ex(float *w, const float *U, const float *alpha,
+                                size_t K, size_t nblk, size_t dp, int T, int layout,
+                                int affinity, int *slot_begin, int *core_end) {
     size_t rows = nblk / P;
     if (layout == LAYOUT_CLIENT_MAJOR) {
         /* Baseline: contiguous slice of blocks per thread; operands in every vault. */
@@ -107,33 +130,59 @@ static void fedavg_aggregate(float *w, const float *U, const float *alpha,
             agg_block(w + b * BLOCK_W, U, alpha, b, K, dp, layout);
         }
     } else {
-        /* ALIGNAGG: thread t works on the unit(s) in its own vault. */
         #pragma omp parallel num_threads(T)
         {
             int t = omp_get_thread_num();
-            size_t share = (T > P) ? (size_t)(T / P) : 1;  /* threads per unit   */
-            size_t sub   = (T > P) ? (size_t)(t / P) : 0;  /* this thread's rows */
+            int s = (affinity == AFFINITY_CORE_ID) ? FEDAVG_GET_CORE(t) : t;
+            if (slot_begin) slot_begin[t] = s;
+            if (s < 0 || s >= T) s = t;        /* invalid core: reported after the ROI */
+            size_t share = (T > P) ? (size_t)(T / P) : 1;  /* slots per unit   */
+            size_t sub   = (T > P) ? (size_t)(s / P) : 0;  /* this slot's rows */
             size_t step  = (T < P) ? (size_t)T : P;
-            for (size_t p = t % P; p < P; p += step)
+            for (size_t p = s % P; p < P; p += step)
                 for (size_t r = sub; r < rows; r += share) {
                     size_t b = r * P + p;
-                    FEDAVG_ON_BLOCK(t, b);
+                    FEDAVG_ON_BLOCK(s, b);
                     agg_block(w + b * BLOCK_W, U, alpha, b, K, dp, layout);
                 }
+            if (core_end) core_end[t] = (affinity == AFFINITY_CORE_ID) ? FEDAVG_GET_CORE(t) : t;
         }
     }
 }
 
+/* Step 1 interface: slots by OpenMP thread id. */
+static inline void fedavg_aggregate(float *w, const float *U, const float *alpha,
+                                    size_t K, size_t nblk, size_t dp, int T, int layout) {
+    fedavg_aggregate_ex(w, U, alpha, K, nblk, dp, T, layout, AFFINITY_THREAD_ID, NULL, NULL);
+}
+
+/* 1 if the slots are a permutation of 0..T-1 and no thread changed core.
+ * *migrated (may be NULL) receives the number of threads that changed core. */
+static inline int affinity_ok(const int *slot_begin, const int *core_end, int T, int *migrated) {
+    char *seen = calloc((size_t)T, 1);
+    int ok = 1, moved = 0;
+    for (int t = 0; t < T; t++) {
+        int s = slot_begin[t];
+        if (s < 0 || s >= T || seen[s]++) ok = 0;
+        if (core_end[t] != s) moved++;
+    }
+    free(seen);
+    if (migrated) *migrated = moved;
+    return ok && moved == 0;
+}
+
 #ifndef FEDAVG_NO_MAIN
 int main(int argc, char **argv) {
     if (argc < 5) {
-        fprintf(stderr, "usage: %s THREADS LAYOUT(0=client-major,1=alignagg) D K\n", argv[0]);
+        fprintf(stderr, "usage: %s THREADS LAYOUT(0=client-major,1=alignagg) D K "
+                        "[AFFINITY(0=thread id,1=core id)]\n", argv[0]);
         return 1;
     }
-    int    T      = atoi(argv[1]);
-    int    layout = atoi(argv[2]);
-    size_t d      = strtoull(argv[3], NULL, 10);
-    size_t K      = strtoull(argv[4], NULL, 10);
+    int    T        = atoi(argv[1]);
+    int    layout   = atoi(argv[2]);
+    size_t d        = strtoull(argv[3], NULL, 10);
+    size_t K        = strtoull(argv[4], NULL, 10);
+    int    affinity = (argc > 5) ? atoi(argv[5]) : AFFINITY_THREAD_ID;
 
     if (T < 1 || (T > P && T % P != 0)) {
         fprintf(stderr, "THREADS must be 1..%d or a multiple of %d\n", P, P);
@@ -143,29 +192,41 @@ int main(int argc, char **argv) {
     size_t nblk = padded_blocks(d);
     size_t dp   = nblk * BLOCK_W;
     omp_set_num_threads(T);
-    printf("fedavg: layout=%s T=%d d=%zu (padded %zu) K=%zu, %.1f MB of updates\n",
-           layout == LAYOUT_ALIGNAGG ? "alignagg" : "client-major",
-           T, d, dp, K, (double)K * dp * sizeof(float) / 1e6);
+    printf("fedavg: layout=%s T=%d d=%zu (padded %zu) K=%zu affinity=%s, %.1f MB of updates\n",
+           layout == LAYOUT_ALIGNAGG ? "alignagg" : "client-major", T, d, dp, K,
+           affinity == AFFINITY_CORE_ID ? "core-id" : "thread-id",
+           (double)K * dp * sizeof(float) / 1e6);
 
     float *alpha = malloc(K * sizeof(float));
     make_alpha(alpha, K);
     float *U = xalloc(K * dp * sizeof(float));
     float *w = xalloc(dp * sizeof(float));
+    int *slot_begin = calloc((size_t)T, sizeof(int));
+    int *core_end   = calloc((size_t)T, sizeof(int));
 
     fedavg_place(U, K, nblk, dp, layout);
 
     double t0 = omp_get_wtime();
     zsim_roi_begin();
-    fedavg_aggregate(w, U, alpha, K, nblk, dp, T, layout);
+    fedavg_aggregate_ex(w, U, alpha, K, nblk, dp, T, layout, affinity, slot_begin, core_end);
     zsim_roi_end();
     double t1 = omp_get_wtime();
 
+    /* Affinity report (not measured). Only ALIGNAGG depends on it. */
+    if (layout == LAYOUT_ALIGNAGG) {
+        int migrated = 0;
+        int ok = affinity_ok(slot_begin, core_end, T, &migrated);
+        printf("slot map (thread:slot):");
+        for (int t = 0; t < T; t++) printf(" %d:%d", t, slot_begin[t]);
+        printf("\naffinity: %s (migrated=%d)\n", ok ? "OK" : "BROKEN", migrated);
+    }
+
     /* Checksum (not measured): must be identical for both layouts. */
     double sum = 0;
     for (size_t i = 0; i < d; i++) sum += w[i];
     printf("checksum=%.6f time=%.3f ms\n", sum, (t1 - t0) * 1e3);
 
-    free(U); free(w); free(alpha);
+    free(U); free(w); free(alpha); free(slot_begin); free(core_end);
     return 0;
 }
 #endif
```

</details>

### `workloads/fedavg/test_step2.c`

```c
/*
 * test_step2.c: unit tests for Step 2 (choosing ALIGNAGG work by core id).
 * The simulator is replaced by a fake FEDAVG_GET_CORE that returns a chosen
 * core for each thread, so every case can be tested natively.
 * Build and run: make test
 */
#include <math.h>

#define MAX_T 128
static int g_core[MAX_T];      /* core each thread "runs on"                 */
static int g_move_at_end;      /* 1: report a different core on the 2nd call */
static int g_calls[MAX_T];
static int fake_core(int t) {
    int c = g_core[t];
    int n;
    #pragma omp atomic capture
    n = g_calls[t]++;
    return (g_move_at_end && n > 0) ? c + 1000 : c;
}
#define FEDAVG_GET_CORE(t) fake_core(t)

static int *g_owner;
static int *g_count;
#define FEDAVG_ON_BLOCK(s, b) do {                 \
        g_owner[(b)] = (s);                        \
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

static unsigned g_seed = 12345;
static unsigned rnd(void) { g_seed = g_seed * 1103515245u + 12345u; return g_seed >> 8; }

/* Fill g_core with a random permutation of 0..T-1. */
static void shuffle_cores(int T) {
    for (int t = 0; t < T; t++) g_core[t] = t;
    for (int t = T - 1; t > 0; t--) {
        int j = (int)(rnd() % (unsigned)(t + 1));
        int x = g_core[t]; g_core[t] = g_core[j]; g_core[j] = x;
    }
}

/* T1: affinity_ok accepts permutations and rejects everything else. */
static void test_affinity_ok(void) {
    printf("T1 affinity check\n");
    int a[4] = {2, 0, 3, 1}, e1[4] = {2, 0, 3, 1};
    int m = -1;
    CHECK(affinity_ok(a, e1, 4, &m) && m == 0, "valid permutation rejected");
    int dup[4] = {0, 1, 1, 3};
    CHECK(!affinity_ok(dup, dup, 4, NULL), "duplicate slot accepted");
    int big[4] = {0, 1, 2, 9};
    CHECK(!affinity_ok(big, big, 4, NULL), "slot >= T accepted");
    int neg[4] = {0, -1, 2, 3};
    CHECK(!affinity_ok(neg, neg, 4, NULL), "negative slot (getcpu failed) accepted");
    int e2[4] = {2, 0, 1, 1};
    CHECK(!affinity_ok(a, e2, 4, &m) && m == 1, "migration not detected (migrated=%d)", m);
}

/* T2: with cores permuted, every block is done once, by the thread on its
 * unit's core, and the result is still exact. */
static void check_core_mode(size_t d, size_t K, int T) {
    size_t nblk = padded_blocks(d), dp = nblk * BLOCK_W;
    float *alpha = malloc(K * sizeof(float));
    make_alpha(alpha, K);
    float *U = xalloc(K * dp * sizeof(float));
    float *w = xalloc(dp * sizeof(float));
    float *w_ref = xalloc(dp * sizeof(float));
    int slot_begin[MAX_T], core_end[MAX_T];
    g_owner = malloc(nblk * sizeof(int));
    g_count = calloc(nblk, sizeof(int));

    fedavg_place(U, K, nblk, dp, LAYOUT_ALIGNAGG);
    fedavg_aggregate(w_ref, U, alpha, K, nblk, dp, T, LAYOUT_ALIGNAGG);  /* thread-id mode */
    memset(g_count, 0, nblk * sizeof(int));
    for (size_t i = 0; i < dp; i++) w[i] = NAN;

    shuffle_cores(T);
    memset(g_calls, 0, sizeof g_calls);
    g_move_at_end = 0;
    fedavg_aggregate_ex(w, U, alpha, K, nblk, dp, T, LAYOUT_ALIGNAGG,
                        AFFINITY_CORE_ID, slot_begin, core_end);

    size_t missed = 0, twice = 0, wrong = 0;
    for (size_t b = 0; b < nblk; b++) {
        if (g_count[b] == 0) missed++;
        if (g_count[b] > 1) twice++;
        int s = g_owner[b];
        int ok = (T >= P) ? ((size_t)s % P == b % P) : ((size_t)s == (b % P) % T);
        if (g_count[b] == 1 && !ok) wrong++;
    }
    CHECK(missed == 0 && twice == 0 && wrong == 0,
          "d=%zu K=%zu T=%d: missed=%zu twice=%zu wrong-core=%zu", d, K, T, missed, twice, wrong);

    int slots_match = 1;
    for (int t = 0; t < T; t++) if (slot_begin[t] != g_core[t]) slots_match = 0;
    CHECK(slots_match, "T=%d: slot_begin does not record the core of each thread", T);
    CHECK(affinity_ok(slot_begin, core_end, T, NULL), "T=%d: valid run reported BROKEN", T);
    CHECK(memcmp(w, w_ref, d * sizeof(float)) == 0, "d=%zu K=%zu T=%d: result differs from thread-id mode", d, K, T);

    free(U); free(w); free(w_ref); free(alpha); free(g_owner); free(g_count);
}

static void test_core_mode(void) {
    printf("T2 core-id mode with shuffled cores\n");
    int Ts[] = {1, 2, 4, 16, 31, 32, 64, 128};
    size_t ds[] = {1000, 100003};
    size_t Ks[] = {1, 8};
    for (int rep = 0; rep < 3; rep++)
        for (int ti = 0; ti < 8; ti++)
            for (int di = 0; di < 2; di++)
                for (int ki = 0; ki < 2; ki++)
                    check_core_mode(ds[di], Ks[ki], Ts[ti]);
}

/* T3: a thread that ends on a different core is reported. */
static void test_migration_reported(void) {
    printf("T3 migration is reported\n");
    int T = 8;
    size_t d = 5000, K = 2, nblk = padded_blocks(d), dp = nblk * BLOCK_W;
    float *alpha = malloc(K * sizeof(float));
    make_alpha(alpha, K);
    float *U = xalloc(K * dp * sizeof(float));
    float *w = xalloc(dp * sizeof(float));
    int slot_begin[MAX_T], core_end[MAX_T], migrated = 0;
    g_owner = malloc(nblk * sizeof(int));
    g_count = calloc(nblk, sizeof(int));
    fedavg_place(U, K, nblk, dp, LAYOUT_ALIGNAGG);
    shuffle_cores(T);
    memset(g_calls, 0, sizeof g_calls);
    g_move_at_end = 1;
    fedavg_aggregate_ex(w, U, alpha, K, nblk, dp, T, LAYOUT_ALIGNAGG,
                        AFFINITY_CORE_ID, slot_begin, core_end);
    g_move_at_end = 0;
    CHECK(!affinity_ok(slot_begin, core_end, T, &migrated) && migrated == T,
          "migration of %d threads reported as %d", T, migrated);
    free(U); free(w); free(alpha); free(g_owner); free(g_count);
}

/* T4: a core id outside 0..T-1 (e.g. ZSim given more cores than threads) is reported. */
static void test_out_of_range_reported(void) {
    printf("T4 out-of-range core is reported\n");
    int T = 4;
    size_t d = 5000, K = 2, nblk = padded_blocks(d), dp = nblk * BLOCK_W;
    float *alpha = malloc(K * sizeof(float));
    make_alpha(alpha, K);
    float *U = xalloc(K * dp * sizeof(float));
    float *w = xalloc(dp * sizeof(float));
    int slot_begin[MAX_T], core_end[MAX_T];
    g_owner = malloc(nblk * sizeof(int));
    g_count = calloc(nblk, sizeof(int));
    fedavg_place(U, K, nblk, dp, LAYOUT_ALIGNAGG);
    g_core[0] = 0; g_core[1] = 1; g_core[2] = 2; g_core[3] = 7;
    memset(g_calls, 0, sizeof g_calls);
    fedavg_aggregate_ex(w, U, alpha, K, nblk, dp, T, LAYOUT_ALIGNAGG,
                        AFFINITY_CORE_ID, slot_begin, core_end);
    CHECK(!affinity_ok(slot_begin, core_end, T, NULL), "core 7 with T=4 reported OK");
    free(U); free(w); free(alpha); free(g_owner); free(g_count);
}

/* T5: the real getcpu wrapper works natively (returns a valid CPU number). */
static void test_real_getcpu(void) {
    printf("T5 getcpu system call\n");
    int c = fedavg_getcpu();
    CHECK(c >= 0, "getcpu returned %d", c);
}

int main(void) {
    test_affinity_ok();
    test_core_mode();
    test_migration_reported();
    test_out_of_range_reported();
    test_real_getcpu();
    printf("\n%d checks passed, %d failed\n", g_pass, g_fail);
    printf(g_fail ? "STEP 2 TESTS FAILED\n" : "STEP 2 TESTS PASSED\n");
    return g_fail != 0;
}
```

### `workloads/fedavg/Makefile` (Step 2 version)

Indented lines must start with a **tab**.

```make
CC      ?= gcc
HOOKS   := ../../simulator/misc/hooks
# Plain x86-64 (SSE2): the Pin version used by ZSim may not decode AVX/AVX-512.
CFLAGS  := -O3 -fopenmp -march=x86-64 -Wall -I$(HOOKS)
TESTS   := test_step1 test_step2

fedavg: fedavg.c
	$(CC) $(CFLAGS) -o $@ $<

test_%: test_%.c fedavg.c
	$(CC) $(CFLAGS) -o $@ $< -lm

test: fedavg $(TESTS)
	@for t in $(TESTS); do ./$$t || exit 1; echo; done
	./fedavg 4 0 1000000 8 | grep checksum > out_cm.txt
	./fedavg 4 1 1000000 8 | grep checksum > out_aa.txt
	@if [ "$$(cut -d' ' -f1 out_cm.txt)" = "$$(cut -d' ' -f1 out_aa.txt)" ]; \
	  then echo "END-TO-END: checksums match"; \
	  else echo "END-TO-END: checksums DIFFER"; exit 1; fi
	@./fedavg 4 1 1000000 8 0 | grep -q "affinity: OK" \
	  && echo "END-TO-END: thread-id affinity OK" \
	  || { echo "END-TO-END: thread-id affinity BROKEN"; exit 1; }

clean:
	rm -f fedavg $(TESTS) out_cm.txt out_aa.txt

.PHONY: test clean
```

### Step 2 unit tests

The simulator cannot run in the unit tests, so `test_step2.c` replaces `FEDAVG_GET_CORE` with
a fake that returns a chosen core for each thread.

| Test | What it checks |
|---|---|
| T1 affinity check | `affinity_ok` accepts a permutation, and rejects a duplicate core, a core ≥ T, a failed `getcpu` (−1), and a thread that changed core (counting it correctly) |
| T2 core-id mode | for T ∈ {1,2,4,16,31,32,64,128}, d ∈ {1000, 100003}, K ∈ {1, 8}, with a random core permutation (3 different shuffles): every block is aggregated exactly once, by the thread on its unit's core; `slot_begin` records each thread's core; the run reports OK; the result is bit-identical to thread-id mode |
| T3 migration | a thread reporting a different core at the end is reported (all 8 detected) |
| T4 out of range | core 7 with T = 4 (ZSim configured with more cores than threads) is reported BROKEN |
| T5 real getcpu | the real system-call wrapper returns a valid CPU natively |
| End-to-end | checksums of both layouts still match; `./fedavg 4 1 1000000 8 0` prints `affinity: OK` |

Run, inside the container:

```bash
cd /DAMOV/workloads/fedavg && make clean && make test
```

**Pass condition:** the output contains

```
411 checks passed, 0 failed
STEP 1 TESTS PASSED
392 checks passed, 0 failed
STEP 2 TESTS PASSED
END-TO-END: checksums match
END-TO-END: thread-id affinity OK
```

Checked against a planted bug: choosing the unit by thread id instead of core id in
core-id mode fails 103 checks in T2.

### Notes

- Do not run natively with `AFFINITY=1`: on a real machine `getcpu` returns host CPU
  numbers, which are usually not 0..T-1, so the program reports `affinity: BROKEN`.
  `AFFINITY=1` is only for ZSim.
- The ZSim config must have exactly T cores (DAMOV's config generator sets
  `cores = THREADS`), otherwise threads may land on cores ≥ T and the run is reported BROKEN.
- The check itself is confirmed inside ZSim in Step 3, together with the vault counters.

---

## Step 3: Vault counters in Ramulator, and the first ZSim simulation

**Goal:** measure, inside the simulator, how many memory requests each PIM core sends to
its own vault versus other vaults, and use that in a first real simulation to confirm two
things the previous steps assume:

1. an address goes to vault `(addr >> 8) & 31`, so ALIGNAGG's data is where Step 1 put it;
2. with `AFFINITY=1`, each ALIGNAGG thread really works on its own core's vault (Step 2).

The counters are also the paper's "R% of operand reads are remote" metric, so they will be
used again in the sweep.

**Definition:** PIM core `c`'s home vault is `c % 32`. A request is *local* if it targets the
home vault of the core that sent it, otherwise *remote*. Using `c % 32` also covers 64 cores
(two cores per vault), matching the work split in `fedavg.c`.

### Files

| Action | File |
|---|---|
| Edit (4 places) | `simulator/ramulator/HMC_Memory.h` |
| Add | `simulator/tests/alignagg/test_step3_ramulator.cpp` (Ramulator unit test, no ZSim) |
| Add | `simulator/tests/alignagg/Makefile` |
| Add | `simulator/tests/alignagg/smoke_step3.sh` (ZSim smoke test) |

### Edits to `simulator/ramulator/HMC_Memory.h`

All four edits only add lines. Each shows the existing line(s) to find, then what to add.

**Edit 1: declare the counters.** After the line
`  VectorStat incoming_read_reqs_per_channel;` (around line 38), add:

```cpp
  // ALIGNAGG: PIM requests to the requesting core's home vault (local) or another vault (remote)
  VectorStat local_vault_requests;
  VectorStat remote_vault_requests;
  ScalarStat remote_vault_fraction;
```

**Edit 2: initialise them.** In the constructor, right after the block that ends with

```cpp
            .desc("Number of incoming read requests to each DRAM channel")
            .precision(0)
            ;
```

(around line 250, just before `ramulator_active_cycles`), add:

```cpp

        // ALIGNAGG: home vault of PIM core c is c % (number of vaults)
        local_vault_requests
            .init(configs.get_core_num())
            .name("local_vault_requests")
            .desc("PIM mode: requests from each core to its home vault (coreid % vaults)")
            .precision(0)
            ;
        remote_vault_requests
            .init(configs.get_core_num())
            .name("remote_vault_requests")
            .desc("PIM mode: requests from each core to any other vault")
            .precision(0)
            ;
        remote_vault_fraction
            .name("remote_vault_fraction")
            .desc("PIM mode: remote / (local + remote) vault requests")
            .precision(6)
            ;
```

**Edit 3: count each request.** In `send()`, inside `if(pim_mode_enabled){ ... }`, find

```cpp
            ++incoming_requests_per_channel[req.addr_vec[int(HMC::Level::Vault)]];
            ++mem_req_count;

            return true;
        }
        else{
```

(around line 741; this exact sequence, followed by `else{`, appears only once) and insert
between `++mem_req_count;` and `return true;`:

```cpp
            // ALIGNAGG: local vs remote vault accounting
            if (coreid >= 0 && coreid < long(local_vault_requests.size())) {
                int num_vaults = spec->org_entry.count[int(HMC::Level::Vault)];
                if (req.addr_vec[int(HMC::Level::Vault)] == coreid % num_vaults)
                    ++local_vault_requests[coreid];
                else
                    ++remote_vault_requests[coreid];
            }
```

**Check Edit 3's position** (easy to put in the wrong branch, since the two `++` lines also
appear in the host path a few lines further down):

```bash
grep -n "if(pim_mode_enabled){\|ALIGNAGG: local vs remote\|Packet packet = form_request_packet(req);" simulator/ramulator/HMC_Memory.h
```

The `ALIGNAGG: local vs remote` line number must lie **between** the other two (reference
file: 730, 767, 779). If it comes after the `Packet packet` line, the block is in the host
branch: the unit test then shows T1/T2 passing but local = remote = 0 for every core.

Only accepted requests are counted (a request the vault queue refuses is retried by ZSim
and counted when accepted), and only in PIM mode; the host path is untouched.

**Edit 4: compute the fraction.** At the end of `finish()`, after

```cpp
      write_req_queue_length_avg = write_req_queue_length_sum.value() / dram_cycles;
```

add:

```cpp

      // ALIGNAGG: fraction of PIM requests that left the core's home vault
      double local_total = local_vault_requests.total();
      double remote_total = remote_vault_requests.total();
      remote_vault_fraction = (local_total + remote_total > 0)
          ? remote_total / (local_total + remote_total) : 0.0;
```

<details><summary>All four edits as one diff</summary>

```diff
diff --git a/simulator/ramulator/HMC_Memory.h b/simulator/ramulator/HMC_Memory.h
index 4ea9239..72a4c59 100755
--- a/simulator/ramulator/HMC_Memory.h
+++ b/simulator/ramulator/HMC_Memory.h
@@ -36,6 +36,10 @@ protected:
   ScalarStat memory_footprint;
   VectorStat incoming_requests_per_channel;
   VectorStat incoming_read_reqs_per_channel;
+  // ALIGNAGG: PIM requests to the requesting core's home vault (local) or another vault (remote)
+  VectorStat local_vault_requests;
+  VectorStat remote_vault_requests;
+  ScalarStat remote_vault_fraction;
   ScalarStat physical_page_replacement;
   ScalarStat maximum_internal_bandwidth;
   ScalarStat maximum_link_bandwidth;
@@ -248,6 +252,25 @@ public:
             .desc("Number of incoming read requests to each DRAM channel")
             .precision(0)
             ;
+
+        // ALIGNAGG: home vault of PIM core c is c % (number of vaults)
+        local_vault_requests
+            .init(configs.get_core_num())
+            .name("local_vault_requests")
+            .desc("PIM mode: requests from each core to its home vault (coreid % vaults)")
+            .precision(0)
+            ;
+        remote_vault_requests
+            .init(configs.get_core_num())
+            .name("remote_vault_requests")
+            .desc("PIM mode: requests from each core to any other vault")
+            .precision(0)
+            ;
+        remote_vault_fraction
+            .name("remote_vault_fraction")
+            .desc("PIM mode: remote / (local + remote) vault requests")
+            .precision(6)
+            ;
         ramulator_active_cycles
             .name("ramulator_active_cycles")
             .desc("The total number of cycles that the DRAM part is active (serving R/W)")
@@ -741,6 +764,15 @@ public:
             ++incoming_requests_per_channel[req.addr_vec[int(HMC::Level::Vault)]];
             ++mem_req_count;
 
+            // ALIGNAGG: local vs remote vault accounting
+            if (coreid >= 0 && coreid < long(local_vault_requests.size())) {
+                int num_vaults = spec->org_entry.count[int(HMC::Level::Vault)];
+                if (req.addr_vec[int(HMC::Level::Vault)] == coreid % num_vaults)
+                    ++local_vault_requests[coreid];
+                else
+                    ++remote_vault_requests[coreid];
+            }
+
             return true;
         }
         else{
@@ -810,6 +842,12 @@ public:
       req_queue_length_avg = req_queue_length_sum.value() / dram_cycles;
       read_req_queue_length_avg = read_req_queue_length_sum.value() / dram_cycles;
       write_req_queue_length_avg = write_req_queue_length_sum.value() / dram_cycles;
+
+      // ALIGNAGG: fraction of PIM requests that left the core's home vault
+      double local_total = local_vault_requests.total();
+      double remote_total = remote_vault_requests.total();
+      remote_vault_fraction = (local_total + remote_total > 0)
+          ? remote_total / (local_total + remote_total) : 0.0;
     }
 
     long page_allocator(long addr, int coreid) {
```

</details>

### `simulator/tests/alignagg/test_step3_ramulator.cpp`

```cpp
// test_step3_ramulator.cpp: unit tests for Step 3 (Ramulator vault counters).
// Drives Ramulator's HMC model directly through RamulatorWrapper, without ZSim.
// usage: ./test_step3_ramulator CORES MODE(pim|host) CONFIG
// Build and run all cases: make test
#include "RamulatorWrapper.h"
#include "Request.h"
#include "StatType.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

using namespace ramulator;

static const int VAULTS = 32;     // HMC_4GB in HMC-config.cfg
static int g_pass = 0, g_fail = 0;
#define CHECK(cond, ...) do {                                          \
        if (cond) { g_pass++; }                                        \
        else { g_fail++; std::printf("  FAIL %s:%d: ", __FILE__, __LINE__); \
               std::printf(__VA_ARGS__); std::printf("\n"); }          \
    } while (0)

// Read a stat from Ramulator's stats file. Vector stats print a total on the
// header line, then one line per element.
struct Stat { double total = -1; std::vector<double> elem; };
static Stat read_stat(const std::string &file, const std::string &name, int n) {
    std::ifstream in(file);
    std::string line;
    Stat s;
    while (std::getline(in, line)) {
        std::istringstream ls(line);
        std::string key, val;
        ls >> key >> val;
        if (key != "ramulator." + name) continue;
        s.total = std::atof(val.c_str());
        for (int i = 0; i < n && std::getline(in, line); i++) {
            std::istringstream es(line);
            std::string idx, v;
            es >> idx >> v;
            s.elem.push_back(std::atof(v.c_str()));
        }
        break;
    }
    return s;
}

static unsigned g_seed = 777;
static unsigned rnd() { g_seed = g_seed * 1103515245u + 12345u; return g_seed >> 8; }

// An address in vault v: (addr >> 8) & 31 == v; other bits random (below 4 GB).
static long addr_in_vault(int v, int line) {
    long high = rnd() & ((1L << 19) - 1);           // bits 13..31
    return (high << 13) | ((long)v << 8) | ((long)line << 6);
}

int main(int argc, char **argv) {
    if (argc < 4) {
        std::fprintf(stderr, "usage: %s CORES MODE(pim|host) HMC_CONFIG\n", argv[0]);
        return 2;
    }
    int cores = std::atoi(argv[1]);
    bool pim = std::string(argv[2]) == "pim";
    std::string stats = std::string("step3_") + argv[1] + "_" + argv[2] + ".stats";
    std::printf("Ramulator vault counters: cores=%d mode=%s\n", cores, pim ? "pim" : "host");

    Stats_ramulator::statlist.output(stats);
    RamulatorWrapper mem(argv[3], cores, 64, pim, false, "step3", false);
    auto cb = [](Request &) {};

    // Every core sends reads to every vault (1-3 per vault, every cache line of
    // the 256 B block), plus writes: one to its home vault, two to another vault.
    std::vector<double> exp_local(cores, 0), exp_remote(cores, 0), exp_vault(VAULTS, 0);
    auto issue = [&](int c, int v, Request::Type type) {
        Request req(addr_in_vault(v, rnd() % 4), type, cb, c);
        while (!mem.send(req)) mem.tick();
        exp_vault[v]++;
        if (v == c % VAULTS) exp_local[c]++; else exp_remote[c]++;
    };
    for (int c = 0; c < cores; c++) {
        for (int v = 0; v < VAULTS; v++)
            for (int n = 0; n < 1 + (c + v) % 3; n++) issue(c, v, Request::Type::READ);
        issue(c, c % VAULTS, Request::Type::WRITE);
        issue(c, (c + 5) % VAULTS, Request::Type::WRITE);
        issue(c, (c + 5) % VAULTS, Request::Type::WRITE);
    }
    for (int i = 0; i < 200000; i++) mem.tick();
    mem.finish();
    Stats_ramulator::statlist.printall();

    Stat chan = read_stat(stats, "incoming_requests_per_channel", VAULTS);
    Stat loc = read_stat(stats, "local_vault_requests", cores);
    Stat rem = read_stat(stats, "remote_vault_requests", cores);
    Stat frac = read_stat(stats, "remote_vault_fraction", 0);

    // T1: the counters exist in the stats file.
    std::printf("T1 counters are reported\n");
    CHECK(loc.total >= 0 && rem.total >= 0 && frac.total >= 0,
          "missing stats: local=%g remote=%g fraction=%g", loc.total, rem.total, frac.total);
    CHECK((int)loc.elem.size() == cores && (int)rem.elem.size() == cores,
          "expected %d per-core entries, got %zu/%zu", cores, loc.elem.size(), rem.elem.size());

    // T2: address-to-vault mapping is (addr >> 8) & 31 (the Step 1 assumption).
    std::printf("T2 vault mapping (addr >> 8) & 31\n");
    int bad_vaults = 0;
    for (int v = 0; v < VAULTS && v < (int)chan.elem.size(); v++)
        if (chan.elem[v] != exp_vault[v]) bad_vaults++;
    CHECK((int)chan.elem.size() == VAULTS && bad_vaults == 0,
          "%d vaults received a different number of requests than addressed", bad_vaults);

    if (pim) {
        // T3: per-core local/remote counts, home vault = core % 32 (also for 64 cores).
        std::printf("T3 local/remote per core\n");
        int bad = 0;
        for (int c = 0; c < cores && c < (int)loc.elem.size() && c < (int)rem.elem.size(); c++)
            if (loc.elem[c] != exp_local[c] || rem.elem[c] != exp_remote[c]) {
                if (bad++ < 3)
                    std::printf("  core %d: local %g (exp %g) remote %g (exp %g)\n", c,
                                loc.elem[c], exp_local[c], rem.elem[c], exp_remote[c]);
            }
        CHECK(bad == 0, "%d cores with wrong local/remote counts", bad);

        // T4: fraction = remote / (local + remote).
        std::printf("T4 remote fraction\n");
        double L = 0, R = 0;
        for (int c = 0; c < cores; c++) { L += exp_local[c]; R += exp_remote[c]; }
        CHECK(std::fabs(frac.total - R / (L + R)) < 1e-5,
              "fraction %g, expected %g", frac.total, R / (L + R));
    } else {
        // T5: in host (non-PIM) mode, nothing is counted.
        std::printf("T5 host mode counts nothing\n");
        CHECK(loc.total == 0 && rem.total == 0 && frac.total == 0,
              "host mode counted local=%g remote=%g fraction=%g", loc.total, rem.total, frac.total);
    }

    std::printf("%d checks passed, %d failed\n", g_pass, g_fail);
    return g_fail != 0;
}
```

### `simulator/tests/alignagg/Makefile`

Indented lines must start with a **tab**.

```make
# Step 3 unit tests: Ramulator vault counters.
# Needs simulator/ramulator/libramulator.so (built by: sh scripts/compile.sh r).
RAM     := ../../ramulator
CONFIG  := ../../ramulator-configs/HMC-config.cfg
CXX     ?= g++
CXXFLAGS := -std=c++11 -O2 -w -include cstdint -I$(RAM)

test_step3_ramulator: test_step3_ramulator.cpp $(RAM)/libramulator.so
	$(CXX) $(CXXFLAGS) -o $@ $< -L$(RAM) -lramulator -Wl,-rpath,$(abspath $(RAM))

test: test_step3_ramulator
	./test_step3_ramulator 32 pim $(CONFIG)
	./test_step3_ramulator 64 pim $(CONFIG)
	./test_step3_ramulator 4 host $(CONFIG)
	@echo "STEP 3 RAMULATOR TESTS PASSED"

clean:
	rm -f test_step3_ramulator step3_*.stats

.PHONY: test clean
```

### `simulator/tests/alignagg/smoke_step3.sh`

```bash
#!/bin/bash
# Step 3 smoke test: run FedAvg in DAMOV-SIM's PIM model and check vault locality.
#
# Runs three simulations (32 PIM cores, d=1M, K=8 by default):
#   aa_core    ALIGNAGG, work chosen by core id   (the real configuration)
#   cm         client-major baseline
#   aa_thread  ALIGNAGG, work chosen by thread id (diagnostic: is Step 2 needed?)
# and checks the affinity report, the checksums and Ramulator's remote_vault_fraction.
#
# usage (inside the container, from simulator/): bash tests/alignagg/smoke_step3.sh
# override sizes with: T=32 D=1000000 K=8 bash tests/alignagg/smoke_step3.sh
set -u

SIM="$(cd "$(dirname "$0")/../.." && pwd)"
REPO="$(cd "$SIM/.." && pwd)"
ZSIM="${ZSIM:-$SIM/build/opt/zsim}"
BIN="$REPO/workloads/fedavg/fedavg"
OUT="zsim_stats/alignagg_smoke"
CFG="config_files/alignagg_smoke"
T="${T:-32}"; D="${D:-1000000}"; K="${K:-8}"

[ -x "$ZSIM" ] || { echo "ZSim not built: $ZSIM (run: sh scripts/compile.sh)"; exit 1; }
[ -x "$BIN" ]  || { echo "fedavg not built: $BIN (run: make in workloads/fedavg)"; exit 1; }
cd "$SIM" || exit 1
mkdir -p "$OUT" "$CFG"

# run NAME LAYOUT AFFINITY
run() {
    local name="$1" cfg="$CFG/$1.cfg"
    rm -f "$OUT/$name".*          # never read results left over from an earlier run
    sed -e "s|NUMBER_CORES|$T|g" \
        -e "s|STATS_PATH|$OUT/$name|g" \
        -e "s|COMMAND_STRING|\"$BIN $T $2 $D $K $3\";|g" \
        templates/template_pim_ooo.cfg > "$cfg"
    echo "== $name: fedavg $T $2 $D $K $3   (log: $SIM/$OUT/$name.log)"
    if ! "$ZSIM" "$cfg" > "$OUT/$name.log" 2>&1; then
        echo "   zsim exited with an error; see the log"
    fi
}

# Remote fraction from Ramulator's stats, or "missing".
frac() {
    local f="$OUT/$1.ramulator.stats" v=""
    [ -f "$f" ] && v=$(awk '$1=="ramulator.remote_vault_fraction"{print $2}' "$f")
    echo "${v:-missing}"
}
checksum() { grep -o 'checksum=[0-9.]*' "$OUT/$1.log" 2>/dev/null | head -1; }

FAIL=0
check() {  # check DESCRIPTION CONDITION...
    local desc="$1"; shift
    if "$@"; then echo "   PASS  $desc"; else echo "   FAIL  $desc"; FAIL=1; fi
}
less_than()    { [ "$1" != missing ] && awk -v a="$1" -v b="$2" 'BEGIN{exit !(a < b)}'; }
greater_than() { [ "$1" != missing ] && awk -v a="$1" -v b="$2" 'BEGIN{exit !(a > b)}'; }
nonempty_equal() { [ -n "$1" ] && [ "$1" = "$2" ]; }

run aa_core   1 1
run cm        0 0
run aa_thread 1 0

A=$(frac aa_core); C=$(frac cm); X=$(frac aa_thread)
echo
echo "== Results"
check "S1 ROI reached in all runs" \
      grep -q "ROI end" "$OUT/aa_core.log" "$OUT/cm.log" "$OUT/aa_thread.log"
check "S2 ALIGNAGG prints 'affinity: OK' (each thread on its own core, no migration)" \
      grep -q "affinity: OK" "$OUT/aa_core.log"
check "S3 checksums match: ALIGNAGG $(checksum aa_core) / client-major $(checksum cm)" \
      nonempty_equal "$(checksum aa_core)" "$(checksum cm)"
check "S4 ALIGNAGG remote_vault_fraction < 0.10 (got $A)" less_than "$A" 0.10
check "S5 client-major remote_vault_fraction > 0.85 (got $C, ideal 31/32 = 0.97)" greater_than "$C" 0.85
echo
echo "   diagnostic: ALIGNAGG with thread-id work split: remote_vault_fraction = $X"
echo "   (much higher than S4 means ZSim did not put thread t on core t, so Step 2 was needed)"
grep -m1 "slot map" "$OUT/aa_core.log" | sed 's/^/   aa_core /'
echo
if [ "$FAIL" = 0 ]; then echo "STEP 3 SMOKE TEST PASSED"; else echo "STEP 3 SMOKE TEST FAILED"; fi
exit "$FAIL"
```

### How to run Step 3 (inside the container)

**3a. Rebuild Ramulator and run its unit test:**

```bash
cd /DAMOV/simulator && sh scripts/compile.sh r
```

```bash
cd /DAMOV/simulator/tests/alignagg && make clean && make test
```

Pass condition: three runs, each ending `N checks passed, 0 failed`, then
`STEP 3 RAMULATOR TESTS PASSED`.

| Test | Cases | What it checks |
|---|---|---|
| T1 | 32 PIM, 64 PIM, 4 host | the three new stats appear in Ramulator's stats file, one entry per core |
| T2 | all | every request sent to an address with `(addr >> 8) & 31 = v` (random high bits, all four cache lines of the 256 B block) arrives at vault v: **confirms Step 1's mapping inside Ramulator** |
| T3 | 32 and 64 PIM | each core's local and remote counts equal the requests it sent (reads and writes; for 64 cores, cores 32–63 have home vault c − 32) |
| T4 | 32 and 64 PIM | `remote_vault_fraction` = remote / (local + remote) |
| T5 | host | nothing is counted outside PIM mode |

Checked against: unmodified Ramulator (T1, T3/T4 fail: counters missing), and a planted bug
using `coreid` instead of `coreid % 32` as the home vault (passes for 32 cores, fails T3/T4
for 64 cores, which is why both are tested).

**3b. Rebuild ZSim, then run the smoke test:**

```bash
cd /DAMOV/simulator && sh scripts/compile.sh z
```

If ZSim was never built in this container (`/DAMOV/simulator/build/opt/zsim` missing), run
the full build instead: `sh scripts/compile.sh`.

```bash
cd /DAMOV/workloads/fedavg && make fedavg
```

```bash
cd /DAMOV/simulator && bash tests/alignagg/smoke_step3.sh
```

The script runs three simulations with 32 PIM cores, d = 1,000,000, K = 8 (sizes can be
changed with `T=… D=… K=…` in front of the command). It writes configs to
`simulator/config_files/alignagg_smoke/` and results to
`simulator/zsim_stats/alignagg_smoke/` (`*.log` = program and ZSim output,
`*.ramulator.stats` = the counters).

| Run | Command run inside ZSim |
|---|---|
| `aa_core` | `fedavg 32 1 1000000 8 1`: ALIGNAGG, work by core id |
| `cm` | `fedavg 32 0 1000000 8 0`: client-major baseline |
| `aa_thread` | `fedavg 32 1 1000000 8 0`: ALIGNAGG, work by thread id (diagnostic only) |

| Check | Condition | Meaning |
|---|---|---|
| S1 | `ROI end` in all three logs | the measured region ran to completion |
| S2 | `affinity: OK` in `aa_core` | every thread had its own core in 0..31 and never moved |
| S3 | same checksum for `aa_core` and `cm` | correct results inside the simulator |
| S4 | `aa_core` remote fraction < 0.10 | ALIGNAGG's operands really are local |
| S5 | `cm` remote fraction > 0.85 | the baseline really is spread (ideal 31/32 ≈ 0.97) |

Pass condition: `STEP 3 SMOKE TEST PASSED`. Also note the diagnostic line: if the
`aa_thread` fraction is far above `aa_core`'s, ZSim did not place thread t on core t, which
confirms Step 2 was necessary.

The script's logic was tested with a fake ZSim (correct run passes; too-high ALIGNAGG
fraction, too-low baseline fraction, missing stats file, `affinity: BROKEN`, and missing ZSim
binary each fail as they should). The real simulation can only run in the container.

**3c. Fix file ownership** (host shell, since the container created files as root):

```bash
sudo chown -R neardata_fedavg:"$(id -gn neardata_fedavg)" /home/neardata_fedavg/DAMOV
```

### Notes

- A small remote fraction for ALIGNAGG is expected rather than exactly 0: the `alpha` array,
  OpenMP's shared runtime data and the stack are not placed per vault. They are tiny next to
  the K × d operands.
- The 0.10 and 0.85 thresholds are sanity bounds for this smoke test, not results. The sweep
  reports the measured fractions.
- If S4 fails while S2 passes, the vault mapping differs from `(addr >> 8) & 31` in this
  build (for example a different `addressing_type` or `maxblock` in `HMC-config.cfg`).

---

## Step 4: Extensions: fold-on-arrival and sparse top-k

**Goal:** the two variants of Section II.C and II.D, selectable with a new `VARIANT`
argument, both for the client-major baseline and for ALIGNAGG, with results bit-identical
between layouts.

New command line: `fedavg THREADS LAYOUT D K [AFFINITY] [VARIANT] [PARAM]`

| VARIANT | Meaning | PARAM |
|---|---|---|
| 0 (default) | dense, as in Steps 1–3 | unused |
| 1 | fold-on-arrival | client slots S (default 2) |
| 2 | sparse top-k | density in percent (default 1) |

Old command lines (4 or 5 arguments) behave exactly as before.

### Design: fold-on-arrival (Section II.C)

- Only **S client slots** exist (a ring); client k arrives in slot `k % S`. Memory:
  (S + 1)·d instead of (K + 1)·d. For K = 128, S = 2 that is a **43× smaller** footprint.
- For each client in order, every block is folded into the accumulator, `w += αₖ·uₖ`, then
  the slot is refilled with client k + S (`gen_block`, the next arrival).
- In ALIGNAGG the ring uses the same placement as Step 1 with K replaced by S, so a
  block's slot copies, and its part of `w`, are all in its unit's vault. Each slot (thread)
  owns the same blocks for every client, so no barrier is needed between clients.
- The refill writes are **inside** the measured region. They stand for the NIC writing the
  arriving data, which batch aggregation does before the ROI. So fold timings include one
  write per word that dense timings do not; report them that way.
- Same per-element addition order as dense, so the result equals dense **bit for bit**.

### Design: sparse top-k (Section II.D)

- Client k sends m = density·d `(index, value)` pairs (8 bytes each) with distinct indices,
  spread over the whole model: index of pair q = `(offset_k + q·step) mod d`, with `step`
  coprime to d.
- **Client-major:** each client's pairs are contiguous in arrival order. Threads split each
  client's list; the barrier at the end of each `omp for` stops two clients from updating
  the same index at once. Reads of the pair lists and the scattered `w` updates go to every
  vault.
- **ALIGNAGG:** the receive path (before the ROI) buckets pairs by owner. There are
  NU = max(T, 32) buckets. Index i (block b = i/64) goes to bucket
  `(b % 32) + 32·((b / 32) % (NU / 32))`, which is exactly the slot that owns block b in the
  dense kernel. Bucket u is stored in an **arena** in vault `u % 32`: its logical pair q is
  at byte `((vstart[u] + q/32)·32 + u % 32)·256 + (q % 32)·8`. Each slot then scatter-adds
  only its own buckets into its own part of `w`: no remote operands and no barriers.
- Clients are applied in order for every index, so both layouts agree bit for bit.

### Files

| Action | File |
|---|---|
| Edit (4 places) | `workloads/fedavg/fedavg.c` |
| Edit (2 places) | `workloads/fedavg/Makefile` |
| Edit (3 places) | `simulator/tests/alignagg/smoke_step3.sh` (run the variants in ZSim) |
| Add | `workloads/fedavg/test_step4.c` |

### Edits to `workloads/fedavg/fedavg.c`

**Edit 1: usage comment** (top of file). Find:

```c
 * usage: ./fedavg THREADS LAYOUT D K [AFFINITY]
 *   LAYOUT   0 = client-major (baseline), 1 = ALIGNAGG (index-aligned)
 *   AFFINITY 0 = unit chosen by OpenMP thread id (default, use natively)
 *            1 = unit chosen by the core the thread runs on (use under ZSim)
```

Replace with:

```c
 * usage: ./fedavg THREADS LAYOUT D K [AFFINITY] [VARIANT] [PARAM]
 *   LAYOUT   0 = client-major (baseline), 1 = ALIGNAGG (index-aligned)
 *   AFFINITY 0 = unit chosen by OpenMP thread id (default, use natively)
 *            1 = unit chosen by the core the thread runs on (use under ZSim)
 *   VARIANT  0 = dense (default), 1 = fold-on-arrival, 2 = sparse top-k
 *   PARAM    fold: number of client slots S (default 2)
 *            sparse: density in percent, e.g. 1 or 10 (default 1)
```

**Edit 2: variant names.** Find:

```c
enum { AFFINITY_THREAD_ID = 0, AFFINITY_CORE_ID = 1 };
```

Add right after it (keep the `AFFINITY` line; the result is three `enum` lines):

```c
enum { VARIANT_DENSE = 0, VARIANT_FOLD = 1, VARIANT_SPARSE = 2 };
```

Check: `grep -n "^enum" workloads/fedavg/fedavg.c` must show the `LAYOUT`, `AFFINITY` and
`VARIANT` enums. If the `AFFINITY` line is missing, the build fails with
`'AFFINITY_CORE_ID' undeclared`.

**Edit 3: the extension code.** Find the line

```c
#ifndef FEDAVG_NO_MAIN
```

(just after the closing `}` of `affinity_ok`) and insert this whole block **above** it:

```c
/* ======================================================================
 * Step 4: extensions (fold-on-arrival, sparse top-k)
 * ====================================================================== */

/* Blocks (or sparse buckets) owned by ALIGNAGG slot s, as in fedavg_aggregate_ex:
 * units p = p0, p0+pstep, ... < P; rows r = r0, r0+rstep, ... */
typedef struct { size_t p0, pstep, r0, rstep; } slot_range;
static inline slot_range slot_blocks(int s, int T) {
    slot_range sr;
    sr.p0    = (size_t)(s % P);
    sr.pstep = (T < P) ? (size_t)T : P;
    sr.r0    = (T > P) ? (size_t)(s / P) : 0;
    sr.rstep = (T > P) ? (size_t)(T / P) : 1;
    return sr;
}

/* Slot of OpenMP thread t inside an ALIGNAGG parallel region (records it). */
static inline int alignagg_slot(int t, int T, int affinity, int *slot_begin) {
    int s = (affinity == AFFINITY_CORE_ID) ? FEDAVG_GET_CORE(t) : t;
    if (slot_begin) slot_begin[t] = s;
    return (s < 0 || s >= T) ? t : s;    /* invalid core: reported after the ROI */
}
static inline void alignagg_slot_end(int t, int affinity, int *core_end) {
    if (core_end) core_end[t] = (affinity == AFFINITY_CORE_ID) ? FEDAVG_GET_CORE(t) : t;
}

/* Client k's block b, written block-wise: same values as gen(k, b*BLOCK_W + j)
 * with one modulo per block. Models the NIC writing an arriving segment. */
static inline void gen_block(float *dst, size_t k, size_t b) {
    size_t base = (k * 31 + b * BLOCK_W * 7) % 1000;
    for (size_t j = 0; j < BLOCK_W; j++) {
        size_t v = base + 7 * j;              /* < 1000 + 441, so one subtraction */
        if (v >= 1000) v -= 1000;
        dst[j] = (float)v * 1e-3f;
    }
}

/* ---------------- Fold-on-arrival (Section II.C) ----------------
 * Only S client slots exist (a ring); client k arrives in slot k % S. For each
 * client in order, every block is folded into the accumulator w (w += alpha_k * u_k),
 * then the slot is refilled with client k + S (the next arrival). w must be zero.
 * Before the ROI the ring holds clients 0..S-1 (fedavg_place with K = S).
 * The refill writes are inside the measured region: they stand for the NIC's
 * writes of arriving data, which batch aggregation does before the ROI. */
static inline void fold_block(float *restrict w, float *restrict ring, float a,
                              size_t b, size_t k, size_t K, size_t S, size_t dp, int layout) {
    float *src = ring + block_off(b, k % S, S, dp, layout);
    float *dst = w + b * BLOCK_W;
    for (size_t j = 0; j < BLOCK_W; j++) dst[j] += a * src[j];
    if (k + S < K) gen_block(src, k + S, b);
}

static inline void fedavg_fold_ex(float *w, float *ring, const float *alpha,
                                  size_t K, size_t S, size_t nblk, size_t dp, int T, int layout,
                                  int affinity, int *slot_begin, int *core_end) {
    size_t rows = nblk / P;
    if (layout == LAYOUT_CLIENT_MAJOR) {
        /* Same static split for every client, so a thread always owns the same
         * blocks and no barrier is needed between clients. */
        #pragma omp parallel num_threads(T)
        for (size_t k = 0; k < K; k++) {
            #pragma omp for schedule(static) nowait
            for (size_t b = 0; b < nblk; b++) {
                FEDAVG_ON_BLOCK(omp_get_thread_num(), b);
                fold_block(w, ring, alpha[k], b, k, K, S, dp, layout);
            }
        }
    } else {
        #pragma omp parallel num_threads(T)
        {
            int t = omp_get_thread_num();
            int s = alignagg_slot(t, T, affinity, slot_begin);
            slot_range sr = slot_blocks(s, T);
            for (size_t k = 0; k < K; k++)
                for (size_t p = sr.p0; p < P; p += sr.pstep)
                    for (size_t r = sr.r0; r < rows; r += sr.rstep) {
                        size_t b = r * P + p;
                        FEDAVG_ON_BLOCK(s, b);
                        fold_block(w, ring, alpha[k], b, k, K, S, dp, layout);
                    }
            alignagg_slot_end(t, affinity, core_end);
        }
    }
}

/* ---------------- Sparse top-k (Section II.D) ----------------
 * Client k sends m (index, value) pairs with distinct indices.
 * Client-major: all pairs of client k contiguous, in arrival order.
 * ALIGNAGG: the receive path buckets pairs by owner. Bucket u belongs to slot u:
 * NU = max(T, P) buckets; the pair with index i (block b = i / BLOCK_W) goes to
 * bucket (b % P) + P * ((b / P) % (NU / P)), i.e. the slot that owns block b in
 * the dense kernel. Bucket u is stored in vault u % P ("arena", below). */
typedef struct { uint32_t idx; float val; } pair_t;
#define PAIRS_PER_BLOCK (BLOCK_BYTES / sizeof(pair_t))   /* 32 */

static inline size_t gcd_size(size_t a, size_t b) { while (b) { size_t t = a % b; a = b; b = t; } return a; }

/* Index of pair q of client k: (offset_k + q * step) mod d, step coprime with d,
 * so the m indices are distinct and spread over the whole model. */
typedef struct { size_t d, m, step; } sparse_gen;
static inline sparse_gen make_sparse_gen(size_t d, double density_pct) {
    sparse_gen g;
    g.d = d;
    g.m = (size_t)(density_pct / 100.0 * (double)d + 0.5);
    if (g.m < 1) g.m = 1;
    if (g.m > d) g.m = d;
    g.step = (d / g.m) | 1;
    while (gcd_size(g.step, d) != 1) g.step += 2;
    if (d == 1) g.step = 1;
    return g;
}
static inline size_t sparse_index(const sparse_gen *g, size_t k, size_t q) {
    return ((k * 7919) % g->d + q * (g->step % g->d)) % g->d;
}

/* Bucket of index i for T threads. */
static inline size_t bucket_of(size_t i, int T) {
    size_t b = i / BLOCK_W, nu = (T > P) ? (size_t)T : P;
    return (b % P) + P * ((b / P) % (nu / P));
}

/* Client-major pairs: client k's pair q at cm[k * m + q]. */
static inline void sparse_place_cm(pair_t *cm, const sparse_gen *g, size_t K) {
    #pragma omp parallel for schedule(static)
    for (size_t k = 0; k < K; k++)
        for (size_t q = 0; q < g->m; q++) {
            size_t i = sparse_index(g, k, q);
            cm[k * g->m + q].idx = (uint32_t)i;
            cm[k * g->m + q].val = gen(k, i);
        }
}

/* ALIGNAGG arena: bucket u's logical pair q is in vault-local block
 * vstart[u] + q / 32 of vault u % P, at byte ((vstart[u] + q/32) * P + u % P) * 256. */
typedef struct {
    size_t nu, K;
    size_t *cnt;      /* cnt[u * K + k]: pairs of client k in bucket u        */
    size_t *start;    /* start[u * K + k]: first logical pair of (u, k)       */
    size_t *vstart;   /* vstart[u]: first vault-local block of bucket u       */
    size_t blocks_per_vault;   /* arena rows                                 */
    pair_t *arena;
} sparse_buckets;

static inline pair_t *bucket_pair(const sparse_buckets *sb, size_t u, size_t q) {
    size_t blk = sb->vstart[u] + q / PAIRS_PER_BLOCK;
    char *base = (char *)sb->arena + (blk * P + u % P) * BLOCK_BYTES;
    return (pair_t *)base + q % PAIRS_PER_BLOCK;
}

/* Receive path (not measured): bucket every client's pairs by owner. */
static inline void sparse_place_alignagg(sparse_buckets *sb, const sparse_gen *g, size_t K, int T) {
    size_t nu = (T > P) ? (size_t)T : P;
    sb->nu = nu; sb->K = K;
    sb->cnt = calloc(nu * K, sizeof(size_t));
    sb->start = calloc(nu * K, sizeof(size_t));
    sb->vstart = calloc(nu, sizeof(size_t));
    for (size_t k = 0; k < K; k++)                       /* pass 1: count */
        for (size_t q = 0; q < g->m; q++)
            sb->cnt[bucket_of(sparse_index(g, k, q), T) * K + k]++;
    size_t *vfill = calloc(P, sizeof(size_t));           /* blocks used per vault */
    for (size_t u = 0; u < nu; u++) {
        size_t tot = 0;
        for (size_t k = 0; k < K; k++) { sb->start[u * K + k] = tot; tot += sb->cnt[u * K + k]; }
        sb->vstart[u] = vfill[u % P];
        vfill[u % P] += (tot + PAIRS_PER_BLOCK - 1) / PAIRS_PER_BLOCK;
    }
    sb->blocks_per_vault = 1;
    for (size_t p = 0; p < P; p++) if (vfill[p] > sb->blocks_per_vault) sb->blocks_per_vault = vfill[p];
    free(vfill);
    sb->arena = xalloc(sb->blocks_per_vault * P * BLOCK_BYTES);
    size_t *fill = calloc(nu * K, sizeof(size_t));       /* pass 2: fill */
    for (size_t k = 0; k < K; k++)
        for (size_t q = 0; q < g->m; q++) {
            size_t i = sparse_index(g, k, q), u = bucket_of(i, T);
            pair_t *pr = bucket_pair(sb, u, sb->start[u * K + k] + fill[u * K + k]++);
            pr->idx = (uint32_t)i;
            pr->val = gen(k, i);
        }
    free(fill);
}

static inline void sparse_free(sparse_buckets *sb) {
    free(sb->cnt); free(sb->start); free(sb->vstart); free(sb->arena);
}

/* Test hook: called once per applied pair with (slot, index). */
#ifndef FEDAVG_ON_PAIR
#define FEDAVG_ON_PAIR(s, i) ((void)0)
#endif

/* The measured sparse kernel: w[idx] += alpha_k * val for every pair, clients in
 * order for every index (so both layouts give bit-identical results). */
static inline void fedavg_sparse_ex(float *w, const pair_t *cm, const sparse_buckets *sb,
                                    const float *alpha, size_t K, size_t m, int T, int layout,
                                    int affinity, int *slot_begin, int *core_end) {
    if (layout == LAYOUT_CLIENT_MAJOR) {
        /* Natural layout: split each client's list; the barrier at the end of each
         * omp for keeps two clients from updating the same index concurrently. */
        #pragma omp parallel num_threads(T)
        for (size_t k = 0; k < K; k++) {
            #pragma omp for schedule(static)
            for (size_t q = 0; q < m; q++) {
                const pair_t *pr = &cm[k * m + q];
                FEDAVG_ON_PAIR(omp_get_thread_num(), pr->idx);
                w[pr->idx] += alpha[k] * pr->val;
            }
        }
    } else {
        /* Each slot scatter-adds its own buckets into its own part of w: no barrier. */
        #pragma omp parallel num_threads(T)
        {
            int t = omp_get_thread_num();
            int s = alignagg_slot(t, T, affinity, slot_begin);
            size_t nu = sb->nu, step = (T < P) ? (size_t)T : nu;
            for (size_t u = (size_t)s; u < nu; u += step)
                for (size_t k = 0; k < K; k++) {
                    size_t q0 = sb->start[u * K + k], n = sb->cnt[u * K + k];
                    const float a = alpha[k];
                    for (size_t q = q0; q < q0 + n; q++) {
                        const pair_t *pr = bucket_pair(sb, u, q);
                        FEDAVG_ON_PAIR(s, pr->idx);
                        w[pr->idx] += a * pr->val;
                    }
                }
            alignagg_slot_end(t, affinity, core_end);
        }
    }
}

```

**Edit 4: new `main`.** Replace everything from `#ifndef FEDAVG_NO_MAIN` to the end of the
file (the old `main` and its final `#endif`) with:

```c
#ifndef FEDAVG_NO_MAIN
int main(int argc, char **argv) {
    if (argc < 5) {
        fprintf(stderr, "usage: %s THREADS LAYOUT(0=client-major,1=alignagg) D K "
                        "[AFFINITY(0=thread id,1=core id)] "
                        "[VARIANT(0=dense,1=fold,2=sparse)] [PARAM]\n"
                        "  PARAM: fold = client slots S (default 2); "
                        "sparse = density in percent (default 1)\n", argv[0]);
        return 1;
    }
    int    T        = atoi(argv[1]);
    int    layout   = atoi(argv[2]);
    size_t d        = strtoull(argv[3], NULL, 10);
    size_t K        = strtoull(argv[4], NULL, 10);
    int    affinity = (argc > 5) ? atoi(argv[5]) : AFFINITY_THREAD_ID;
    int    variant  = (argc > 6) ? atoi(argv[6]) : VARIANT_DENSE;
    double param    = (argc > 7) ? atof(argv[7]) : (variant == VARIANT_FOLD ? 2 : 1);

    if (T < 1 || (T > P && T % P != 0)) {
        fprintf(stderr, "THREADS must be 1..%d or a multiple of %d\n", P, P);
        return 1;
    }
    if (variant < VARIANT_DENSE || variant > VARIANT_SPARSE) {
        fprintf(stderr, "VARIANT must be 0, 1 or 2\n");
        return 1;
    }

    size_t nblk = padded_blocks(d);
    size_t dp   = nblk * BLOCK_W;
    omp_set_num_threads(T);
    static const char *vname[] = {"dense", "fold", "sparse"};
    printf("fedavg: layout=%s variant=%s T=%d d=%zu (padded %zu) K=%zu affinity=%s\n",
           layout == LAYOUT_ALIGNAGG ? "alignagg" : "client-major", vname[variant],
           T, d, dp, K, affinity == AFFINITY_CORE_ID ? "core-id" : "thread-id");

    float *alpha = malloc(K * sizeof(float));
    make_alpha(alpha, K);
    float *w = xalloc(dp * sizeof(float));
    int *slot_begin = calloc((size_t)T, sizeof(int));
    int *core_end   = calloc((size_t)T, sizeof(int));
    float *U = NULL;
    pair_t *cm = NULL;
    sparse_buckets sb;
    memset(&sb, 0, sizeof sb);
    sparse_gen g;
    memset(&g, 0, sizeof g);
    size_t S = 0, footprint = dp * sizeof(float);       /* accumulator / result */

    /* Receive path (not measured). */
    if (variant == VARIANT_DENSE) {
        U = xalloc(K * dp * sizeof(float));
        fedavg_place(U, K, nblk, dp, layout);
        footprint += K * dp * sizeof(float);
    } else if (variant == VARIANT_FOLD) {
        S = (size_t)param;
        if (S < 1) S = 1;
        if (S > K) S = K;
        U = xalloc(S * dp * sizeof(float));
        fedavg_place(U, S, nblk, dp, layout);            /* clients 0..S-1 */
        footprint += S * dp * sizeof(float);
        printf("fold: S=%zu client slots\n", S);
    } else {
        g = make_sparse_gen(d, param);
        if (layout == LAYOUT_CLIENT_MAJOR) {
            cm = xalloc(K * g.m * sizeof(pair_t));
            sparse_place_cm(cm, &g, K);
            footprint += K * g.m * sizeof(pair_t);
        } else {
            sparse_place_alignagg(&sb, &g, K, T);
            footprint += sb.blocks_per_vault * P * BLOCK_BYTES;
        }
        printf("sparse: density=%.3f%% m=%zu pairs per client\n", param, g.m);
    }
    printf("footprint: %zu bytes (%.1f MB)\n", footprint, footprint / 1e6);

    double t0 = omp_get_wtime();
    zsim_roi_begin();
    if (variant == VARIANT_DENSE)
        fedavg_aggregate_ex(w, U, alpha, K, nblk, dp, T, layout, affinity, slot_begin, core_end);
    else if (variant == VARIANT_FOLD)
        fedavg_fold_ex(w, U, alpha, K, S, nblk, dp, T, layout, affinity, slot_begin, core_end);
    else
        fedavg_sparse_ex(w, cm, &sb, alpha, K, g.m, T, layout, affinity, slot_begin, core_end);
    zsim_roi_end();
    double t1 = omp_get_wtime();

    /* Affinity report (not measured). Only ALIGNAGG depends on it. */
    if (layout == LAYOUT_ALIGNAGG) {
        int migrated = 0;
        int ok = affinity_ok(slot_begin, core_end, T, &migrated);
        printf("slot map (thread:slot):");
        for (int t = 0; t < T; t++) printf(" %d:%d", t, slot_begin[t]);
        printf("\naffinity: %s (migrated=%d)\n", ok ? "OK" : "BROKEN", migrated);
    }

    /* Checksum (not measured): must be identical for both layouts. */
    double sum = 0;
    for (size_t i = 0; i < d; i++) sum += w[i];
    printf("checksum=%.6f time=%.3f ms\n", sum, (t1 - t0) * 1e3);

    free(U); free(cm); sparse_free(&sb);
    free(w); free(alpha); free(slot_begin); free(core_end);
    return 0;
}
#endif
```

The dense path of the new `main` does exactly what the old one did. New: `VARIANT`/`PARAM`
arguments, a `footprint:` line (bytes of update data plus accumulator), and the fold and
sparse paths.

### Edits to `workloads/fedavg/Makefile`

**Edit 1.** Find:

```make
TESTS   := test_step1 test_step2
```

Replace with:

```make
TESTS   := test_step1 test_step2 test_step4
```

**Edit 2.** Find the last three lines of the `test:` recipe:

```make
	@./fedavg 4 1 1000000 8 0 | grep -q "affinity: OK" \
	  && echo "END-TO-END: thread-id affinity OK" \
	  || { echo "END-TO-END: thread-id affinity BROKEN"; exit 1; }
```

Add right after them (every line starts with a **tab**):

```make
	@D=$$(./fedavg 4 0 1000000 8 0 0 | grep -o 'checksum=[0-9.]*'); \
	 for L in 0 1; do F=$$(./fedavg 4 $$L 1000000 8 0 1 2 | grep -o 'checksum=[0-9.]*'); \
	   [ "$$F" = "$$D" ] || { echo "END-TO-END: fold layout $$L $$F differs from dense $$D"; exit 1; }; done; \
	 echo "END-TO-END: fold checksums equal dense"
	@for E in 1 10; do \
	   A=$$(./fedavg 4 0 1000000 8 0 2 $$E | grep -o 'checksum=[0-9.]*'); \
	   B=$$(./fedavg 4 1 1000000 8 0 2 $$E | grep -o 'checksum=[0-9.]*'); \
	   [ -n "$$A" ] && [ "$$A" = "$$B" ] || { echo "END-TO-END: sparse $$E% layouts differ ($$A / $$B)"; exit 1; }; done; \
	 echo "END-TO-END: sparse checksums match (1% and 10%)"
```

### Edits to `simulator/tests/alignagg/smoke_step3.sh`

**Edit 1.** Find:

```bash
# override sizes with: T=32 D=1000000 K=8 bash tests/alignagg/smoke_step3.sh
```

Add right after it:

```bash
# Step 4 variants:  V=1 PARAM=2 (fold-on-arrival, 2 slots) or V=2 PARAM=1 (sparse, 1%)
```

**Edit 2.** Find:

```bash
OUT="zsim_stats/alignagg_smoke"
CFG="config_files/alignagg_smoke"
T="${T:-32}"; D="${D:-1000000}"; K="${K:-8}"
```

Replace with:

```bash
T="${T:-32}"; D="${D:-1000000}"; K="${K:-8}"
V="${V:-0}"; PARAM="${PARAM:-}"
EXTRA=""; SUFFIX=""
if [ "$V" != 0 ] || [ -n "$PARAM" ]; then EXTRA=" $V $PARAM"; SUFFIX="_v${V}_p${PARAM:-default}"; fi
OUT="zsim_stats/alignagg_smoke$SUFFIX"
CFG="config_files/alignagg_smoke$SUFFIX"
```

**Edit 3.** In `run()`, find these two lines (not next to each other):

```bash
        -e "s|COMMAND_STRING|\"$BIN $T $2 $D $K $3\";|g" \
```

```bash
    echo "== $name: fedavg $T $2 $D $K $3   (log: $SIM/$OUT/$name.log)"
```

Add `$EXTRA` after `$3` in both, so they become:

```bash
        -e "s|COMMAND_STRING|\"$BIN $T $2 $D $K $3$EXTRA\";|g" \
```

```bash
    echo "== $name: fedavg $T $2 $D $K $3$EXTRA   (log: $SIM/$OUT/$name.log)"
```

Without `V`/`PARAM` the script behaves exactly as in Step 3 (same folders, same commands).
Each variant writes to its own folder, e.g. `zsim_stats/alignagg_smoke_v2_p1/`.

### `workloads/fedavg/test_step4.c` (new file)

```c
/*
 * test_step4.c: unit tests for Step 4 (fold-on-arrival and sparse top-k).
 * Build and run: make test
 */
#include <math.h>

#define MAX_T 128
static int g_core[MAX_T];
static int fake_core(int t) { return g_core[t]; }
#define FEDAVG_GET_CORE(t) fake_core(t)

/* Per block / per index: which slot touched it, and how often. */
static int *g_owner;
static int *g_count;
static int g_owner_bad;      /* a block/index touched by two different slots */
#define FEDAVG_ON_BLOCK(s, b) do {                                   \
        if (g_count[(b)] > 0 && g_owner[(b)] != (s)) g_owner_bad = 1; \
        g_owner[(b)] = (s);                                          \
        _Pragma("omp atomic") g_count[(b)]++;                        \
    } while (0)
#define FEDAVG_ON_PAIR(s, i) FEDAVG_ON_BLOCK((s), (i))

#define FEDAVG_NO_MAIN
#include "fedavg.c"

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...) do {                                        \
        if (cond) { g_pass++; }                                      \
        else { g_fail++; printf("  FAIL %s:%d: ", __FILE__, __LINE__); \
               printf(__VA_ARGS__); printf("\n"); }                  \
    } while (0)

static unsigned g_seed = 4242;
static unsigned rnd(void) { g_seed = g_seed * 1103515245u + 12345u; return g_seed >> 8; }
static void set_cores(int T, int shuffle) {
    for (int t = 0; t < T; t++) g_core[t] = t;
    if (shuffle)
        for (int t = T - 1; t > 0; t--) {
            int j = (int)(rnd() % (unsigned)(t + 1));
            int x = g_core[t]; g_core[t] = g_core[j]; g_core[j] = x;
        }
}
static void hooks_reset(size_t n) {
    free(g_owner); free(g_count);
    g_owner = calloc(n, sizeof(int));
    g_count = calloc(n, sizeof(int));
    g_owner_bad = 0;
}
/* Slot that owns block b in the dense kernel (T threads). */
static int owner_of_block(size_t b, int T) {
    if (T >= P) return (int)((b % P) + P * ((b / P) % (size_t)(T / P)));
    return (int)((b % P) % (size_t)T);
}

/* T1: block-wise generator equals the per-element one. */
static void test_gen_block(void) {
    printf("T1 gen_block matches gen\n");
    size_t bad = 0;
    float buf[BLOCK_W];
    for (size_t k = 0; k < 300; k += 7)
        for (size_t b = 0; b < 200000; b += 997) {
            gen_block(buf, k, b);
            for (size_t j = 0; j < BLOCK_W; j++)
                if (buf[j] != gen(k, b * BLOCK_W + j)) bad++;
        }
    CHECK(bad == 0, "%zu values differ", bad);
}

/* T2: fold-on-arrival gives exactly the dense result, folds every block once per
 * client, on the owning slot, and keeps ring slots in their unit's vault. */
static void check_fold(size_t d, size_t K, size_t S, int T, int layout, int shuffle) {
    size_t nblk = padded_blocks(d), dp = nblk * BLOCK_W;
    float *alpha = malloc(K * sizeof(float));
    make_alpha(alpha, K);
    float *U = xalloc(K * dp * sizeof(float));
    float *w_dense = xalloc(dp * sizeof(float));
    hooks_reset(nblk);
    fedavg_place(U, K, nblk, dp, LAYOUT_CLIENT_MAJOR);
    fedavg_aggregate(w_dense, U, alpha, K, nblk, dp, T, LAYOUT_CLIENT_MAJOR);
    free(U);

    float *ring = xalloc(S * dp * sizeof(float));
    float *w = xalloc(dp * sizeof(float));
    int slot_begin[MAX_T], core_end[MAX_T];
    fedavg_place(ring, S, nblk, dp, layout);
    hooks_reset(nblk);
    set_cores(T, shuffle);
    fedavg_fold_ex(w, ring, alpha, K, S, nblk, dp, T, layout,
                   shuffle ? AFFINITY_CORE_ID : AFFINITY_THREAD_ID, slot_begin, core_end);

    size_t wrong_count = 0, wrong_owner = 0;
    for (size_t b = 0; b < nblk; b++) {
        if ((size_t)g_count[b] != K) wrong_count++;
        if (layout == LAYOUT_ALIGNAGG && g_owner[b] != owner_of_block(b, T)) wrong_owner++;
    }
    CHECK(wrong_count == 0, "fold layout=%d d=%zu K=%zu S=%zu T=%d: %zu blocks not folded K times",
          layout, d, K, S, T, wrong_count);
    if (layout == LAYOUT_ALIGNAGG) {
        CHECK(wrong_owner == 0 && !g_owner_bad, "fold d=%zu K=%zu S=%zu T=%d: %zu blocks on the wrong slot",
              d, K, S, T, wrong_owner);
        CHECK(affinity_ok(slot_begin, core_end, T, NULL), "fold T=%d: affinity reported BROKEN", T);
    }
    CHECK(memcmp(w, w_dense, d * sizeof(float)) == 0,
          "fold layout=%d d=%zu K=%zu S=%zu T=%d: differs from dense", layout, d, K, S, T);
    free(ring); free(w); free(w_dense); free(alpha);
}

static void test_fold(void) {
    printf("T2 fold-on-arrival equals dense aggregation\n");
    int Ts[] = {1, 3, 32, 64};
    size_t Ks[] = {1, 5, 8};
    for (int ti = 0; ti < 4; ti++)
        for (int ki = 0; ki < 3; ki++) {
            size_t K = Ks[ki];
            size_t Ss[] = {1, 2, 3, K};
            for (int si = 0; si < 4; si++) {
                size_t S = Ss[si] > K ? K : Ss[si];
                for (int layout = 0; layout < 2; layout++)
                    check_fold(30001, K, S, Ts[ti], layout, 0);
                check_fold(30001, K, S, Ts[ti], LAYOUT_ALIGNAGG, 1);   /* shuffled cores */
            }
        }
    /* ring slots of ALIGNAGG stay in their unit's vault */
    size_t bad = 0;
    for (size_t S = 1; S <= 4; S++)
        for (size_t b = 0; b < 4 * P; b++)
            for (size_t k = 0; k < 12; k++)
                if (vault_of(block_off(b, k % S, S, 4 * P * BLOCK_W, LAYOUT_ALIGNAGG) * sizeof(float)) != b % P)
                    bad++;
    CHECK(bad == 0, "%zu ring blocks outside their unit's vault", bad);
}

/* T3: fold footprint is (S + 1) * d instead of (K + 1) * d. */
static void test_fold_footprint(void) {
    printf("T3 fold footprint\n");
    size_t d = 11689512, dp = padded_blocks(d) * BLOCK_W, K = 128, S = 2;
    double dense = (double)(K + 1) * dp * 4, fold = (double)(S + 1) * dp * 4;
    CHECK(fabs(dense / fold - 43.0) < 1e-9, "ResNet-18, K=128, S=2: ratio %.3f, expected 43", dense / fold);
}

/* T4: sparse indices are distinct, in range, m per client, and spread out. */
static void test_sparse_indices(void) {
    printf("T4 sparse index generation\n");
    size_t ds[] = {1, 64, 1000, 30001, 1000000};
    double dens[] = {1, 10, 100};
    for (int di = 0; di < 5; di++)
        for (int ei = 0; ei < 3; ei++) {
            sparse_gen g = make_sparse_gen(ds[di], dens[ei]);
            size_t expect = (size_t)(dens[ei] / 100.0 * ds[di] + 0.5);
            if (expect < 1) expect = 1;
            CHECK(g.m == expect, "d=%zu %.0f%%: m=%zu expected %zu", ds[di], dens[ei], g.m, expect);
            for (size_t k = 0; k < 3; k++) {
                char *seen = calloc(ds[di], 1);
                size_t dup = 0, oob = 0;
                int vaults[P] = {0};
                for (size_t q = 0; q < g.m; q++) {
                    size_t i = sparse_index(&g, k, q);
                    if (i >= ds[di]) { oob++; continue; }
                    if (seen[i]++) dup++;
                    vaults[(i / BLOCK_W) % P] = 1;
                }
                int nv = 0;
                for (int p = 0; p < P; p++) nv += vaults[p];
                size_t want_v = ds[di] / BLOCK_W >= P && g.m >= 4 * P ? P : 1;
                CHECK(dup == 0 && oob == 0 && (size_t)nv >= want_v,
                      "d=%zu %.0f%% k=%zu: dup=%zu oob=%zu vaults=%d", ds[di], dens[ei], k, dup, oob, nv);
                free(seen);
            }
        }
}

/* T5: bucketing puts every pair exactly once in its owner's bucket, every bucket
 * lives in its vault, and buckets never overlap. */
static void test_buckets(void) {
    printf("T5 sparse bucketing\n");
    int Ts[] = {1, 4, 32, 64};
    for (int ti = 0; ti < 4; ti++) {
        int T = Ts[ti];
        size_t d = 100003, K = 5;
        sparse_gen g = make_sparse_gen(d, 10);
        sparse_buckets sb;
        sparse_place_alignagg(&sb, &g, K, T);
        size_t total = 0, wrong_bucket = 0, wrong_vault = 0, overlap = 0, wrong_val = 0;
        size_t arena_blocks = sb.blocks_per_vault * P;
        char *used = calloc(arena_blocks * PAIRS_PER_BLOCK, 1);
        char *seen = calloc(K * d, 1);
        size_t missing = 0;
        for (size_t u = 0; u < sb.nu; u++)
            for (size_t k = 0; k < K; k++)
                for (size_t q = sb.start[u * K + k]; q < sb.start[u * K + k] + sb.cnt[u * K + k]; q++) {
                    pair_t *pr = bucket_pair(&sb, u, q);
                    size_t byte = (size_t)((char *)pr - (char *)sb.arena);
                    total++;
                    if (vault_of(byte) != u % P) wrong_vault++;
                    if (bucket_of(pr->idx, T) != u) wrong_bucket++;
                    if (pr->val != gen(k, pr->idx)) wrong_val++;
                    if (used[byte / sizeof(pair_t)]++) overlap++;
                    seen[k * d + pr->idx] = 1;
                }
        for (size_t k = 0; k < K; k++)
            for (size_t q = 0; q < g.m; q++)
                if (!seen[k * d + sparse_index(&g, k, q)]) missing++;
        CHECK(total == K * g.m && missing == 0, "T=%d: %zu pairs stored, %zu missing, expected %zu",
              T, total, missing, K * g.m);
        CHECK(wrong_bucket == 0 && wrong_vault == 0 && overlap == 0 && wrong_val == 0,
              "T=%d: wrong bucket %zu, wrong vault %zu, overlap %zu, wrong value %zu",
              T, wrong_bucket, wrong_vault, overlap, wrong_val);
        /* every bucket is owned by the slot that owns its blocks in the dense kernel */
        size_t bad_owner = 0;
        for (size_t i = 0; i < d; i += 37)
            if ((int)(T >= P ? bucket_of(i, T) : bucket_of(i, T) % (size_t)T)   /* slot of bucket */
                != owner_of_block(i / BLOCK_W, T)) bad_owner++;
        CHECK(bad_owner == 0, "T=%d: %zu indices whose bucket is not their block's owner", T, bad_owner);
        /* padding is small: at most one partly filled block per bucket */
        CHECK(arena_blocks * PAIRS_PER_BLOCK <= (K * g.m + sb.nu * PAIRS_PER_BLOCK) * 2 + P * PAIRS_PER_BLOCK,
              "T=%d: arena of %zu pairs for %zu pairs", T, arena_blocks * PAIRS_PER_BLOCK, K * g.m);
        free(used); free(seen); sparse_free(&sb);
    }
}

/* T6: sparse aggregation: both layouts agree bit for bit with each other and with
 * a double-precision reference; every pair applied once, by the owning slot. */
static void check_sparse(size_t d, size_t K, double density, int T, int shuffle) {
    sparse_gen g = make_sparse_gen(d, density);
    float *alpha = malloc(K * sizeof(float));
    make_alpha(alpha, K);
    double *ref = calloc(d, sizeof(double));
    for (size_t k = 0; k < K; k++)
        for (size_t q = 0; q < g.m; q++) {
            size_t i = sparse_index(&g, k, q);
            ref[i] += (double)alpha[k] * gen(k, i);
        }
    size_t dp = padded_blocks(d) * BLOCK_W;
    float *w[2];
    int slot_begin[MAX_T], core_end[MAX_T];

    pair_t *cm = xalloc(K * g.m * sizeof(pair_t));
    sparse_place_cm(cm, &g, K);
    w[0] = xalloc(dp * sizeof(float));
    hooks_reset(d);
    fedavg_sparse_ex(w[0], cm, NULL, alpha, K, g.m, T, LAYOUT_CLIENT_MAJOR, AFFINITY_THREAD_ID, NULL, NULL);
    size_t cm_applied = 0;
    for (size_t i = 0; i < d; i++) cm_applied += (size_t)g_count[i];
    CHECK(cm_applied == K * g.m, "sparse client-major T=%d: %zu pairs applied, expected %zu",
          T, cm_applied, K * g.m);
    free(cm);

    sparse_buckets sb;
    sparse_place_alignagg(&sb, &g, K, T);
    w[1] = xalloc(dp * sizeof(float));
    hooks_reset(d);
    set_cores(T, shuffle);
    fedavg_sparse_ex(w[1], NULL, &sb, alpha, K, g.m, T, LAYOUT_ALIGNAGG,
                     shuffle ? AFFINITY_CORE_ID : AFFINITY_THREAD_ID, slot_begin, core_end);
    size_t applied = 0, wrong_owner = 0;
    for (size_t i = 0; i < d; i++) {
        applied += (size_t)g_count[i];
        if (g_count[i] && g_owner[i] != owner_of_block(i / BLOCK_W, T)) wrong_owner++;
    }
    CHECK(applied == K * g.m, "sparse d=%zu K=%zu %.0f%% T=%d: %zu pairs applied, expected %zu",
          d, K, density, T, applied, K * g.m);
    CHECK(wrong_owner == 0 && !g_owner_bad, "sparse T=%d: %zu indices updated by the wrong slot", T, wrong_owner);
    CHECK(affinity_ok(slot_begin, core_end, T, NULL), "sparse T=%d: affinity reported BROKEN", T);

    double maxerr = 0;
    for (size_t i = 0; i < d; i++) {
        double e = fabs(ref[i] - w[1][i]);
        if (!(e <= maxerr)) maxerr = e;
    }
    CHECK(maxerr < 1e-5, "sparse d=%zu K=%zu %.0f%% T=%d: max error %g", d, K, density, T, maxerr);
    CHECK(memcmp(w[0], w[1], d * sizeof(float)) == 0,
          "sparse d=%zu K=%zu %.0f%% T=%d: layouts differ", d, K, density, T);
    free(w[0]); free(w[1]); free(alpha); free(ref); sparse_free(&sb);
}

static void test_sparse(void) {
    printf("T6 sparse aggregation correctness and ownership\n");
    int Ts[] = {1, 4, 31, 32, 64};
    double dens[] = {1, 10, 100};
    size_t Ks[] = {1, 4};
    for (int ti = 0; ti < 5; ti++)
        for (int ei = 0; ei < 3; ei++)
            for (int ki = 0; ki < 2; ki++) {
                check_sparse(100003, Ks[ki], dens[ei], Ts[ti], 0);
                check_sparse(100003, Ks[ki], dens[ei], Ts[ti], 1);
            }
}

int main(void) {
    test_gen_block();
    test_fold();
    test_fold_footprint();
    test_sparse_indices();
    test_buckets();
    test_sparse();
    free(g_owner); free(g_count);
    printf("\n%d checks passed, %d failed\n", g_pass, g_fail);
    printf(g_fail ? "STEP 4 TESTS FAILED\n" : "STEP 4 TESTS PASSED\n");
    return g_fail != 0;
}
```

### Step 4 unit tests

| Test | What it checks |
|---|---|
| T1 gen_block | the block-wise generator used for arrivals gives exactly `gen(k, i)` |
| T2 fold | for T ∈ {1,3,32,64}, K ∈ {1,5,8}, S ∈ {1,2,3,K}, both layouts, plus ALIGNAGG with shuffled cores: result **bit-identical to dense**; every block folded exactly K times; ALIGNAGG blocks on the owning slot only; affinity OK; every ring slot of a block lies in its unit's vault |
| T3 fold footprint | ResNet-18, K = 128, S = 2: (K+1)/(S+1) = 43× |
| T4 sparse indices | for d ∈ {1, 64, 1000, 30001, 10⁶} and 1/10/100 %: m = density·d, all indices distinct and < d, spread over all 32 vaults |
| T5 sparse buckets | for T ∈ {1,4,32,64}: every pair stored exactly once, with the right value, in its owner's bucket; every stored pair lies in its bucket's vault; no two pairs overlap; arena padding bounded |
| T6 sparse aggregation | for T ∈ {1,4,31,32,64}, 1/10/100 %, K ∈ {1,4}, thread-id and shuffled cores: every pair applied exactly once; ALIGNAGG updates only by the owning slot; matches a double-precision reference (< 1e-5); both layouts bit-identical |
| End-to-end | `./fedavg`: fold checksums (both layouts) equal dense; sparse 1 % and 10 % checksums equal between layouts |

Checked against planted bugs: fold never refilling the ring (72 checks fail), refilling
with the wrong client (72), sparse buckets ignoring the row split for T > 32 (13), arena
pairs placed in the neighbouring vault (4), off-by-one in `gen_block` (73).

### How to run Step 4 (inside the container)

**4a. Unit tests:**

```bash
cd /DAMOV/workloads/fedavg && make clean && make test
```

Pass condition:

```
411 checks passed, 0 failed
STEP 1 TESTS PASSED
392 checks passed, 0 failed
STEP 2 TESTS PASSED
919 checks passed, 0 failed
STEP 4 TESTS PASSED
END-TO-END: checksums match
END-TO-END: thread-id affinity OK
END-TO-END: fold checksums equal dense
END-TO-END: sparse checksums match (1% and 10%)
```

**4b. ZSim smoke tests of the variants** (same five checks as Step 3):

```bash
cd /DAMOV/simulator && V=1 PARAM=2 bash tests/alignagg/smoke_step3.sh
```

```bash
cd /DAMOV/simulator && V=2 PARAM=1 bash tests/alignagg/smoke_step3.sh
```

Pass condition: `STEP 3 SMOKE TEST PASSED` for both. Expected: ALIGNAGG remote fraction
near 0 (fold: accumulator and ring local; sparse: pairs and `w` updates local), client-major
near 0.97.

**4c. File ownership** (host shell):

```bash
sudo chown -R neardata_fedavg:"$(id -gn neardata_fedavg)" /home/neardata_fedavg/DAMOV
```

### Notes

- **Fold has more memory traffic than dense:** per client it reads the slot and reads and
  writes the accumulator (about 3 words per word of update, all local in ALIGNAGG), against
  1 word for dense. Its benefit is memory footprint, as the paper claims ("lowers peak
  memory use by M×"), not speed.
- **Sparse with T > 32:** NU = T buckets, two per vault for 64 threads, so each of the two
  cores in a vault owns half the rows, as in the dense kernel.
- **Sparse 1 % with d = 1M is small** (10,000 pairs per client). If the ALIGNAGG remote
  fraction is not small in 4b, rerun with a larger model, for example `D=4000000`: fixed
  overheads (OpenMP runtime, per-bucket metadata) are not placed per vault.

---

## Step 5: Register the workload with DAMOV-SIM (configs, runner, checker)

**Goal:** generate every ZSim configuration the evaluation needs, run them, and check the
results automatically. DAMOV's own `generate_config_files.py` cannot do this (it is Python,
has fixed core counts 1/4/16/64/256, one command per benchmark, and no way to set the NDP
options), so Step 5 adds a dedicated generator. **No existing file changes.**

**Python cannot be used on your machines**, so all Step 5 tools are bash scripts that need only
`bash`, `sed` and `awk` (the container has them; they were tested with `mawk`, the most limited
common awk). They run inside the container like everything else.

### What the generator produces

One config per (design, cores, model, K, variant):

| Design | Template | `fedavg` LAYOUT / AFFINITY | Notes |
|---|---|---|---|
| `host` | `template_host_ooo.cfg` | 0 / 0 | host OOO cores, private L1/L2, shared 8 MB L3 |
| `host_pref` | `template_host_prefetch_ooo.cfg` | 0 / 0 | plus L2 stream prefetcher |
| `ndp_cm` | `template_pim_ooo.cfg` | 0 / 0 | NDP cores, client-major |
| `ndp_aa` | `template_pim_ooo.cfg` | 1 / 1 | NDP cores, ALIGNAGG, work by core id |

Defaults (the paper's Table I): cores 1, 4, 16, 64; models MobileNetV2, ResNet-18, ResNet-50
(plus `tiny`, d = 1M, for smoke tests); K = 8, 32, 128; variants `dense`, `sparse1`,
`sparse10`, `fold2`. That is 576 configs.

Changes applied to the templates:

- `NUMBER_CORES`, `STATS_PATH`, `COMMAND_STRING` filled in. The command has all 8 `fedavg`
  arguments, with an absolute path to the binary.
- `maxTotalInstrs` and `maxOffloadInstrs` raised to 2·10¹¹ (the templates' 10⁹ would cut
  the large runs short).
- NDP configs: `networkOverhead = true`, enabling DAMOV's remote-vault hop latency, which
  is the paper's "[t] ns per remote access" (`--no-network-overhead` turns it off).
- Host memory: host configs use `ramulator-configs/DDR4-config.cfg` (DDR4-2400, DAMOV's
  config: 1 channel, 1 rank, 4 Gb x8 chips), as the paper's Table I says. NDP configs keep
  HMC. `--host-mem hmc` gives DAMOV's own host template instead (host behind HMC links).
- Paths: the run list and manifest hold paths relative to `simulator/`, and the command uses
  `<repo-path>/workloads/fedavg/fedavg` (default: the repo the script is in, i.e. `/DAMOV` in the
  container). To generate on the host for the container, add `--repo-path /DAMOV`.
- `--max-gb N` skips configurations whose footprint exceeds N GB (ResNet-50 with K = 128 dense
  needs about 13 GB).

Output: `simulator/config_files/<tag>/<design>/<cores>/<model>_K<K>_<variant>.cfg`, statistics
in `simulator/zsim_stats/<tag>/<design>/<cores>/<model>_K<K>_<variant>.*`, plus
`config_files/<tag>/runlist.txt` and `config_files/<tag>/manifest.csv` (one row per run:
design, cores, model, d, K, variant, layout, affinity, pim, footprint, cfg, stats, command).

### Important: ALIGNAGG with fewer NDP cores than vaults

With T < 32 NDP cores, each core must also process the units of vaults that have no core,
so only T/32 of its data is local. **Expected ALIGNAGG remote fraction: 1 − min(T, 32)/32**:
0.97 at 1 core, 0.875 at 4, 0.5 at 16, ~0 at 32 and 64. The client-major baseline is ~0.97 at
every core count. The checker tests for exactly this, and the paper must say that
ALIGNAGG's locality needs at least one NDP core per unit.

### Files (all new)

| File | Purpose |
|---|---|
| `simulator/scripts/alignagg_configs.sh` | config generator (bash, sed, awk) |
| `simulator/scripts/alignagg_run.sh` | runs a run list in ZSim, optionally in parallel, resumable |
| `simulator/tests/alignagg/check_step5.sh` | checks a finished run list (C1–C5) |
| `simulator/tests/alignagg/test_step5_configs.sh` | unit tests for the generator and the checker |

### `simulator/scripts/alignagg_configs.sh`

```bash
#!/bin/bash
# Generate DAMOV-SIM (ZSim) configuration files for the ALIGNAGG evaluation.
# Needs only bash, sed and awk (no Python).
#
# One config per (design, cores, model, K, variant), written to
#   <root>/config_files/<tag>/<design>/<cores>/<model>_K<K>_<variant>.cfg
# with ZSim statistics going to (relative to simulator/, where ZSim runs)
#   zsim_stats/<tag>/<design>/<cores>/<model>_K<K>_<variant>.*
# plus config_files/<tag>/runlist.txt (one config path per line, relative to
# simulator/) and config_files/<tag>/manifest.csv.
#
# Designs (paper Section III):
#   host       host OOO cores, no prefetcher, client-major layout
#   host_pref  host OOO cores with L2 stream prefetcher, client-major layout
#   ndp_cm     NDP cores, client-major layout
#   ndp_aa     NDP cores, ALIGNAGG layout, work chosen by core id
#
# usage (from simulator/): bash scripts/alignagg_configs.sh [options]
#   --tag NAME            output folder name (default alignagg)
#   --designs LIST        default host,host_pref,ndp_cm,ndp_aa
#   --cores LIST          default 1,4,16,64 (1..32 or multiples of 32)
#   --models LIST         tiny,mobilenetv2,resnet18,resnet50 (default: the last three)
#   --clients LIST        values of K (default 8,32,128)
#   --variants LIST       dense,fold2,sparse1,sparse10 (default: all four)
#   --host-mem ddr4|hmc   host memory (default ddr4 = DDR4-2400, paper Table I; hmc = DAMOV's host template)
#   --max-instrs N        ZSim maxTotalInstrs and maxOffloadInstrs (default 200000000000)
#   --max-gb N            skip configs whose footprint exceeds N GB (default 0 = no limit)
#   --no-network-overhead do not enable the NDP remote-vault hop latency
#   --root DIR            where config_files/ and zsim_stats/ go (default: simulator/)
#   --repo-path DIR       path of the DAMOV repo where ZSim runs (default: this repo)
#   --fedavg PATH         fedavg binary in the commands (default <repo-path>/workloads/fedavg/fedavg)
set -u

SIM="$(cd "$(dirname "$0")/.." && pwd)"
REPO="$(dirname "$SIM")"
P=32
BLOCK_W=64

die() { echo "alignagg_configs: $*" >&2; exit 2; }

model_d() {     # torchvision parameter counts; tiny is for smoke tests
    case "$1" in
        tiny) echo 1000000 ;; mobilenetv2) echo 3504872 ;;
        resnet18) echo 11689512 ;; resnet50) echo 25557032 ;; *) return 1 ;;
    esac
}
design_info() { # template layout affinity pim
    case "$1" in
        host)      echo "template_host_ooo.cfg 0 0 0" ;;
        host_pref) echo "template_host_prefetch_ooo.cfg 0 0 0" ;;
        ndp_cm)    echo "template_pim_ooo.cfg 0 0 1" ;;
        ndp_aa)    echo "template_pim_ooo.cfg 1 1 1" ;;
        *) return 1 ;;
    esac
}
variant_info() { # VARIANT PARAM
    case "$1" in
        dense) echo "0 0" ;; fold2) echo "1 2" ;; sparse1) echo "2 1" ;; sparse10) echo "2 10" ;;
        *) return 1 ;;
    esac
}

padded_d() {
    local nblk=$(( ($1 + BLOCK_W - 1) / BLOCK_W ))
    nblk=$(( (nblk + P - 1) / P * P ))
    echo $(( nblk * BLOCK_W ))
}

# Bytes of update data + accumulator, as fedavg prints it (ALIGNAGG sparse adds
# at most one 256 B block of padding per bucket, ignored here).
footprint_bytes() {  # d K variant
    local d=$1 K=$2 dp v param S m
    dp=$(padded_d "$d")
    read -r v param <<< "$(variant_info "$3")"
    if [ "$v" = 0 ]; then echo $(( (K + 1) * dp * 4 )); return; fi
    if [ "$v" = 1 ]; then
        S=$param; [ "$S" -lt 1 ] && S=1; [ "$S" -gt "$K" ] && S=$K
        echo $(( (S + 1) * dp * 4 )); return
    fi
    m=$(( (param * d * 2 + 100) / 200 ))      # round(param/100 * d)
    [ "$m" -lt 1 ] && m=1; [ "$m" -gt "$d" ] && m=$d
    echo $(( K * m * 8 + dp * 4 ))
}

# --- options ---------------------------------------------------------------
TAG=alignagg; DESIGNS=host,host_pref,ndp_cm,ndp_aa; CORES=1,4,16,64
MODELS=mobilenetv2,resnet18,resnet50; CLIENTS=8,32,128; VARIANTS=dense,sparse1,sparse10,fold2
HOST_MEM=ddr4; MAX_INSTRS=200000000000; MAX_GB=0; NETWORK=true
ROOT="$SIM"; REPO_PATH="$REPO"; FEDAVG=""
while [ $# -gt 0 ]; do
    case "$1" in
        --tag) TAG="$2"; shift ;;
        --designs) DESIGNS="$2"; shift ;;
        --cores) CORES="$2"; shift ;;
        --models) MODELS="$2"; shift ;;
        --clients) CLIENTS="$2"; shift ;;
        --variants) VARIANTS="$2"; shift ;;
        --host-mem) HOST_MEM="$2"; shift ;;
        --max-instrs) MAX_INSTRS="$2"; shift ;;
        --max-gb) MAX_GB="$2"; shift ;;
        --no-network-overhead) NETWORK=false ;;
        --root) ROOT="$2"; shift ;;
        --repo-path) REPO_PATH="$2"; shift ;;
        --fedavg) FEDAVG="$2"; shift ;;
        -h|--help) sed -n '2,32p' "$0"; exit 0 ;;
        *) die "unknown option $1 (see --help)" ;;
    esac
    shift || die "missing value"
done
[ -z "$FEDAVG" ] && FEDAVG="${REPO_PATH%/}/workloads/fedavg/fedavg"
case "$HOST_MEM" in hmc|ddr4) ;; *) die "--host-mem must be ddr4 or hmc" ;; esac
case "$MAX_INSTRS" in ''|*[!0-9]*) die "--max-instrs must be a number" ;; esac
awk -v x="$MAX_GB" 'BEGIN{exit !(x ~ /^[0-9]+(\.[0-9]*)?$/)}' || die "--max-gb must be a number"

IFS=, read -r -a D_LIST <<< "$DESIGNS"
IFS=, read -r -a C_LIST <<< "$CORES"
IFS=, read -r -a M_LIST <<< "$MODELS"
IFS=, read -r -a K_LIST <<< "$CLIENTS"
IFS=, read -r -a V_LIST <<< "$VARIANTS"
for x in "${D_LIST[@]}"; do design_info "$x" >/dev/null || die "unknown design '$x' (choose from host,host_pref,ndp_cm,ndp_aa)"; done
for x in "${M_LIST[@]}"; do model_d "$x" >/dev/null || die "unknown model '$x' (choose from mobilenetv2,resnet18,resnet50,tiny)"; done
for x in "${V_LIST[@]}"; do variant_info "$x" >/dev/null || die "unknown variant '$x' (choose from dense,fold2,sparse1,sparse10)"; done
for x in "${K_LIST[@]}"; do case "$x" in ''|*[!0-9]*|0) die "bad K '$x'" ;; esac; done
for c in "${C_LIST[@]}"; do
    case "$c" in ''|*[!0-9]*) die "bad core count '$c'" ;; esac
    if [ "$c" -lt 1 ] || { [ "$c" -gt $P ] && [ $((c % P)) -ne 0 ]; }; then
        die "cores must be 1..$P or a multiple of $P (got $c)"
    fi
done

# Fill one template and apply the ALIGNAGG settings.
render() {  # template cores stats command pim
    sed -e "s|NUMBER_CORES|$2|g" \
        -e "s|STATS_PATH|$3|g" \
        -e "s|COMMAND_STRING|\"$4\";|g" "$SIM/templates/$1" |
    awk -v instrs="$MAX_INSTRS" -v pim="$5" -v net="$NETWORK" -v mem="$HOST_MEM" '
        { line = $0; match(line, /^[ \t]*/); ind = substr(line, 1, RLENGTH); s = substr(line, RLENGTH + 1) }
        s ~ /^maxOffloadInstrs/ { print ind "maxOffloadInstrs = " instrs "L;"; next }
        s ~ /^maxTotalInstrs/   { print ind "maxTotalInstrs = " instrs "L;"; next }
        pim == 1 && s ~ /^\/\/[ \t]*networkOverhead/ { print ind "networkOverhead = " net ";"; next }
        pim == 0 && mem == "ddr4" && s ~ /^ramulatorConfig/ {
            print ind "ramulatorConfig = \"ramulator-configs/DDR4-config.cfg\";"; next }
        { print line }'
}

BASE="$ROOT/config_files/$TAG"
mkdir -p "$BASE" || die "cannot create $BASE"
RUNLIST="$BASE/runlist.txt"; MANIFEST="$BASE/manifest.csv"
echo "design,cores,model,d,K,variant,layout,affinity,pim,footprint_bytes,cfg,stats,command" > "$MANIFEST"
: > "$RUNLIST"
n=0; big=0; SKIPPED=()
for design in "${D_LIST[@]}"; do
    read -r tmpl layout affinity pim <<< "$(design_info "$design")"
    for cores in "${C_LIST[@]}"; do
        rel_dir="config_files/$TAG/$design/$cores"
        stats_dir="zsim_stats/$TAG/$design/$cores"
        mkdir -p "$ROOT/$rel_dir" "$ROOT/$stats_dir"
        for model in "${M_LIST[@]}"; do
            d=$(model_d "$model")
            for K in "${K_LIST[@]}"; do
                for variant in "${V_LIST[@]}"; do
                    fp=$(footprint_bytes "$d" "$K" "$variant")
                    name="${model}_K${K}_${variant}"
                    if awk -v fp="$fp" -v g="$MAX_GB" 'BEGIN{exit !(g > 0 && fp > g * 1e9)}'; then
                        SKIPPED+=("$(awk -v fp="$fp" 'BEGIN{printf "%.2f", fp/1e9}') GB: $design/$cores/$name")
                        continue
                    fi
                    read -r vnum param <<< "$(variant_info "$variant")"
                    command="$FEDAVG $cores $layout $d $K $affinity $vnum $param"
                    stats="$stats_dir/$name"
                    cfg="$rel_dir/$name.cfg"
                    render "$tmpl" "$cores" "$stats" "$command" "$pim" > "$ROOT/$cfg"
                    echo "$cfg" >> "$RUNLIST"
                    echo "$design,$cores,$model,$d,$K,$variant,$layout,$affinity,$pim,$fp,$cfg,$stats,$command" >> "$MANIFEST"
                    n=$((n + 1)); [ "$fp" -gt "$big" ] && big=$fp
                done
            done
        done
    done
done

echo "wrote $n configs under $BASE"
echo "run list: $RUNLIST"
echo "manifest: $MANIFEST"
awk -v b="$big" 'BEGIN{printf "largest footprint: %.2f GB\n", b/1e9}'
if [ ${#SKIPPED[@]} -gt 0 ]; then
    for s in "${SKIPPED[@]}"; do echo "skipped (footprint > --max-gb): $s"; done
fi
[ -e "$REPO/workloads/fedavg/fedavg" ] || \
    echo "warning: $REPO/workloads/fedavg/fedavg does not exist yet (build it with make in workloads/fedavg)"
echo "commands use: $FEDAVG"
exit 0
```

### `simulator/scripts/alignagg_run.sh`

```bash
#!/bin/bash
# Run ZSim on every config listed in a run list (from scripts/alignagg_configs.sh).
#
# usage (inside the container, from simulator/):
#   bash scripts/alignagg_run.sh config_files/<tag>/runlist.txt [JOBS]
#
# JOBS simulations run at once (default 1). Each ZSim instance reserves
# gmMBytes (8 GB in the templates) of shared memory and the program's own
# footprint, so raise JOBS only if the machine has the memory.
# Output of a run goes to <stats>.log; a run that reaches "ROI end" leaves
# <stats>.done and is skipped next time (delete the .done file to rerun it).
set -u

RUNLIST="${1:?usage: bash scripts/alignagg_run.sh RUNLIST [JOBS]}"
JOBS="${2:-1}"
export SIM="$(cd "$(dirname "$0")/.." && pwd)"
export ZSIM="${ZSIM:-$SIM/build/opt/zsim}"

[ -f "$RUNLIST" ] || { echo "run list not found: $RUNLIST"; exit 1; }
[ -x "$ZSIM" ] || { echo "ZSim not built: $ZSIM"; exit 1; }
cd "$SIM" || exit 1

run_one() {
    local cfg="$1" stats
    stats=$(sed -n 's/^ *stats = "\(.*\)";/\1/p' "$cfg")
    if [ -z "$stats" ]; then echo "FAILED $cfg (no stats path in config)"; return 1; fi
    if [ -f "$stats.done" ]; then echo "skip   $cfg (already done)"; return 0; fi
    mkdir -p "$(dirname "$stats")"
    rm -f "$stats".*                                  # no stale results
    local t0=$(date +%s)
    "$ZSIM" "$cfg" > "$stats.log" 2>&1
    local rc=$? t1=$(date +%s)
    if [ "$rc" = 0 ] && grep -q "ROI end" "$stats.log"; then
        touch "$stats.done"
        echo "done   $cfg ($((t1 - t0)) s)"
    else
        echo "FAILED $cfg (exit $rc, $((t1 - t0)) s; see $SIM/$stats.log)"
        return 1
    fi
}
export -f run_one

total=$(grep -c . "$RUNLIST")
echo "running $total configs, $JOBS at a time"
grep . "$RUNLIST" | xargs -P "$JOBS" -I{} bash -c 'run_one "$1"' _ {}
failed=$?
done_count=0
while read -r cfg; do
    [ -z "$cfg" ] && continue
    s=$(sed -n 's/^ *stats = "\(.*\)";/\1/p' "$cfg")
    [ -f "$s.done" ] && done_count=$((done_count + 1))
done < "$RUNLIST"
echo "finished: $done_count of $total configs done"
[ "$done_count" = "$total" ] && [ "$failed" = 0 ]
```

### `simulator/tests/alignagg/check_step5.sh`

```bash
#!/bin/bash
# Check the results of a run list produced by scripts/alignagg_configs.sh.
# Needs only bash and awk (no Python).
#
# usage (from simulator/): bash tests/alignagg/check_step5.sh config_files/<tag>/manifest.csv [ROOT]
#   ROOT is the folder the stats paths are relative to (default: .)
#
# Checks for every run:
#   C1  the log exists and the measured region finished ("ROI end")
#   C2  all designs and core counts give the same checksum for the same
#       model, K and variant
#   C3  ALIGNAGG (ndp_aa) runs print "affinity: OK"
#   C4  NDP runs: client-major remote_vault_fraction > 0.85; ALIGNAGG within a
#       tolerance (0.05, sparse 0.10) of 1 - min(T, 32) / 32 (T < 32 cores must
#       also serve vaults without a core; from 32 cores on it is ~0)
#   C5  host runs count no vault accesses (fraction 0 or not reported)
set -u

MANIFEST="${1:-}"
ROOT="${2:-.}"
if [ -z "$MANIFEST" ]; then sed -n '2,16p' "$0"; exit 2; fi
[ -f "$MANIFEST" ] || { echo "manifest not found: $MANIFEST"; exit 2; }

# One line per run: design cores model K variant pim log_state checksum affinity fraction
#   log_state: nolog | noroi | ok ; missing values are "-"
summarize() {
    local design cores model d K variant layout affinity pim fp cfg stats command
    local base state cs aff frac
    while IFS=, read -r design cores model d K variant layout affinity pim fp cfg stats command; do
        [ "$design" = design ] && continue
        [ -z "$design" ] && continue
        base="$ROOT/$stats"
        if [ ! -f "$base.log" ]; then state=nolog; cs=-; aff=-
        else
            if grep -q "ROI end" "$base.log"; then state=ok; else state=noroi; fi
            cs=$(sed -n 's/.*checksum=\([0-9.]*\).*/\1/p' "$base.log" | head -n 1)
            [ -z "$cs" ] && cs=-
            if grep -q "affinity: OK" "$base.log"; then aff=OK; else aff=-; fi
        fi
        frac=-
        if [ -f "$base.ramulator.stats" ]; then
            frac=$(awk '$1 == "ramulator.remote_vault_fraction" { print $2; exit }' "$base.ramulator.stats")
            [ -z "$frac" ] && frac=-
        fi
        echo "$design $cores $model $K $variant $pim $state $cs $aff $frac"
    done < <(tr -d '\r' < "$MANIFEST")
}

summarize | awk -v P=32 '
{
    n++
    design[n] = $1; cores[n] = $2; model[n] = $3; K[n] = $4; variant[n] = $5; pim[n] = $6
    state[n] = $7; cs[n] = $8; aff[n] = $9; frac[n] = $10
    name[n] = $3 "_K" $4 "_" $5
    prob[n] = ""
    if (state[n] == "nolog") prob[n] = prob[n] "|C1 no log"
    else if (state[n] == "noroi") prob[n] = prob[n] "|C1 ROI not finished"
    if (state[n] != "nolog") {
        if (cs[n] == "-") prob[n] = prob[n] "|C2 no checksum"
        else {
            key = $3 " K=" $4 " " $5
            if (!(key in first)) { first[key] = cs[n]; keys[++nk] = key; vals[key] = cs[n] }
            else if (index(" " vals[key] " ", " " cs[n] " ") == 0) vals[key] = vals[key] " " cs[n]
        }
    }
    if (design[n] == "ndp_aa" && aff[n] != "OK") prob[n] = prob[n] "|C3 affinity not OK"
    if (pim[n] == 1) {
        if (frac[n] == "-") prob[n] = prob[n] "|C4 no remote_vault_fraction"
        else if (design[n] == "ndp_cm" && !(frac[n] + 0 > 0.85))
            prob[n] = prob[n] sprintf("|C4 client-major fraction %.4f <= 0.85", frac[n])
        else if (design[n] == "ndp_aa") {
            t = cores[n] + 0; if (t > P) t = P
            expf = 1 - t / P
            tol = (variant[n] ~ /^sparse/) ? 0.10 : 0.05
            diff = frac[n] - expf; if (diff < 0) diff = -diff
            if (diff > tol) prob[n] = prob[n] sprintf("|C4 ALIGNAGG fraction %.4f, expected %.3f +- %.2f", frac[n], expf, tol)
        }
    } else if (frac[n] != "-" && frac[n] + 0 != 0)
        prob[n] = prob[n] sprintf("|C5 host run counted vault accesses (%.4f)", frac[n])
}
END {
    printf "%-10s %5s  %-28s %10s  %-16s %s\n", "design", "cores", "run", "remote", "checksum", "status"
    for (i = 1; i <= n; i++)
        printf "%-10s %5s  %-28s %10s  %-16s %s\n", design[i], cores[i], name[i],
               (frac[i] == "-" ? "-" : sprintf("%.4f", frac[i])), cs[i], (prob[i] == "" ? "ok" : "FAIL")
    print ""
    fails = 0
    for (j = 1; j <= nk; j++)
        if (vals[keys[j]] != first[keys[j]]) { print "FAIL  C2 checksums differ for " keys[j] ": " vals[keys[j]]; fails++ }
    for (i = 1; i <= n; i++) {
        m = split(substr(prob[i], 2), parts, "|")
        for (q = 1; q <= m; q++) { print "FAIL  " design[i] "/" cores[i] "/" name[i] ": " parts[q]; fails++ }
    }
    if (n == 0) { print "FAIL  manifest lists no runs"; fails++ }
    print (fails == 0 ? "STEP 5 RUN CHECK PASSED" : "STEP 5 RUN CHECK FAILED")
    exit (fails == 0 ? 0 : 1)
}'
```

### `simulator/tests/alignagg/test_step5_configs.sh`

```bash
#!/bin/bash
# Step 5 unit tests: config generator (scripts/alignagg_configs.sh) and result
# checker (tests/alignagg/check_step5.sh). Needs only bash, sed and awk.
#
# usage (from simulator/): bash tests/alignagg/test_step5_configs.sh
set -u

SIM="$(cd "$(dirname "$0")/../.." && pwd)"
GEN="$SIM/scripts/alignagg_configs.sh"
CHK="$SIM/tests/alignagg/check_step5.sh"
TMP="$(mktemp -d "${TMPDIR:-/tmp}/alignagg_step5_XXXXXX")"
trap 'rm -rf "$TMP"' EXIT
PASS=0; FAIL=0

CHECK() {  # CHECK <0 if ok> <message>
    if [ "$1" = 0 ]; then PASS=$((PASS + 1)); else FAIL=$((FAIL + 1)); echo "   FAIL: $2"; fi
}
ok() { "$@" >/dev/null 2>&1; echo $?; }

gen() {  # gen ROOT TAG [options]: run the generator quietly
    local root="$1" tag="$2"; shift 2
    bash "$GEN" --root "$root" --tag "$tag" --fedavg /x/fedavg "$@" > "$root/gen_$tag.out" 2>&1
}
manifest_rows() { tail -n +2 "$1/config_files/$2/manifest.csv" | tr -d '\r'; }

# ---------------------------------------------------------------------------
echo "T1 full default matrix"
R="$TMP/t1"; mkdir -p "$R"
gen "$R" t; CHECK $? "generator failed: $(cat "$R/gen_t.out")"
M="$R/config_files/t/manifest.csv"
n=$(manifest_rows "$R" t | wc -l)
CHECK $([ "$n" = 576 ]; echo $?) "expected 576 configs, got $n"
cmp -s <(manifest_rows "$R" t | awk -F, '{print $11}') "$R/config_files/t/runlist.txt"
CHECK $? "runlist does not list the configs in manifest order"
CHECK $([ "$(manifest_rows "$R" t | awk -F, '{print $12}' | sort -u | wc -l)" = 576 ]; echo $?) "stats paths are not unique"
CHECK $([ "$(manifest_rows "$R" t | awk -F, '{print $11}' | sort -u | wc -l)" = 576 ]; echo $?) "config paths are not unique"
missing=0
while IFS=, read -r _ _ _ _ _ _ _ _ _ _ cfg stats _; do
    [ -d "$R/$(dirname "$stats")" ] || missing=$((missing + 1))
    [ -f "$R/$cfg" ] || missing=$((missing + 1))
done < <(manifest_rows "$R" t)
CHECK $([ "$missing" = 0 ]; echo $?) "$missing config files or stats folders missing"

# ---------------------------------------------------------------------------
# T2 and T3 in one awk pass: read every config listed in the manifest.
check_configs() {  # ROOT TAG MEM(hmc|ddr4) NET(true|false) INSTRS
    tr -d '\r' < "$1/config_files/$2/manifest.csv" |
    awk -F, -v root="$1" -v mem="$3" -v net="$4" -v instrs="$5" '
    NR == 1 { next }
    {
        design = $1; cores = $2; model = $3; d = $4; K = $5; variant = $6; pim = $9
        cfg = root "/" $11; stats = $12; mcmd = $13
        ph = 0; ncores = 0; badcores = 0; cachesok = 0; pimv = ""; netv = ""; pref = 0
        tot = ""; off = ""; statsok = 0; open_b = 0; close_b = 0; memv = ""; cmd = ""
        while ((getline line < cfg) > 0) {
            if (line ~ /NUMBER_CORES|STATS_PATH|COMMAND_STRING|THREADS|PIM_ROOT/) ph = 1
            s = line; sub(/^[ \t]+/, "", s)
            if (s ~ /^cores = [0-9]+;/) { v = s; gsub(/[^0-9]/, "", v); ncores++; if (v != cores) badcores = 1 }
            if (s ~ /^caches = [0-9]+;/) { v = s; gsub(/[^0-9]/, "", v); if (v == cores) cachesok = 1 }
            if (s ~ /^pimMode = /) { pimv = s; sub(/^pimMode = /, "", pimv); sub(/;.*/, "", pimv) }
            if (s ~ /^networkOverhead = /) { netv = s; sub(/^networkOverhead = /, "", netv); sub(/;.*/, "", netv) }
            if (line ~ /l2prefetcher/) pref = 1
            if (s ~ /^maxTotalInstrs = /) { tot = s; sub(/^maxTotalInstrs = /, "", tot) }
            if (s ~ /^maxOffloadInstrs = /) { off = s; sub(/^maxOffloadInstrs = /, "", off) }
            if (index(line, "stats = \"" stats "\";")) statsok = 1
            open_b += gsub(/\{/, "{", line); close_b += gsub(/\}/, "}", line)
            if (s ~ /^ramulatorConfig = /) { memv = s; sub(/^ramulatorConfig = "/, "", memv); sub(/".*/, "", memv) }
            if (s ~ /^command = "/) { cmd = s; sub(/^command = "/, "", cmd); sub(/";.*/, "", cmd) }
        }
        close(cfg)
        p = ""
        if (ph) p = p " placeholder-left"
        if (ncores == 0 || badcores) p = p " cores"
        if (!cachesok) p = p " per-core-caches"
        if (pimv != (pim == 1 ? "true" : "false")) p = p " pimMode=" pimv
        if (pim == 1 && netv != net) p = p " networkOverhead=" netv
        if (pim == 0 && netv != "") p = p " networkOverhead-on-host"
        if (pref != (design == "host_pref")) p = p " prefetcher"
        if (tot != instrs "L;" || off != instrs "L;") p = p " instruction-limits"
        if (!statsok) p = p " stats-path"
        if (open_b != close_b) p = p " braces"
        want_mem = (pim == 0 && mem == "ddr4") ? "ramulator-configs/DDR4-config.cfg" : "ramulator-configs/HMC-config.cfg"
        if (memv != want_mem) p = p " memory=" memv
        if (p != "") { nbad2++; if (nbad2 <= 5) print "   T2 " $11 ":" p }
        # T3: the command line
        layout = (design == "ndp_aa") ? 1 : 0
        vv = (variant == "dense") ? "0 0" : (variant == "fold2") ? "1 2" : (variant == "sparse1") ? "2 1" : "2 10"
        dm = (model == "tiny") ? 1000000 : (model == "mobilenetv2") ? 3504872 : (model == "resnet18") ? 11689512 : 25557032
        want = "/x/fedavg " cores " " layout " " dm " " K " " layout " " vv
        if (cmd != want || mcmd != want) { nbad3++; if (nbad3 <= 3) print "   T3 " $11 ": [" cmd "], expected [" want "]" }
    }
    END { print "RESULT " nbad2 + 0 " " nbad3 + 0 }'
}

echo "T2 placeholders filled, per-design settings"
out=$(check_configs "$R" t ddr4 true 200000000000)
echo "$out" | grep -v '^RESULT' | grep 'T2'
read -r _ bad2 bad3 <<< "$(echo "$out" | grep '^RESULT')"
CHECK $([ "$bad2" = 0 ]; echo $?) "$bad2 config problems"
echo "T3 command line per design"
echo "$out" | grep -v '^RESULT' | grep 'T3'
CHECK $([ "$bad3" = 0 ]; echo $?) "$bad3 wrong command lines"

# ---------------------------------------------------------------------------
echo "T4 footprint estimate matches fedavg's formula"
fp_of() { awk -F, -v m="$2" -v k="$3" -v v="$4" '$3 == m && $5 == k && $6 == v { print $10; exit }' "$1"; }
d=11689512
dp=$(( ( (d + 63) / 64 + 31) / 32 * 32 * 64 ))
CHECK $([ $((dp % 2048)) = 0 ] && [ "$dp" -ge "$d" ]; echo $?) "padding"
CHECK $([ "$(fp_of "$M" resnet18 32 dense)" = $((33 * dp * 4)) ]; echo $?) "dense footprint"
CHECK $([ "$(fp_of "$M" resnet18 128 fold2)" = $((3 * dp * 4)) ]; echo $?) "fold footprint"
m=$(( (d + 50) / 100 ))
CHECK $([ "$(fp_of "$M" resnet18 8 sparse1)" = $((8 * m * 8 + dp * 4)) ]; echo $?) "sparse footprint"
R4="$TMP/t4"; mkdir -p "$R4"; gen "$R4" t --models tiny --clients 8 --variants dense --designs host --cores 1
CHECK $([ "$(fp_of "$R4/config_files/t/manifest.csv" tiny 8 dense)" = 36052992 ]; echo $?) \
      "dense d=1M K=8 equals fedavg's printed 36052992"

# ---------------------------------------------------------------------------
echo "T5 options: hmc host, no network overhead, max-gb, repo-path, bad input"
R5="$TMP/t5"; mkdir -p "$R5"
gen "$R5" a --host-mem hmc --no-network-overhead --max-instrs 5000 --designs host,ndp_aa \
    --cores 4 --models tiny --clients 8 --variants dense
CHECK $([ "$(manifest_rows "$R5" a | wc -l)" = 2 ]; echo $?) "expected 2 configs"
out=$(check_configs "$R5" a hmc false 5000)
echo "$out" | grep -v '^RESULT'
read -r _ bad2 bad3 <<< "$(echo "$out" | grep '^RESULT')"
CHECK $([ "$bad2" = 0 ] && [ "$bad3" = 0 ]; echo $?) "--host-mem hmc / --no-network-overhead / --max-instrs not applied"
gen "$R5" b --models resnet50 --clients 8,128 --variants dense --designs ndp_aa --cores 32 --max-gb 4
CHECK $([ "$(manifest_rows "$R5" b | awk -F, '{print $5}' | tr '\n' ' ')" = "8 " ]; echo $?) \
      "max-gb should keep K=8 (0.9 GB) and skip K=128 (13 GB)"
grep -q "skipped" "$R5/gen_b.out"; CHECK $? "skipped config not reported"
# generating on the host for the container: paths relative, command uses the container repo
bash "$GEN" --root "$R5" --tag h --repo-path /DAMOV --designs ndp_aa --cores 4 --models tiny \
     --clients 8 --variants dense > "$R5/gen_h.out" 2>&1
hlist=$(cat "$R5/config_files/h/runlist.txt")
CHECK $([ "$hlist" = "config_files/h/ndp_aa/4/tiny_K8_dense.cfg" ]; echo $?) \
      "run list paths must be relative to simulator/, got $hlist"
grep -q 'command = "/DAMOV/workloads/fedavg/fedavg 4 1 1000000 8 1 0 0";' "$R5/$hlist"
CHECK $? "--repo-path not used in the command"
CHECK $(! grep -q "$R5" "$R5/$hlist"; echo $?) "config contains a host path"
for bad in "--cores 48" "--models vgg" "--variants top5" "--designs gpu" "--host-mem ddr3" "--bogus 1"; do
    CHECK $([ "$(ok bash "$GEN" --root "$R5" --tag bad $bad)" = 2 ]; echo $?) "'$bad' accepted"
done

# ---------------------------------------------------------------------------
echo "T6 result checker"
R6="$TMP/t6"; mkdir -p "$R6"
gen "$R6" t --models tiny --clients 8 --variants dense,sparse1 --cores 4,32
M6="$R6/config_files/t/manifest.csv"

# write_fake_run STATS DESIGN CHECKSUM FRAC(- = no stats file) AFFINITY ROI(1/0)
write_fake_run() {
    local base="$R6/$1"
    {
        echo "[HOOKS] ROI begin"
        [ "$6" = 1 ] && echo "[HOOKS] ROI end"
        [ "$2" = ndp_aa ] && echo "affinity: $5 (migrated=0)"
        echo "checksum=$3 time=1.0 ms"
    } > "$base.log"
    if [ "$4" = - ]; then rm -f "$base.ramulator.stats"
    else printf "         ramulator.remote_vault_fraction            %s   # x\n" "$4" > "$base.ramulator.stats"; fi
}
# scenario MUTATION: writes all runs; MUTATION is a shell snippet that may change
# cs/frac/aff/roi based on design/cores/variant. Prints the checker output.
scenario() {
    local design cores model d K variant layout affinity pim fp cfg stats command cs frac aff roi t
    while IFS=, read -r design cores model d K variant layout affinity pim fp cfg stats command; do
        t=$cores; [ "$t" -gt 32 ] && t=32
        case "$design" in
            host) frac=0.000000 ;; host_pref) frac=- ;; ndp_cm) frac=0.968000 ;;
            ndp_aa) frac=$(awk -v t="$t" 'BEGIN{printf "%.6f", 1 - t/32 + 0.01}') ;;
        esac
        if [ "$variant" = dense ]; then cs=499.500000; else cs=4.990000; fi
        aff=OK; roi=1
        eval "${1:-:}"
        write_fake_run "$stats" "$design" "$cs" "$frac" "$aff" "$roi"
    done < <(manifest_rows "$R6" t)
    bash "$CHK" "$M6" "$R6" 2>&1
}
expect_fail() {  # expect_fail PATTERN MUTATION MESSAGE
    local out; out=$(scenario "$2"); local rc=$?
    echo "$out" | grep -q "^FAIL .*$1" && echo "$out" | grep -q "STEP 5 RUN CHECK FAILED"
    CHECK $? "$3"
}
out=$(scenario ""); rc=$?
CHECK $([ "$rc" = 0 ] && echo "$out" | grep -q "STEP 5 RUN CHECK PASSED"; echo $?) \
      "correct runs reported failures: $(echo "$out" | grep FAIL | head -3)"
expect_fail "C4 ALIGNAGG" '[ $design = ndp_aa ] && [ $cores = 32 ] && [ $variant = dense ] && frac=0.5' \
            "high ALIGNAGG fraction not reported"
expect_fail "C4 client-major" '[ $design = ndp_cm ] && frac=0.3' "low client-major fraction not reported"
expect_fail "C2 checksums differ" '[ $design = host ] && [ $variant = dense ] && cs=123.4' "checksum mismatch not reported"
expect_fail "C3" '[ $design = ndp_aa ] && aff=BROKEN' "affinity BROKEN not reported"
expect_fail "C1 ROI" '[ $design = host_pref ] && roi=0' "unfinished ROI not reported"
expect_fail "C5" '[ $design = host ] && frac=0.4' "host vault counts not reported"
expect_fail "C4 no remote" '[ $design = ndp_cm ] && frac=-' "missing stats not reported"
expect_fail "C4 ALIGNAGG" '[ $design = ndp_aa ] && [ $cores = 4 ] && frac=0.01' \
            "ALIGNAGG at 4 cores must be ~0.875, not ~0"
out=$(scenario '[ $design = ndp_aa ] && [ $cores = 4 ] && [ $variant = sparse1 ] && frac=0.96')
CHECK $(echo "$out" | grep -q "STEP 5 RUN CHECK PASSED"; echo $?) "sparse tolerance 0.10 not applied"
rm -f "$R6/zsim_stats/t/host/4/tiny_K8_dense.log"
out=$(bash "$CHK" "$M6" "$R6" 2>&1)
CHECK $(echo "$out" | grep -q "C1 no log"; echo $?) "missing log not reported"
# Windows line endings in the manifest must not matter
scenario "" > /dev/null; sed 's/$/\r/' "$M6" > "$R6/crlf.csv"
CHECK $(bash "$CHK" "$R6/crlf.csv" "$R6" > /dev/null 2>&1; echo $?) "CRLF manifest not handled"

echo
echo "$PASS checks passed, $FAIL failed"
if [ "$FAIL" = 0 ]; then echo "STEP 5 TESTS PASSED"; exit 0; else echo "STEP 5 TESTS FAILED"; exit 1; fi
```

### Step 5 unit tests (`test_step5_configs.sh`, 38 checks)

| Test | What it checks |
|---|---|
| T1 matrix | the default options give 576 configs; run list in manifest order; config and stats paths unique; every config file and stats folder created |
| T2 settings | in every config: no placeholder left; `cores` and per-core `caches` equal the core count; `pimMode` true only for NDP; `networkOverhead = true` only for NDP; prefetcher only in `host_pref`; instruction limits raised; stats path written; braces balanced; DDR4 for host and HMC for NDP by default |
| T3 commands | every command is `fedavg CORES LAYOUT d K AFFINITY VARIANT PARAM` with the right values for the design, model and variant, in the config and in the manifest |
| T4 footprint | the manifest's estimate equals `fedavg`'s formula (dense d = 1M, K = 8 gives exactly the 36052992 bytes `fedavg` printed) |
| T5 options | `--host-mem hmc` changes host configs only; `--no-network-overhead`; `--max-instrs`; `--max-gb 4` keeps ResNet-50 K = 8 (0.9 GB), skips and reports K = 128 (13 GB); `--repo-path /DAMOV` gives relative run-list paths, `/DAMOV/...` commands and no host path in any config; 48 cores, unknown model, variant, design, memory and option are rejected |
| T6 checker | on fabricated results: correct runs pass; it reports a high ALIGNAGG fraction, a low client-major fraction, ALIGNAGG ≈ 0 at 4 cores (must be ≈ 0.875), differing checksums, `affinity: BROKEN`, an unfinished ROI, a missing log, host runs that count vault accesses, and missing stats; sparse gets the wider 0.10 tolerance; a manifest with Windows line endings works |

How it was verified in the cloud session:

- The bash generator writes **byte-identical** configs, run list and manifest to the earlier
  Python version (which had its own 31 checks), for the full 576-config matrix, for
  `--host-mem ddr4 --no-network-overhead --max-gb 4 --max-instrs 5000` (544 configs), and for
  a mixed subset (48 configs).
- 10 planted bugs, each caught by at least one test: `networkOverhead` never on, ALIGNAGG run
  with affinity 0, wrong fold footprint, wrong stats path, `maxTotalInstrs` not raised, DDR4
  applied to NDP too, client-major threshold too low, ALIGNAGG expected 0 at every core count,
  sparse tolerance not widened, missing log ignored.
- End to end with a fake ZSim that runs the real `fedavg`: 24 configs (dense, sparse1, fold2;
  4 and 32 cores; all designs) generated for a second path to the repo, run with 2 jobs, and
  checked: PASSED. A forced crash of one run: the runner prints `FAILED ... see <log>`, ends
  with `23 of 24`, and the checker reports C1, C2 and C4 for that run.

### How to run Step 5 (inside the container)

The scripts do not need to be executable; they are started with `bash`.

**5a. Unit tests:**

```bash
docker exec -it damov_neardata_fedavg bash -c "cd /DAMOV/simulator && bash tests/alignagg/test_step5_configs.sh"
```

Pass condition: `38 checks passed, 0 failed` and `STEP 5 TESTS PASSED`. Takes a few seconds.

**5b. A real mini-sweep:** tiny model, K = 8, dense, 4 and 32 cores, all four designs (8
simulations).

```bash
docker exec -it damov_neardata_fedavg bash -c "cd /DAMOV/simulator && bash scripts/alignagg_configs.sh --tag smoke5 --models tiny --clients 8 --variants dense --cores 4,32"
```

It ends with `commands use: /DAMOV/workloads/fedavg/fedavg`.

```bash
docker exec -it damov_neardata_fedavg bash -c "cd /DAMOV/simulator && bash scripts/alignagg_run.sh config_files/smoke5/runlist.txt"
```

```bash
docker exec -it damov_neardata_fedavg bash -c "cd /DAMOV/simulator && bash tests/alignagg/check_step5.sh config_files/smoke5/manifest.csv"
```

Pass condition: `STEP 5 RUN CHECK PASSED`. Expected remote fractions: `ndp_cm` ≈ 0.97 at both
core counts; `ndp_aa` ≈ 0.875 at 4 cores and ≈ 0 at 32 cores. All 8 checksums equal.

**5c. File ownership** (host shell):

```bash
sudo chown -R neardata_fedavg:"$(id -gn neardata_fedavg)" /home/neardata_fedavg/DAMOV
```

### Decision: host memory (decided after Step 5)

The paper's Table I says DDR4-2400 for the host and HMC-like memory for NDP. DAMOV's host
templates use HMC. **Decision: follow the paper.** The generator's default became
`--host-mem ddr4` (it was `hmc` while the question was open); see "Step 5, part 3" below.

### Notes

- `alignagg_run.sh` runs one simulation at a time by default. Each ZSim instance reserves
  `gmMBytes` = 8 GB of shared memory plus the program's footprint, so only raise `JOBS` if
  the machine has the memory.
- A finished run leaves `<stats>.done` and is skipped when the run list is started again,
  so a long sweep can be resumed. Delete the `.done` file to rerun one.

### Step 5, part 2: fix a ZSim race with the stream prefetcher

**Found in run 5b:** `host_pref` crashed at 16, 32 and 64 cores (not at 4), every time, with

```
Failed assertion on build/opt/coherence_ctrls.cpp:125 '*state == S || *state == E'
```

in an L1 on a GETS, followed by a segfault. `OMP_WAIT_POLICY=PASSIVE` did not help. `host`
(same cores, no prefetcher) works.

**Cause (from the ZSim source).** Locking in ZSim is hand-over-hand: while a parent cache
handles a child's request it releases the child's lock (`coherence_ctrls.h`, `startAccess`) and
takes it back before it returns (`endAccess`). Normally the child's access ends right after
that, so its freshly filled line is safe. `StreamPrefetcher::access` (`prefetcher.cpp`) sits
between L1 and L2, and *after* the demand fill it sends one or two prefetches to the L2 with
the same child lock (`prefetcher.cpp:169`). The L2 releases the L1's lock again for each of
them. An invalidation that was waiting for that lock (another core writing the same line) then
removes the line the L1 has just filled, and the L1 finds it in state I.

Why 16, 32 and 64 cores but not 4: the client-major split gives each thread d/T floats. With
d = 1M that is 250000 floats at T = 4 (exactly 15625 cache lines, so no line is shared) but
62500 / 31250 / 15625 floats at T = 16 / 32 / 64, which do not end on a line boundary, so
neighbouring threads share a line of `w` that both write (false sharing). Any program with
shared or falsely shared lines can hit this.

**Fix:** accept the outcome. The data was delivered, so the load completes. The line is
gone afterwards, so the next access misses, as on real hardware. Two places:

1. In the L1, allow state I after a GETS fill and count how often it happens (new statistic
   `GETSInvRace`).
2. In the filter cache (ZSim's fast path in front of the L1), do not record the line as
   present if it is no longer valid. Otherwise later loads would keep hitting a line the L1 no
   longer holds.

Without a prefetcher the race cannot happen: the line is always valid at that point, the new
check never triggers, and `GETSInvRace` stays 0. So `host`, `ndp_cm` and `ndp_aa` are
unchanged. The new check is one tag lookup per filter-cache miss.

#### Edit 1: `simulator/src/coherence_ctrls.h` (declare the statistic)

Find:

```cpp
        Counter sharedRequests;
```

Add this line directly after it:

```cpp
        Counter profGETSInvRace; // ALIGNAGG: line invalidated while a prefetcher held our lock open
```

#### Edit 2: `simulator/src/coherence_ctrls.h` (register the statistic)

Find (in `initStats`, inside `class MESIBottomCC`):

```cpp
            sharedRequests.init("sharedRequests", "Shared Requests");
```

Add these two lines directly after it:

```cpp
            profGETSInvRace.init("GETSInvRace", "GETS fills invalidated before the access ended (prefetcher race)");
            parentStat->append(&profGETSInvRace);
```

#### Edit 3: `simulator/src/coherence_ctrls.cpp` (accept state I after a GETS fill)

Find (in `MESIBottomCC::processAccess`, `case GETS:`, around line 124):

```cpp
                profGETSMiss.inc();
                assert(*state == S || *state == E);
```

Replace with:

```cpp
                profGETSMiss.inc();
                /* ALIGNAGG: a StreamPrefetcher between this cache and its parent issues its
                 * prefetches after the demand fill, and the parent releases our lock while it
                 * handles them. An invalidation from another core can then take the line we
                 * just filled. The data was delivered, so the access completes; the line is
                 * simply gone afterwards (the next access misses).
                 */
                if (*state == I) profGETSInvRace.inc();
                assert(*state == S || *state == E || *state == I);
```

Leave the GETX assertion (`Wrong final state on GETX`) alone: the prefetcher passes GETX
straight through without prefetching, so it has no such window.

#### Edit 4: `simulator/src/filter_cache.h` (do not cache a line that is gone)

Find (in `replace`):

```cpp
            uint64_t respCycle  = access(req);
```

Add directly after it:

```cpp

            /* ALIGNAGG: with a stream prefetcher below this cache the line can be invalidated
             * before access() returns (see MESIBottomCC GETS). Then do not install it in the
             * filter, or later accesses would keep hitting a line we no longer hold.
             */
            int32_t lineId = array->lookup(pLineAddr, nullptr, false);
            if (lineId == -1 || !cc->isValid(lineId)) {
                filterArray[idx].wrAddr = -1L;
                filterArray[idx].rdAddr = -1L;
                futex_unlock(&filterLock);
                return respCycle;
            }
```

Reading the L1's tag array here is safe: we hold `filterLock`, and an invalidation of this
cache must take `filterLock` before it changes any state (`FilterCache::invalidate`).

**Checked in the cloud session:** both edited sources compile (syntax check with Pin's headers);
ZSim itself cannot be built there (its SConstruct needs Python 2), so the real test is your run
below.

#### Run (inside the container)

Rebuild ZSim, then delete the old results and rerun Step 5b and the 16/64-core prefetcher runs:

```bash
cd /DAMOV/simulator && sh scripts/compile.sh z
```

```bash
rm -rf zsim_stats/smoke5 zsim_stats/pf
```

```bash
bash scripts/alignagg_run.sh config_files/smoke5/runlist.txt && bash scripts/alignagg_run.sh config_files/pf/runlist.txt
```

```bash
bash tests/alignagg/check_step5.sh config_files/smoke5/manifest.csv
```

```bash
for f in zsim_stats/smoke5/*/*/*.zsim.out zsim_stats/pf/*/*/*.zsim.out; do printf "%-55s %s\n" "$f" "$(awk '/GETSInvRace:/ {s += $2} END {print s + 0}' "$f")"; done
```

Pass conditions:

- 8 of 8 and 2 of 2 runs done; `STEP 5 RUN CHECK PASSED`.
- Remote fractions and checksums as in attempt 1 (`ndp_aa` ≈ 0.875 and ≈ 0, `ndp_cm` ≈ 0.97,
  checksum 499500.027068).
- `GETSInvRace` is 0 for `host`, `ndp_cm` and `ndp_aa`, and small for `host_pref` at 16/32/64
  cores (a handful of races out of many accesses).

### Step 5, part 3: host memory follows the paper (DDR4-2400)

**Decision:** the host uses DDR4-2400, as in the paper's Table I ("DDR4-2400 (host); 3D-stacked,
HMC-like (NDP)"). DAMOV already ships `ramulator-configs/DDR4-config.cfg` (`DDR4_2400R`,
1 channel, 1 rank, `DDR4_4Gb_x8`), so only the generator's default changes.

Notes for the paper:
- Table I gives no channel count. DAMOV's config has **1 channel** (19.2 GB/s peak). Say so in
  Table I or Section III.
- That configuration is 4 GB. Ramulator drops address bits above its capacity, so larger
  footprints (ResNet-50, K = 128 is 13 GB) wrap around. This changes which rows conflict, not
  the amount of traffic, and only for the largest configurations.
- Host runs on DDR4 report no `remote_vault_fraction` (there are no vaults); the checker
  accepts that (C5).

#### Edit 1: `simulator/scripts/alignagg_configs.sh`

Find:

```bash
#   --host-mem hmc|ddr4   host memory (default hmc, DAMOV's choice; ddr4 = DDR4-2400)
```

Replace with:

```bash
#   --host-mem ddr4|hmc   host memory (default ddr4 = DDR4-2400, paper Table I; hmc = DAMOV's host template)
```

Find:

```bash
HOST_MEM=hmc; MAX_INSTRS=200000000000; MAX_GB=0; NETWORK=true
```

Replace with:

```bash
HOST_MEM=ddr4; MAX_INSTRS=200000000000; MAX_GB=0; NETWORK=true
```

Find:

```bash
*) die "--host-mem must be hmc or ddr4" ;;
```

Replace with:

```bash
*) die "--host-mem must be ddr4 or hmc" ;;
```

#### Edit 2: `simulator/tests/alignagg/test_step5_configs.sh`

The default is now checked for DDR4, and T5 checks the option the other way round (`hmc`).
Five lines change:

| Find | Replace with |
|---|---|
| `out=$(check_configs "$R" t hmc true 200000000000)` | `out=$(check_configs "$R" t ddr4 true 200000000000)` |
| `echo "T5 options: ddr4 host, no network overhead, max-gb, repo-path, bad input"` | `echo "T5 options: hmc host, no network overhead, max-gb, repo-path, bad input"` |
| `gen "$R5" a --host-mem ddr4 --no-network-overhead --max-instrs 5000 --designs host,ndp_aa \` | `gen "$R5" a --host-mem hmc --no-network-overhead --max-instrs 5000 --designs host,ndp_aa \` |
| `out=$(check_configs "$R5" a ddr4 false 5000)` | `out=$(check_configs "$R5" a hmc false 5000)` |
| `... "--host-mem ddr4 / --no-network-overhead / --max-instrs not applied"` | `... "--host-mem hmc / --no-network-overhead / --max-instrs not applied"` |

**Checked in the cloud session:** 38/38 checks pass; putting the default back to `hmc` makes
T2 fail (so the test really checks the default).

#### Run (inside the container)

```bash
cd /DAMOV/simulator && bash tests/alignagg/test_step5_configs.sh
```

Then a DDR4 host smoke run (4 simulations: host and host_pref at 4 and 32 cores):

```bash
bash scripts/alignagg_configs.sh --tag ddr5 --designs host,host_pref --models tiny --clients 8 --variants dense --cores 4,32
```

```bash
grep -h ramulatorConfig config_files/ddr5/*/*/*.cfg | sort | uniq -c
```

```bash
bash scripts/alignagg_run.sh config_files/ddr5/runlist.txt
```

```bash
bash tests/alignagg/check_step5.sh config_files/ddr5/manifest.csv
```

Pass conditions: `38 checks passed`; the `grep` shows only `DDR4-config.cfg` (4 times); 4 of 4
runs done; `STEP 5 RUN CHECK PASSED` with remote `-` and checksum 499500.027068 for all four.


---

## Step 6: Make the remote-vault penalty real, and correct for 64 NDP cores

**Goal:** remote vault accesses by NDP cores must cost extra time (the paper's "latency penalty
of [t] ns for every access to a remote unit"), and the cost must be right for up to 64 cores.

### What we found in DAMOV

`HMC_Memory::send` (PIM branch) computes a hop count for every NDP request on a 6×6 mesh
(vault v at (v / 6, v % 6)), multiplies it by 6 cycles for a read and 5 for a write, and stores
it in `req.hops`, but nothing reads `req.hops` (`grep -rn hops simulator/src simulator/ramulator`).
So `sim.networkOverhead = true`, which our Step 5 configs set, had **no effect**: remote
accesses cost the same as local ones. Our Step 3 decision ("use DAMOV's hop model as the
penalty; it already exists") was wrong, and Step 6 fixes it.

Two problems:

1. **No penalty is applied** (the hops are computed and thrown away).
2. **Cores ≥ 32 sit outside the mesh.** The origin is `coreid / 6, coreid % 6`. Core 32 lands at
   (5, 2), core 63 at (10, 3). Their accesses to their own home vault (c % 32) would pay up to 13
   hops once the penalty is applied.

### The change (only `simulator/ramulator/HMC_Memory.h`)

- Core c sits at its home vault `c % 32`, the same rule as the Step 3 counters and the work split
  in `fedavg.c`.
- When a request has `hops > 0`, its callback is wrapped: when the vault finishes, the response
  goes into a small queue and is handed to the requester `hops` memory cycles later. Each
  response waits only for its own delay: a local response is not stuck behind a remote one.
- Two new statistics: `network_delay_cycles` (total added cycles) and `remote_penalty_ns_avg`
  (average added delay per remote request, in ns).
- Host mode (non-PIM) is untouched. With `networkOverhead = false`, hops are 0 and nothing
  changes.

The penalty is DAMOV's own formula: 6 memory cycles per hop for a read and 5 for a write, at
tCK = 0.8 ns, i.e. **4.8 ns per hop for a read** and **4.0 ns per hop for a write**. Averaged over
random remote vaults that is about **18 ns** (the tests print it). For the paper: [t] is not a
constant but hop-dependent; report the formula and the measured `remote_penalty_ns_avg`.

### Edits to `simulator/ramulator/HMC_Memory.h`

#### Edit 1: declare the statistics

Find:

```cpp
  ScalarStat remote_vault_fraction;
```

Add directly after it:

```cpp
  // ALIGNAGG step 6: remote-vault network penalty actually applied
  ScalarStat network_delay_cycles;
  ScalarStat remote_penalty_ns_avg;
```

#### Edit 2: the queue of delayed responses

Find:

```cpp
    long clk = 0;
    bool pim_mode_enabled = false;
```

Replace with:

```cpp
    long clk = 0;
    // ALIGNAGG step 6: responses held back by the remote-vault network delay
    struct DelayedResponse { long ready; Request req; };
    vector<DelayedResponse> net_delayed;
    bool pim_mode_enabled = false;
```

#### Edit 3: register the statistics

Find (the block you added in Step 3):

```cpp
            .name("remote_vault_fraction")
            .desc("PIM mode: remote / (local + remote) vault requests")
            .precision(6)
            ;
```

Add directly after it:

```cpp
        network_delay_cycles
            .name("network_delay_cycles")
            .desc("PIM mode: total cycles of remote-vault network delay added to requests")
            .precision(0)
            ;
        remote_penalty_ns_avg
            .name("remote_penalty_ns_avg")
            .desc("PIM mode: average network delay per remote-vault request (ns)")
            .precision(6)
            ;
```

#### Edit 4: deliver delayed responses in `tick()`

Find (end of `void tick()`):

```cpp
        for (auto logic_layer : logic_layers) {
          logic_layer->tick();
        }
    }
```

Replace with:

```cpp
        for (auto logic_layer : logic_layers) {
          logic_layer->tick();
        }

        // ALIGNAGG step 6: deliver responses whose network delay has passed (in order)
        if (!net_delayed.empty()) {
          vector<Request> ready;
          size_t keep = 0;
          for (size_t i = 0; i < net_delayed.size(); i++) {
            if (net_delayed[i].ready <= clk) ready.push_back(net_delayed[i].req);
            else net_delayed[keep++] = net_delayed[i];
          }
          net_delayed.resize(keep, DelayedResponse{0, Request()});
          for (auto& r : ready) r.callback(r);
        }
    }
```

#### Edit 5: core position on the mesh (in `send`, PIM branch)

Find:

```cpp
            int vault_origin_x = req.coreid/6;
            int vault_origin_y = req.coreid%6;
```

Replace with:

```cpp
            // ALIGNAGG step 6: core c sits at its home vault c % 32 (cores 32..63 share
            // vaults 0..31); DAMOV used the core id itself, which puts cores >= 32 outside
            // the mesh and makes their local accesses pay hops.
            int num_vaults_mesh = spec->org_entry.count[int(HMC::Level::Vault)];
            int origin_vault = req.coreid >= 0 ? req.coreid % num_vaults_mesh : 0;
            int vault_origin_x = origin_vault/6;
            int vault_origin_y = origin_vault%6;
```

#### Edit 6: apply the delay (in `send`, PIM branch, a few lines below)

Find:

```cpp
            req.hops = hops;

            if(!ctrls[req.addr_vec[int(HMC::Level::Vault)]] -> receive(req)){
              return false;
            }
```

Replace with:

```cpp
            req.hops = hops;

            // ALIGNAGG step 6: DAMOV computed hops but never used them. Hold the
            // response back by `hops` memory cycles before the requester sees it.
            if (hops > 0) {
              auto orig_cb = req.callback;
              long delay = hops;
              req.callback = [this, orig_cb, delay](Request& r) {
                Request d = r;
                d.callback = orig_cb;
                net_delayed.push_back(DelayedResponse{clk + delay, d});
              };
            }

            if(!ctrls[req.addr_vec[int(HMC::Level::Vault)]] -> receive(req)){
              return false;
            }
            network_delay_cycles += hops;
```

#### Edit 7: the average penalty (in `finish()`, next to the Step 3 fraction)

Find:

```cpp
      double local_total = local_vault_requests.total();
      double remote_total = remote_vault_requests.total();
```

Add directly after it:

```cpp
      remote_penalty_ns_avg = remote_total > 0
          ? network_delay_cycles.value() * clk_ns() / remote_total : 0.0;
```

**Edit 6 replaces the old `receive` check; it must not be added next to it.** If the file calls
`receive` twice, every NDP request enters the vault queue twice and `send()` reports "refused"
for a request that was in fact accepted; the Step 6 test then stops with `STUCK: ...`. Check:

```bash
grep -c "receive(req)" simulator/ramulator/HMC_Memory.h
```

must print `1`.

Position check: Edits 5 and 6 are both inside `if(pim_mode_enabled){` in `send`; Edit 6's
`network_delay_cycles += hops;` must come right after the `receive` check, before the
`if (req.type == Request::Type::READ) {` counting block.

```bash
grep -n "if(pim_mode_enabled){\|int origin_vault\|net_delayed.push_back\|network_delay_cycles += hops\|Packet packet = form_request_packet(req);" simulator/ramulator/HMC_Memory.h
```

The five lines must come out in exactly that order (in the reference file: 758, 769, 794, 801, 825).

### New file: `simulator/tests/alignagg/test_step6_ramulator.cpp`

Drives Ramulator directly (like Step 3). In PIM mode the vault stamps each request with
`depart_hmc` (the cycle it finished); the test records the cycle at which the requester's callback
runs. The difference is exactly the network delay the model added.

```cpp
// test_step6_ramulator.cpp: unit tests for Step 6 (remote-vault network penalty).
// Drives Ramulator's HMC model directly through RamulatorWrapper, without ZSim.
// usage: ./test_step6_ramulator CORES MODE(pim|host) OVERHEAD(on|off) HMC_CONFIG
// Build and run all cases: make test6
//
// In PIM mode every request carries depart_hmc, the memory cycle at which the vault
// finished it. The test records the cycle at which the requester's callback runs;
// the difference is the network delay the model added.
#include "RamulatorWrapper.h"
#include "Request.h"
#include "StatType.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace ramulator;

static const int VAULTS = 32;     // HMC_4GB in HMC-config.cfg
static const double TCK = 0.8;    // H1MC_2500: ns per memory cycle
static int g_pass = 0, g_fail = 0;
#define CHECK(cond, ...) do {                                          \
        if (cond) { g_pass++; }                                        \
        else { g_fail++; std::printf("  FAIL %s:%d: ", __FILE__, __LINE__); \
               std::printf(__VA_ARGS__); std::printf("\n"); }          \
    } while (0)

static double read_scalar(const std::string &file, const std::string &name) {
    std::ifstream in(file);
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream ls(line);
        std::string key, val;
        ls >> key >> val;
        if (key == "ramulator." + name) return std::atof(val.c_str());
    }
    return -1;
}

static unsigned g_seed = 4242;
static unsigned rnd() { g_seed = g_seed * 1103515245u + 12345u; return g_seed >> 8; }
static long addr_in_vault(int v, int line) {
    long high = rnd() & ((1L << 19) - 1);           // bits 13..31
    return (high << 13) | ((long)v << 8) | ((long)line << 6);
}

// Expected delay: DAMOV's mesh, vault v at (v / 6, v % 6), core c at its home
// vault c % 32; 6 cycles per hop for a read, 5 for a write.
static int hops(int c, int v) {
    int o = c % VAULTS;
    return std::abs(v / 6 - o / 6) + std::abs(v % 6 - o % 6);
}
static int expected_delay(int c, int v, bool write, bool overhead) {
    if (!overhead) return 0;
    return hops(c, v) * (write ? 5 : 6);
}

struct Sent {
    int c, v; bool write; long issued, done_vault, delivered;
    Sent(int c_, int v_, bool w_) : c(c_), v(v_), write(w_), issued(-1), done_vault(-1), delivered(-1) {}
};

int main(int argc, char **argv) {
    if (argc < 5) {
        std::fprintf(stderr, "usage: %s CORES MODE(pim|host) OVERHEAD(on|off) HMC_CONFIG\n", argv[0]);
        return 2;
    }
    int cores = std::atoi(argv[1]);
    bool pim = std::string(argv[2]) == "pim";
    bool overhead = std::string(argv[3]) == "on";
    std::string stats = std::string("step6_") + argv[1] + "_" + argv[2] + "_" + argv[3] + ".stats";
    std::printf("Ramulator network penalty: cores=%d mode=%s overhead=%s\n",
                cores, pim ? "pim" : "host", overhead ? "on" : "off");

    Stats_ramulator::statlist.output(stats);
    RamulatorWrapper mem(argv[4], cores, 64, pim, false, "step6", overhead);

    long now = 0;                       // memory cycles ticked so far
    std::vector<Sent> sent;
    sent.reserve(100000);
    auto tick = [&]() { mem.tick(); now++; };
    auto answered = [&]() { size_t n = 0; for (auto &s : sent) if (s.delivered >= 0) n++; return n; };
    auto progress = [&](const char *what) {
        std::fprintf(stderr, "  [%s: %zu requests sent, %zu answered, cycle %ld]\n",
                     what, sent.size(), answered(), now);
        std::fflush(stderr);
    };
    auto issue = [&](int c, int v, bool write) {
        sent.push_back(Sent(c, v, write));
        size_t id = sent.size() - 1;
        auto cb = [&, id](Request &r) {
            sent[id].delivered = now + 1;     // the callback runs inside tick number now+1
            sent[id].done_vault = r.depart_hmc;
        };
        Request req(addr_in_vault(v, rnd() % 4), write ? Request::Type::WRITE : Request::Type::READ, cb, c);
        long waited = 0;
        while (!mem.send(req)) {
            tick();
            if (++waited == 1000000) {   // a vault that never accepts work: report, do not hang
                std::fprintf(stderr, "STUCK: core %d -> vault %d (%s) refused for %ld cycles "
                             "(request %zu, cycle %ld, %zu answered so far)\n", c, v,
                             write ? "write" : "read", waited, id, now, (size_t)answered());
                std::exit(3);
            }
        }
        sent[id].issued = now;
    };
    auto drain = [&]() {
        for (int i = 0; i < 20000; i++) tick();
    };

    // Phase A: one request at a time, every core in a sample to every vault,
    // reads and writes.
    std::vector<int> sample;
    for (int c = 0; c < cores; c++)
        if (c < 2 || c % 7 == 0 || c == 31 || c == 32 || c == 33 || c == cores - 1) sample.push_back(c);
    size_t phaseA_begin = sent.size();
    for (int c : sample)
        for (int v = 0; v < VAULTS; v++)
            for (int w = 0; w < 2; w++) {
                issue(c, v, w == 1);
                size_t id = sent.size() - 1;
                for (int i = 0; i < 5000 && sent[id].delivered < 0; i++) tick();
            }
    size_t phaseA_end = sent.size();
    progress("phase A done");

    // Phase B: many requests in flight at once (every core reads all 32 vaults
    // back to back), so a local response must not wait behind a remote one.
    size_t phaseB_begin = sent.size();
    for (int c = 0; c < cores; c++)
        for (int k = 0; k < VAULTS; k++) issue(c, (c * 7 + k * 13) % VAULTS, false);
    progress("phase B sent");
    drain();
    size_t phaseB_end = sent.size();
    progress("phase B drained");

    mem.finish();
    Stats_ramulator::statlist.printall();

    // T1: every request was answered exactly once.
    std::printf("T1 every request answered\n");
    int missing = 0;
    for (auto &s : sent) if (s.delivered < 0) missing++;
    CHECK(missing == 0, "%d of %zu requests never answered", missing, sent.size());

    if (pim) {
        // T2: delay after the vault = expected (0 when off, 6/5 cycles per hop when on).
        std::printf("T2 network delay per request (one at a time)\n");
        int bad = 0;
        for (size_t i = phaseA_begin; i < phaseA_end; i++) {
            Sent &s = sent[i];
            long got = s.delivered - s.done_vault;
            long want = expected_delay(s.c, s.v, s.write, overhead);
            if (got != want && bad++ < 5)
                std::printf("  core %d -> vault %d %s: delay %ld, expected %ld\n",
                            s.c, s.v, s.write ? "write" : "read", got, want);
        }
        CHECK(bad == 0, "%d requests with the wrong delay", bad);

        // T3: local accesses never pay, including cores 32..63 (DAMOV placed core
        // c >= 32 at mesh position c, outside the 6x6 mesh).
        std::printf("T3 local accesses pay nothing (all cores)\n");
        int bad_local = 0;
        for (size_t i = phaseA_begin; i < phaseB_end; i++) {
            Sent &s = sent[i];
            if (s.v == s.c % VAULTS && s.delivered - s.done_vault != 0) bad_local++;
        }
        CHECK(bad_local == 0, "%d local requests were delayed", bad_local);

        // T4: with many requests in flight each still gets exactly its own delay
        // (no head-of-line blocking behind a remote response).
        std::printf("T4 network delay per request (all in flight)\n");
        int bad_b = 0;
        for (size_t i = phaseB_begin; i < phaseB_end; i++) {
            Sent &s = sent[i];
            if (s.delivered - s.done_vault != expected_delay(s.c, s.v, s.write, overhead)) bad_b++;
        }
        CHECK(bad_b == 0, "%d of %zu in-flight requests with the wrong delay", bad_b, phaseB_end - phaseB_begin);

        // T5: statistics: total delay cycles and average penalty per remote request.
        std::printf("T5 statistics\n");
        double total = 0, remote = 0;
        for (auto &s : sent) {
            total += expected_delay(s.c, s.v, s.write, overhead);
            if (s.v != s.c % VAULTS) remote++;
        }
        double cyc = read_scalar(stats, "network_delay_cycles");
        double avg = read_scalar(stats, "remote_penalty_ns_avg");
        CHECK(cyc == total, "network_delay_cycles %g, expected %g", cyc, total);
        double want_avg = remote > 0 ? total * TCK / remote : 0;
        CHECK(std::fabs(avg - want_avg) < 1e-4, "remote_penalty_ns_avg %g, expected %g", avg, want_avg);
        if (overhead)
            std::printf("  average remote penalty: %.3f ns (%.0f remote requests)\n", avg, remote);
    } else {
        // T6: host mode: the flag changes nothing and no delay is counted.
        std::printf("T6 host mode: no network delay counted\n");
        double cyc = read_scalar(stats, "network_delay_cycles");
        CHECK(cyc == 0, "host mode counted %g network delay cycles", cyc);
    }

    // Host-mode latencies must not depend on the flag: print a fingerprint the
    // Makefile compares between the on and off runs.
    if (!pim) {
        unsigned long long fp = 1469598103934665603ull;
        for (auto &s : sent) { fp ^= (unsigned long long)(s.delivered - s.issued); fp *= 1099511628211ull; }
        std::printf("host latency fingerprint: %llx\n", fp);
    }

    std::printf("%d checks passed, %d failed\n", g_pass, g_fail);
    return g_fail != 0;
}
```

### Edit to `simulator/tests/alignagg/Makefile`

Find:

```make
test: test_step3_ramulator
```

Add directly **before** it:

```make
test_step6_ramulator: test_step6_ramulator.cpp $(RAM)/libramulator.so
	$(CXX) $(CXXFLAGS) -o $@ $< -L$(RAM) -lramulator -Wl,-rpath,$(abspath $(RAM))

```

Find:

```make
	@echo "STEP 3 RAMULATOR TESTS PASSED"
```

Add directly after it (recipe lines start with a **tab**):

```make

test6: test_step6_ramulator
	./test_step6_ramulator 64 pim on $(CONFIG)
	./test_step6_ramulator 64 pim off $(CONFIG)
	./test_step6_ramulator 32 pim on $(CONFIG)
	./test_step6_ramulator 4 pim on $(CONFIG)
	./test_step6_ramulator 4 host on $(CONFIG) > step6_host_on.out; st=$$?; cat step6_host_on.out; exit $$st
	./test_step6_ramulator 4 host off $(CONFIG) > step6_host_off.out; st=$$?; cat step6_host_off.out; exit $$st
	@a=$$(grep fingerprint step6_host_on.out); b=$$(grep fingerprint step6_host_off.out); \
	  if [ -n "$$a" ] && [ "$$a" = "$$b" ]; then echo "host latencies identical with and without the flag"; \
	  else echo "FAIL: host latencies differ with the flag"; exit 1; fi
	@echo "STEP 6 RAMULATOR TESTS PASSED"
```

Replace the `clean` recipe line

```make
	rm -f test_step3_ramulator step3_*.stats
```

with

```make
	rm -f test_step3_ramulator step3_*.stats test_step6_ramulator step6_*.stats step6_*.out
```

and the last line `.PHONY: test clean` with `.PHONY: test test6 clean`.

### Step 6 unit tests

| Test | What it checks |
|---|---|
| T1 | every request is answered exactly once (a vault that refuses a request for 1,000,000 cycles stops the test with `STUCK: ...` instead of hanging; progress lines show how far it got) |
| T2 | one request at a time, sampled cores (0, 1, multiples of 7, 31, 32, 33, last) to all 32 vaults, reads and writes: added delay = 6 × hops (read) / 5 × hops (write) with the flag on, 0 with it off |
| T3 | no local access is ever delayed, including cores 32..63 |
| T4 | every core reads all 32 vaults back to back (many requests in flight): each response still gets exactly its own delay (no head-of-line blocking) |
| T5 | `network_delay_cycles` = sum of expected delays; `remote_penalty_ns_avg` = that × 0.8 ns / remote requests |
| T6 | host mode counts no delay, and its latencies are identical with the flag on and off |

Runs: 64 cores on/off, 32 on, 4 on (PIM); 4 cores host on/off.

**Checked in the cloud session** (Ramulator built from this repo with the newer g++ and
`-include cstdint`): all runs pass; average remote penalty 18.2 ns (64 cores), 18.0 ns (32), 19.0 ns (4);
host fingerprints identical; Step 3's tests still pass. Planted bugs, each caught: DAMOV's original
code (no delay: 4 failures), old core position (5), head-of-line delivery (1), delay one cycle too
long (2), statistic not counted (2).

### Run (inside the container)

**6a. Unit tests** (rebuild Ramulator first):

```bash
cd /DAMOV/simulator && sh scripts/compile.sh r
```

```bash
cd /DAMOV/simulator/tests/alignagg && make test6 && make test
```

Pass condition: `STEP 6 RAMULATOR TESTS PASSED` and `STEP 3 RAMULATOR TESTS PASSED`.

**6b. ZSim: does the penalty show up in run time?** Keep the Step 5 results as the "no penalty"
reference, rerun the NDP designs, and add 64 cores:

```bash
cd /DAMOV/simulator && sh scripts/compile.sh z && mv zsim_stats/smoke5 zsim_stats/smoke5_nopenalty
```

```bash
bash scripts/alignagg_configs.sh --tag s6 --designs ndp_cm,ndp_aa --models tiny --clients 8 --variants dense --cores 4,32,64
```

```bash
bash scripts/alignagg_run.sh config_files/s6/runlist.txt && bash tests/alignagg/check_step5.sh config_files/s6/manifest.csv
```

```bash
for f in zsim_stats/smoke5_nopenalty/ndp_*/*/*.zsim.out zsim_stats/s6/*/*/*.zsim.out; do b=${f%.zsim.out}; printf "%-50s cycles %12s  penalty_ns %s\n" "$b" "$(awk '/^ *cycles:/ {if ($2 > m) m = $2} END {print m}' "$f")" "$(awk '$1 == "ramulator.remote_penalty_ns_avg" {print $2}' "$b.ramulator.stats")"; done
```

Pass conditions:

- 6 of 6 runs done; `STEP 5 RUN CHECK PASSED` (`ndp_cm` ≈ 0.97, `ndp_aa` ≈ 0.875 at 4 cores
  and ≈ 0 at 32 and 64 cores; same checksum).
- `remote_penalty_ns_avg` empty for the `smoke5_nopenalty` runs (old Ramulator) and about
  15–20 ns for the new ones.
- Cycles: `ndp_cm` clearly slower than its no-penalty run (almost every access is remote);
  `ndp_aa` at 32 cores about the same (almost nothing is remote).


---

## Step 7: Run the sweep

No code changes; this step uses the Step 5 tools. The sweep has 576 configurations; run time
grows roughly with d × K, so a calibration batch comes first.

### 7a. Calibration (inside the container)

Server: 96 CPUs, 125 GB RAM. 16 runs (MobileNetV2, K = 8, dense, all designs, 1/4/16/64 cores),
8 at a time, while recording peak memory:

```bash
df -h /DAMOV && cat /proc/sys/kernel/shmmax /proc/sys/kernel/shmall
```

```bash
cd /DAMOV/simulator && bash scripts/alignagg_configs.sh --tag cal --models mobilenetv2 --clients 8 --variants dense
```

```bash
(while sleep 30; do echo "$(date +%T) used $(free -g | awk '/Mem:/ {print $3}') GB"; done) > cal_mem.log 2>&1 & MEMPID=$!; time bash scripts/alignagg_run.sh config_files/cal/runlist.txt 8; kill $MEMPID
```

```bash
bash tests/alignagg/check_step5.sh config_files/cal/manifest.csv && sort -k3 -n cal_mem.log | tail -1
```

What to report: the per-run times printed by the runner (`done ... (N s)`), the total time, the
peak memory line, and the checker output. Pass condition: `STEP 5 RUN CHECK PASSED`.

### 7a results (your run, 2026-12-12)

16 of 16 done in 3 min 29 s (8 at a time); `STEP 5 RUN CHECK PASSED`; ALIGNAGG remote 0.97 /
0.87 / 0.50 / 0.006 at 1 / 4 / 16 / 64 cores (= 1 − T/32); peak memory 6 GB; disk 8.3 MB in
total. Per-run times 29–139 s (1-core NDP slowest); 1-core cycles: host 59.2M, host_pref 52.4M,
ndp_cm 143.7M, ndp_aa 146.7M.

Estimate for the full sweep (run time grows with d × K): about 240× this batch, i.e. 110–120
hours of single-run time; the longest run (ResNet-50, K = 128, dense, 1 core) about 4–5 h.
Disk: about 2–3 GB. Memory is the limit: ResNet-50 K = 128 dense needs 13.2 GB and ResNet-18
K = 128 dense 6.0 GB (32 runs); everything else ≤ 3.4 GB.

### 7b. The full sweep

Two run lists, each longest first: the 32 runs above 4 GB with 5 at a time (≤ 70 GB), the other
544 with 10 at a time (≤ 45 GB). Both run at the same time in the background, so closing the
terminal does not stop them. Expected wall time about 10 hours.

New file `simulator/scripts/alignagg_split.sh`:

```bash
#!/bin/bash
# Split a manifest (from alignagg_configs.sh) into two run lists, each ordered
# longest run first, so a sweep can run big-memory configs with fewer parallel
# jobs than the rest:
#   <dir>/runlist_big.txt    footprint > BIG_GB
#   <dir>/runlist_small.txt  the rest
#
# usage (from simulator/): bash scripts/alignagg_split.sh config_files/<tag>/manifest.csv [BIG_GB]
#   BIG_GB defaults to 4.
#
# Estimated work per run (only its order matters): dense d*K; fold 1.5*d*K;
# sparse K*d*p/100 + d; 1-core runs x3 (they are the slowest in the calibration).
set -u
MANIFEST="${1:?usage: bash scripts/alignagg_split.sh MANIFEST [BIG_GB]}"
BIG_GB="${2:-4}"
[ -f "$MANIFEST" ] || { echo "manifest not found: $MANIFEST"; exit 1; }
DIR="$(dirname "$MANIFEST")"

tr -d '\r' < "$MANIFEST" | awk -F, -v big="$BIG_GB" '
NR > 1 && $1 != "" {
    v = $6; w = $4 * $5
    if (v ~ /^sparse/) { p = (v == "sparse1") ? 1 : 10; w = $5 * $4 * p / 100 + $4 }
    else if (v == "fold2") w = 1.5 * w
    if ($2 == 1) w *= 3
    printf "%.0f %s %s\n", w, ($10 > big * 1e9 ? "big" : "small"), $11
}' | sort -k1,1nr > "$DIR/ranked.txt"

awk '$2 == "big"   {print $3}' "$DIR/ranked.txt" > "$DIR/runlist_big.txt"
awk '$2 == "small" {print $3}' "$DIR/ranked.txt" > "$DIR/runlist_small.txt"
echo "big   (> $BIG_GB GB): $(grep -c . "$DIR/runlist_big.txt") runs -> $DIR/runlist_big.txt"
echo "small:              $(grep -c . "$DIR/runlist_small.txt") runs -> $DIR/runlist_small.txt"
total=$(tr -d '\r' < "$MANIFEST" | awk -F, 'NR > 1 && $1 != ""' | wc -l)
[ "$(cat "$DIR/runlist_big.txt" "$DIR/runlist_small.txt" | grep -c .)" = "$total" ] || { echo "ERROR: lists do not cover the manifest"; exit 1; }
echo "longest first: $(head -n 1 "$DIR/runlist_big.txt" "$DIR/runlist_small.txt" | grep -v '^==' | grep . | tr '\n' ' ')"
```

Checked in the cloud session: on the default 576-config manifest it gives 32 big + 544 small,
the two lists together are exactly the manifest's configs, and the longest runs come first.

Run (inside the container, from `/DAMOV/simulator`):

```bash
bash scripts/alignagg_configs.sh --tag main && bash scripts/alignagg_split.sh config_files/main/manifest.csv
```

```bash
nohup bash scripts/alignagg_run.sh config_files/main/runlist_big.txt 5 > sweep_big.log 2>&1 &
```

```bash
nohup bash scripts/alignagg_run.sh config_files/main/runlist_small.txt 10 > sweep_small.log 2>&1 &
```

Progress, any time:

```bash
grep -c "^done" sweep_big.log sweep_small.log; grep FAILED sweep_*.log; free -g | head -2; tail -n 1 sweep_big.log sweep_small.log
```

When both logs end with `finished: ...`:

```bash
bash tests/alignagg/check_step5.sh config_files/main/manifest.csv > check_main.txt; tail -n 30 check_main.txt
```

A failed run can be retried by starting the same `alignagg_run.sh` line again: finished runs are skipped.

### 7c. Fix found in run 7b: stale timing record in the stream prefetcher

**What happened.** About a minute into the sweep, two `host_pref` 1-core runs (ResNet-18 and
ResNet-50, K = 128) stopped with exit 112:

```
pinbin: build/opt/ooo_core_recorder.cpp:249: void OOOCoreRecorder::recordAccess(...): Assertion `respCycle >= tr.respCycle' failed.
```

This was not memory. **Cause** (`simulator/src/prefetcher.cpp`, DAMOV's event-recording version
of `StreamPrefetcher::access`): `wbAcc.clear()` only resets `startEvent`
(`event_recorder.h`: `void clear() { startEvent = nullptr; }`), so `wbAcc.reqCycle` keeps
whatever was on the stack. When the demand load hits in the L2 it leaves no timing record, but
the prefetcher still uses `wbAcc.reqCycle` to compute the cycle it returns. If that leftover
value is a pointer-sized number, the returned cycle is huge. The L1 then stores the latency in a
32-bit variable (`uint32_t nextLevelLat` in `coherence_ctrls.cpp`), which truncates it, so the
core gets a response cycle earlier than the one in the timing record, and the assertion fails.
Whether this happens depends on leftover stack contents, so small runs (calibration, smoke)
passed. Designs without a prefetcher (`host`, `ndp_cm`, `ndp_aa`) never run this code.

**Edit 1: `simulator/src/prefetcher.cpp`** (in `StreamPrefetcher::access`, just after the first
`pfRespCycle = parent->access(pfReq);`).

Find:

```cpp
                    longerCycle = (wbAcc.reqCycle > pfRespCycle) ? wbAcc.reqCycle : pfRespCycle;
```

Replace with:

```cpp
                    /* ALIGNAGG: TimingRecord::clear() only resets startEvent, so wbAcc.reqCycle is
                     * stale stack data when the demand left no timing record (an L2 hit). A huge
                     * stale value broke the core's timing (OOOCoreRecorder respCycle assertion).
                     */
                    longerCycle = (wbAcc.isValid() && wbAcc.reqCycle > pfRespCycle) ? wbAcc.reqCycle : pfRespCycle;
```

**Edit 2: `simulator/src/ooo_core_recorder.cpp`** (line 249, in `recordAccess`). This changes
nothing in the timing; if the check ever fails again, it prints the values.

Find:

```cpp
        assert(respCycle >= tr.respCycle);
```

Replace with:

```cpp
        assert_msg(respCycle >= tr.respCycle, "core resp %ld < record resp %ld (record req %ld, %s, addr 0x%lx, curCycle %ld, dispatch %ld)", respCycle, tr.respCycle, tr.reqCycle, AccessTypeName(tr.type), tr.addr, curCycle, dispatchCycle);
```

Checked here: both files pass `g++ -fsyntax-only` against the ZSim and Pin headers. ZSim itself
is built only in your container.

#### Run (inside the container; the sweep must be stopped)

Make sure nothing from the sweep is still running (should print `0`):

```bash
pkill -f alignagg_run.sh; pkill -f "xargs -P"; pkill -f build/opt/zsim; pkill -f pinbin; sleep 5; ps aux | grep -c "[p]inbin"
```

**7c-1. Rebuild ZSim:**

```bash
cd /DAMOV/simulator && sh scripts/compile.sh z
```

**7c-2. Rerun the failing configuration for 5 minutes and measure its memory.** Before the fix
it failed after 31 s. The first command starts it in the background; the second prints the
memory still available every 30 s:

```bash
timeout 300 build/opt/zsim config_files/main/host_pref/1/resnet18_K128_dense.cfg > pf_fix_check.log 2>&1 &
```

```bash
for i in $(seq 10); do sleep 30; awk -v t="$(date +%T)" '/MemAvailable/ {printf "%s available %.1f GB\n", t, $2 / 1048576}' /proc/meminfo; done
```

Then (expect `0`, and the log ends with ZSim's normal output, not a `Panic`):

```bash
grep -c "Failed assertion\|Panic" pf_fix_check.log; tail -n 3 pf_fix_check.log
```

**7c-3. Check whether the earlier `host_pref` numbers changed.** Keep the calibration results
from before the fix, rerun only the four `host_pref` calibration runs (the others are done and
skipped), and compare cycles (largest per-core `cycles:` of the last dump):

```bash
mv zsim_stats/cal/host_pref zsim_stats/cal_host_pref_before_fix && bash scripts/alignagg_run.sh config_files/cal/runlist.txt 4
```

```bash
for c in 1 4 16 64; do for d in cal_host_pref_before_fix cal/host_pref; do printf "%-26s %2s cores: " "$d" "$c"; awk '/^===/ {if (m) last = m; m = 0} /^ *cycles:/ {if ($2 + 0 > m) m = $2 + 0} END {print (m ? m : last)}' zsim_stats/$d/$c/*.zsim.out; done; done
```

If the numbers are equal, the stale value was harmless in those runs (a leftover cycle count
smaller than the prefetch response), and earlier conclusions stand. If they differ, the new
ones are correct.

Send the outputs of 7c-2 and 7c-3. The memory numbers decide how many runs go in parallel when
the sweep restarts. Runs without a `.done` file (all of them so far) are simply run again.

**Your run 7c (2026-12-12): PASSED.** The failing configuration ran 5 minutes without an
assertion (the only `Panic` line is the harness reacting to `timeout`'s kill). Calibration
`host_pref` before → after the fix: 1 core 52419344 → 52419344 (identical); 4 cores 14733335 →
14706377; 16 cores 9612388 → 9590546; 64 cores 9728471 → 9721325 (all within 0.23%). Earlier
conclusions stand.

### 7d. Memory: turn off DAMOV's locality monitor (found in run 7c)

**What 7c-2 showed.** One ResNet-18 K = 128 run took about 6 GB in its first 30 s (its 6.0 GB
footprint, written before the ROI), then kept growing by about 1.6 GB per minute (11.7 GB after
4.5 minutes, still growing). **Cause:** in 1-core runs only (`zinfo->numCores == 1`,
`ooo_core.cpp` lines 357–359 and 401), DAMOV's `locality` class (`simulator/src/locality.*`)
records every load and store address, up to 2·10⁸ of them, in a vector and several maps, and
`finish()` then builds more maps from them. For our long streaming runs this is 15–30 GB per
1-core run, and the 1-core runs come first in both run lists (they are the longest), so several
ran together in run 7b. The locality numbers (`spatialLocality`, `temporalLocality` in
`zsim.out`) are DAMOV's workload characterisation; this study does not use them, and they do
not affect timing.

**Edit: `simulator/src/locality.h`** (line 31)

Find:

```cpp
  unsigned max_instructions = 200000000;
```

Replace with:

```cpp
  /* ALIGNAGG: was 200000000. Off: in 1-core runs this records every load/store address (vector +
   * maps), many GB for our large streams; the locality stats are not used and timing is unaffected. */
  unsigned max_instructions = 0;
```

With 0, `push_address` returns at once and `finish()` reports 0 for both locality numbers
(`get_*_locality` return 0 when nothing was recorded).

#### Run (inside the container)

**7d-1. Rebuild ZSim:**

```bash
cd /DAMOV/simulator && sh scripts/compile.sh z
```

**7d-2. Check memory now stays flat** (same configuration, 3 minutes). Available memory should
drop by about 6–7 GB in the first 30 s and then stay level:

```bash
timeout 180 build/opt/zsim config_files/main/host_pref/1/resnet18_K128_dense.cfg > pf_fix_check.log 2>&1 &
```

```bash
for i in $(seq 7); do sleep 30; awk -v t="$(date +%T)" '/MemAvailable/ {printf "%s available %.1f GB\n", t, $2 / 1048576}' /proc/meminfo; done
```

**7d-3. Restart the sweep: see 7e** (one runner for all 576 runs, held under a memory budget).

### 7e. Run the sweep under a memory budget (65–70 GB)

Your limit: the sweep may use at most 65–70 GB. Fixed job counts cannot promise that (run sizes go
from 0.1 to 13 GB), so a new runner decides from memory instead of a job count. It takes the
whole manifest (big and small together) and starts the next run only when:

- the runs already going plus the new one fit in the budget, each charged its footprint
  (manifest column `footprint_bytes`) plus 1 GB for ZSim and Pin;
- the memory really used since the runner started (MemAvailable at start minus now) plus the
  new run's charge also fits, which catches a run that needs more than its charge; and
- at least 10 GB stays available on the machine.

It follows `ranked.txt` (longest first) strictly: a big run is never overtaken by small ones, so
it cannot wait forever. A run that alone is larger than the budget runs by itself. Like
`alignagg_run.sh`, it skips runs with a `.done` file and writes `<stats>.log`. Run **one** copy
only: a second copy would have its own budget.

Default budget 68 GB, at most 16 runs at once. Optional settings through the environment:
`OVERHEAD_GB` (1), `RESERVE_GB` (10), `POLL` (5 s).

### New file: `simulator/scripts/alignagg_run_budget.sh`

```bash
#!/bin/bash
# Run every config of a manifest (from alignagg_configs.sh) under a memory budget.
#
# usage (inside the container, from simulator/):
#   bash scripts/alignagg_run_budget.sh config_files/<tag>/manifest.csv [BUDGET_GB] [MAX_JOBS]
#     BUDGET_GB  memory the sweep may use in total (default 68)
#     MAX_JOBS   at most this many simulations at once (default 16)
#
# Each run is charged its footprint (manifest column footprint_bytes) plus
# OVERHEAD_GB for ZSim and Pin. A run starts only when
#   - the charges of the running runs plus its own charge fit in BUDGET_GB,
#   - the memory really used since the start of this script (MemAvailable at
#     start minus MemAvailable now) plus its charge fits in BUDGET_GB, and
#   - at least RESERVE_GB stays available on the machine after its charge.
# A run whose charge alone exceeds BUDGET_GB runs on its own.
# Runs go in the order of <dir>/ranked.txt (from alignagg_split.sh: longest
# first), else manifest order, and strictly in that order (a big run is never
# overtaken by smaller ones, so it cannot starve).
# Like alignagg_run.sh: output of a run goes to <stats>.log; a run that reaches
# "ROI end" leaves <stats>.done and is skipped next time.
#
# Environment (all optional): OVERHEAD_GB (1), RESERVE_GB (10), POLL (5 s),
#   MEMINFO (/proc/meminfo; for tests), ZSIM (build/opt/zsim).
set -u

MANIFEST="${1:?usage: bash scripts/alignagg_run_budget.sh MANIFEST [BUDGET_GB] [MAX_JOBS]}"
BUDGET_GB="${2:-68}"
MAX_JOBS="${3:-16}"
OVERHEAD_GB="${OVERHEAD_GB:-1}"
RESERVE_GB="${RESERVE_GB:-10}"
POLL="${POLL:-5}"
MEMINFO="${MEMINFO:-/proc/meminfo}"
export SIM="$(cd "$(dirname "$0")/.." && pwd)"
export ZSIM="${ZSIM:-$SIM/build/opt/zsim}"

die() { echo "error: $*"; exit 1; }
[ -f "$MANIFEST" ] || die "manifest not found: $MANIFEST"
MANIFEST="$(cd "$(dirname "$MANIFEST")" && pwd)/$(basename "$MANIFEST")"
DIR="$(dirname "$MANIFEST")"
[ -x "$ZSIM" ] || die "ZSim not built: $ZSIM"
[ -r "$MEMINFO" ] || die "cannot read $MEMINFO"
cd "$SIM" || exit 1

to_mb() { awk -v g="$1" 'BEGIN { printf "%d\n", g * 1024 }'; }
BUDGET=$(to_mb "$BUDGET_GB"); OVERHEAD=$(to_mb "$OVERHEAD_GB"); RESERVE=$(to_mb "$RESERVE_GB")
[ "$BUDGET" -gt 0 ] || die "BUDGET_GB must be > 0"
[ "$MAX_JOBS" -ge 1 ] 2>/dev/null || die "MAX_JOBS must be >= 1"

avail_mb() { awk '/^MemAvailable:/ { printf "%d\n", $2 / 1024 }' "$MEMINFO"; }

# --- the runs, in order, with their charge in MB ------------------------------
declare -A CHARGE
while IFS=, read -r design cores model d K variant layout aff pim fp cfg rest; do
    [ "$design" = design ] && continue
    [ -z "$design" ] && continue
    CHARGE["$cfg"]=$(awk -v b="$fp" -v o="$OVERHEAD" 'BEGIN { printf "%d\n", b / 1048576 + o }')
done < <(tr -d '\r' < "$MANIFEST")
[ "${#CHARGE[@]}" -gt 0 ] || die "no runs in $MANIFEST"

ORDER=()
if [ -f "$DIR/ranked.txt" ]; then
    while read -r _ _ cfg; do [ -n "${CHARGE[$cfg]+x}" ] && ORDER+=("$cfg"); done < "$DIR/ranked.txt"
fi
if [ "${#ORDER[@]}" != "${#CHARGE[@]}" ]; then      # no or stale ranking: manifest order
    ORDER=()
    while IFS=, read -r design _ _ _ _ _ _ _ _ _ cfg _; do
        [ "$design" = design ] || [ -z "$design" ] && continue
        ORDER+=("$cfg")
    done < <(tr -d '\r' < "$MANIFEST")
fi

stats_of() { sed -n 's/^ *stats = "\(.*\)";/\1/p' "$1"; }

run_one() {
    local cfg="$1" stats t0 t1 rc
    stats=$(stats_of "$cfg")
    mkdir -p "$(dirname "$stats")"
    rm -f "$stats".*                                  # no stale results
    t0=$(date +%s)
    "$ZSIM" "$cfg" > "$stats.log" 2>&1
    rc=$?; t1=$(date +%s)
    if [ "$rc" = 0 ] && grep -q "ROI end" "$stats.log"; then
        touch "$stats.done"
        echo "done   $cfg ($((t1 - t0)) s)"
    else
        echo "FAILED $cfg (exit $rc, $((t1 - t0)) s; see $SIM/$stats.log)"
    fi
}

# --- scheduler ------------------------------------------------------------------
BASE=$(avail_mb)
declare -A RUN_CHARGE                                  # pid -> charge
PIDS=""                                               # running pids
CHARGED=0; PEAK=0
reap() {
    local p
    local keep=""
    for p in $PIDS; do
        if ! kill -0 "$p" 2>/dev/null; then
            wait "$p" 2>/dev/null
            CHARGED=$((CHARGED - RUN_CHARGE[$p])); unset "RUN_CHARGE[$p]"
        else
            keep="$keep $p"
        fi
    done
    PIDS=$keep
}

# Adopt simulations of this manifest that are already running (e.g. started by an earlier
# runner whose main process was stopped): charge them, do not start them again, and wait
# for them at the end. Their own runner helper still writes <stats>.done.
declare -A ADOPTED                                     # cfg -> pid
while read -r pid cfg; do
    [ -n "${CHARGE[$cfg]+x}" ] || continue
    [ -n "${ADOPTED[$cfg]+x}" ] && continue
    ADOPTED[$cfg]=$pid; RUN_CHARGE[$pid]=${CHARGE[$cfg]}; PIDS="$PIDS $pid"
    CHARGED=$((CHARGED + CHARGE[$cfg]))
done < <(ps -eo pid=,args= | awk '{ for (i = 2; i < NF; i++) if ($i ~ /zsim$/ && $NF ~ /\.cfg$/) { print $1, $NF; break } }')
PEAK=$CHARGED

echo "running ${#ORDER[@]} configs: budget ${BUDGET_GB} GB, at most $MAX_JOBS at once," \
     "overhead ${OVERHEAD_GB} GB per run, keep ${RESERVE_GB} GB free (available now $((BASE / 1024)) GB)"
[ "$(echo $PIDS | wc -w)" -gt 0 ] && echo "adopted $(echo $PIDS | wc -w) running simulations (charged $((CHARGED / 1024)) GB)"
for cfg in "${ORDER[@]}"; do
    stats=$(stats_of "$cfg")
    if [ -z "$stats" ]; then echo "FAILED $cfg (no stats path in config)"; continue; fi
    if [ -f "$stats.done" ]; then echo "skip   $cfg (already done)"; continue; fi
    if [ -n "${ADOPTED[$cfg]+x}" ]; then echo "adopt  $cfg (already running, pid ${ADOPTED[$cfg]})"; continue; fi
    need=${CHARGE[$cfg]}
    [ "$need" -gt "$BUDGET" ] && need=$BUDGET     # too big for the budget: runs alone
    waited=0
    while :; do
        reap
        now=$(avail_mb); used=$((BASE - now)); [ "$used" -lt "$CHARGED" ] && used=$CHARGED
        n=$(echo $PIDS | wc -w)
        if [ "$((now - need))" -ge "$RESERVE" ] && [ "$n" -lt "$MAX_JOBS" ] &&
           { [ "$n" = 0 ] || [ "$((used + need))" -le "$BUDGET" ]; }; then
            break
        fi
        if [ "$n" = 0 ] && [ "$waited" = 0 ]; then
            echo "wait   only $((now / 1024)) GB available, need $(((need + RESERVE) / 1024)) GB for $cfg"
        fi
        waited=1
        sleep "$POLL"
    done
    run_one "$cfg" &
    RUN_CHARGE[$!]=$need; PIDS="$PIDS $!"; CHARGED=$((CHARGED + need))
    [ "$CHARGED" -gt "$PEAK" ] && PEAK=$CHARGED
    echo "start  $cfg (charge $((need / 1024)).$(((need % 1024) * 10 / 1024)) GB, charged $((CHARGED / 1024)) GB, $((n + 1)) running)"
done
wait
reap
while [ -n "$(echo $PIDS)" ]; do sleep "$POLL"; reap; done   # adopted runs are not our children

done_count=0
for cfg in "${ORDER[@]}"; do
    s=$(stats_of "$cfg"); [ -n "$s" ] && [ -f "$s.done" ] && done_count=$((done_count + 1))
done
echo "finished: $done_count of ${#ORDER[@]} configs done (peak charged $((PEAK / 1024)) GB)"
[ "$done_count" = "${#ORDER[@]}" ]
```

### New file: `simulator/tests/alignagg/test_step7_budget.sh`

A fake ZSim (sleeps, then prints `ROI end`) and a fake `/proc/meminfo`; no real simulation.

```bash
#!/bin/bash
# Unit tests for scripts/alignagg_run_budget.sh, with a fake ZSim (sleeps, then
# prints "ROI end") and a fake /proc/meminfo. No real simulation is run.
# usage (from simulator/): bash tests/alignagg/test_step7_budget.sh
set -u
SIM="$(cd "$(dirname "$0")/../.." && pwd)"
SCRIPT="$SIM/scripts/alignagg_run_budget.sh"
[ -f "$SCRIPT" ] || { echo "missing $SCRIPT"; exit 1; }
W="$(mktemp -d "${TMPDIR:-/tmp}/budget_test.XXXXXX")"
trap 'rm -rf "$W"' EXIT
pass=0; fail=0
ok()  { echo "PASS $1"; pass=$((pass + 1)); }
bad() { echo "FAIL $1: $2"; fail=$((fail + 1)); }

mkdir -p "$W/scripts" "$W/config_files/t"
cp "$SCRIPT" "$W/scripts/"
cat > "$W/fakezsim" <<'EOF'
#!/bin/bash
cfg="$1"
s=$(sed -n 's/^ *sleep = \(.*\);/\1/p' "$cfg"); rc=$(sed -n 's/^ *rc = \(.*\);/\1/p' "$cfg")
echo "S $(date +%s%N) $cfg" >> "$EVLOG"
sleep "$s"
echo "E $(date +%s%N) $cfg" >> "$EVLOG"
[ "${rc:-0}" = 0 ] && echo "ROI end"
exit "${rc:-0}"
EOF
chmod +x "$W/fakezsim"
export ZSIM="$W/fakezsim" EVLOG="$W/events" POLL=0.05 OVERHEAD_GB=1 RESERVE_GB=10
meminfo() { printf 'MemTotal: 131072000 kB\nMemAvailable: %d kB\n' $(($1 * 1048576)) > "$W/meminfo"; }
export MEMINFO="$W/meminfo"

# runs: name footprint_GB sleep_s [rc]
mk() {  # tag then lines "name gb sleep rc"
    local tag=$1; shift
    mkdir -p "$W/config_files/$tag"
    echo "design,cores,model,d,K,variant,layout,affinity,pim,footprint_bytes,cfg,stats,command" > "$W/config_files/$tag/manifest.csv"
    local line name gb sl rc
    for line in "$@"; do
        read -r name gb sl rc <<< "$line"
        printf 'sys = {};\nstats = "zsim_stats/%s/%s";\nsleep = %s;\nrc = %s;\n' "$tag" "$name" "$sl" "${rc:-0}" \
            > "$W/config_files/$tag/$name.cfg"
        awk -v n="$name" -v g="$gb" -v t="$tag" 'BEGIN { printf "host,1,m,1,1,dense,cm,thread-id,0,%.0f,config_files/%s/%s.cfg,zsim_stats/%s/%s,cmd\n", g * 1073741824, t, n, t, n }' \
            >> "$W/config_files/$tag/manifest.csv"
    done
}
# peak of (sum of charges of runs running at once), from the event log; charge = gb + 1
peak() {  # tag
    awk -v man="$W/config_files/$1/manifest.csv" '
        BEGIN { while ((getline l < man) > 0) { split(l, f, ","); if (f[1] != "design") ch[f[11]] = f[10] / 1073741824 + 1 } }
        { ev[NR] = $1; ts[NR] = $2; cf[NR] = $3 }
        END {
            n = NR
            for (i = 1; i <= n; i++) for (j = i + 1; j <= n; j++) if (ts[j] < ts[i]) {
                t = ts[i]; ts[i] = ts[j]; ts[j] = t; t = ev[i]; ev[i] = ev[j]; ev[j] = t; t = cf[i]; cf[i] = cf[j]; cf[j] = t }
            cur = 0; pk = 0; maxn = 0; k = 0
            for (i = 1; i <= n; i++) {
                if (ev[i] == "S") { cur += ch[cf[i]]; k++ } else { cur -= ch[cf[i]]; k-- }
                if (cur > pk) pk = cur; if (k > maxn) maxn = k
            }
            printf "%.2f %d\n", pk, maxn
        }' "$EVLOG"
}
cd "$W" || exit 1

# T1: budget respected, all runs done
meminfo 120; rm -f "$EVLOG"
mk t1 "a 13 0.6" "b 13 0.6" "c 6 0.5" "d 6 0.5" "e 3 0.3" "f 3 0.3" "g 2 0.3" "h 1 0.2" "i 1 0.2" "j 0.5 0.2"
out=$(bash scripts/alignagg_run_budget.sh config_files/t1/manifest.csv 20 16 2>&1); rc=$?
read -r pk mx <<< "$(peak t1)"
if [ $rc = 0 ] && echo "$out" | grep -q "finished: 10 of 10" && awk -v p="$pk" 'BEGIN { exit !(p <= 20) }'; then
    ok "T1 budget 20 GB: 10/10 done, peak $pk GB at once ($mx runs)"
else bad "T1" "rc=$rc peak=$pk; $(echo "$out" | tail -n 2)"; fi

# T2: MAX_JOBS respected
rm -f "$EVLOG"; rm -rf zsim_stats/t1
bash scripts/alignagg_run_budget.sh config_files/t1/manifest.csv 1000 3 > /dev/null 2>&1
read -r pk mx <<< "$(peak t1)"
[ "$mx" -le 3 ] && ok "T2 MAX_JOBS 3: at most $mx at once" || bad "T2" "$mx at once"

# T3: finished runs are skipped
rm -f "$EVLOG"
out=$(bash scripts/alignagg_run_budget.sh config_files/t1/manifest.csv 20 16 2>&1)
[ "$(echo "$out" | grep -c '^skip')" = 10 ] && [ ! -s "$EVLOG" ] && ok "T3 rerun skips the 10 done runs" || bad "T3" "$(echo "$out" | tail -n 2)"

# T4: order from ranked.txt is followed (strict order, budget lets one run at a time)
mk t4 "x 1 0.1" "y 1 0.1" "z 1 0.1"
printf '9 small config_files/t4/z.cfg\n8 small config_files/t4/x.cfg\n7 small config_files/t4/y.cfg\n' > config_files/t4/ranked.txt
rm -f "$EVLOG"
bash scripts/alignagg_run_budget.sh config_files/t4/manifest.csv 2 16 > /dev/null 2>&1
o=$(awk '$1 == "S" { sub(/.*\//, "", $3); sub(/\.cfg$/, "", $3); printf "%s", $3 }' "$EVLOG")
[ "$o" = zxy ] && ok "T4 order from ranked.txt (z x y)" || bad "T4" "order $o"

# T5: a run larger than the budget runs alone, then the rest
mk t5 "huge 50 0.4" "s1 1 0.2" "s2 1 0.2"
rm -f "$EVLOG"
out=$(bash scripts/alignagg_run_budget.sh config_files/t5/manifest.csv 20 16 2>&1); rc=$?
first_end=$(awk '$1 == "E" && $3 ~ /huge/ { print $2 }' "$EVLOG")
s_start=$(awk '$1 == "S" && $3 ~ /s[12]/ { print $2 }' "$EVLOG" | sort -n | head -n 1)
[ $rc = 0 ] && [ -n "$first_end" ] && [ "$s_start" -gt "$first_end" ] && ok "T5 over-budget run (50 GB) ran alone" || bad "T5" "rc=$rc"

# T6: low available memory: waits until memory is freed elsewhere
mk t6 "m 5 0.1"
meminfo 12; rm -f "$EVLOG"
( sleep 1; meminfo 120 ) &
t0=$(date +%s%N)
out=$(bash scripts/alignagg_run_budget.sh config_files/t6/manifest.csv 20 16 2>&1)
st=$(awk '$1 == "S" { print $2 }' "$EVLOG")
wait
if echo "$out" | grep -q "^wait" && [ $(( (st - t0) / 1000000 )) -ge 900 ] && echo "$out" | grep -q "finished: 1 of 1"; then
    ok "T6 waits while only 12 GB available (needs 6 + 10 reserve), starts after"
else bad "T6" "$(echo "$out" | head -n 3)"; fi

# T7: memory really used elsewhere counts against the budget. p (charge 5) runs; b (charge 8)
# waits for p by charge (5 + 8 > 12); at 0.15 s 11 GB disappear elsewhere. When p ends, b starts
# alone. q (charge 2) would fit by charges (8 + 2 <= 12) but not by measured use (11 + 2 > 12),
# so it must wait for b to end.
mk t7 "p 4 0.4" "b 7 0.4" "q 1 0.1"
meminfo 120; rm -f "$EVLOG"
( sleep 0.15; meminfo 109 ) &
out=$(bash scripts/alignagg_run_budget.sh config_files/t7/manifest.csv 12 16 2>&1)
wait
be=$(awk '$1 == "E" && $3 ~ /\/b\.cfg/ { print $2 }' "$EVLOG"); qs=$(awk '$1 == "S" && $3 ~ /\/q\.cfg/ { print $2 }' "$EVLOG")
[ -n "$qs" ] && [ -n "$be" ] && [ "$qs" -gt "$be" ] && echo "$out" | grep -q "finished: 3 of 3" \
    && ok "T7 measured use (11 GB elsewhere) + charge 2 > 12 GB: q waits for b" || bad "T7" "b end $be q start $qs"

# T8: a failed run is reported and the exit code is non-zero
mk t8 "ok1 1 0.1" "bad 1 0.1 2"
meminfo 120
out=$(bash scripts/alignagg_run_budget.sh config_files/t8/manifest.csv 20 16 2>&1); rc=$?
echo "$out" | grep -q "^FAILED config_files/t8/bad.cfg (exit 2" && [ $rc != 0 ] && echo "$out" | grep -q "finished: 1 of 2" \
    && ok "T8 failure reported, exit $rc" || bad "T8" "rc=$rc $(echo "$out" | tail -n 2)"

# T9: a simulation already running (started by an earlier runner whose main process was stopped)
# is adopted: charged, not started again, waited for. Budget 8: b (charge 5) must wait for a (5).
mk t9 "a 4 1.0" "b 4 0.2"
meminfo 120; rm -f "$EVLOG"; mkdir -p zsim_stats/t9
( "$ZSIM" config_files/t9/a.cfg > zsim_stats/t9/a.log 2>&1; grep -q "ROI end" zsim_stats/t9/a.log && touch zsim_stats/t9/a.done ) &
sleep 0.2
out=$(bash scripts/alignagg_run_budget.sh config_files/t9/manifest.csv 8 16 2>&1); rc=$?
wait
na=$(grep -c '^S .*/a\.cfg' "$EVLOG"); ae=$(awk '$1 == "E" && $3 ~ /\/a\.cfg/ { print $2 }' "$EVLOG"); bs=$(awk '$1 == "S" && $3 ~ /\/b\.cfg/ { print $2 }' "$EVLOG")
if [ $rc = 0 ] && [ "$na" = 1 ] && [ -n "$bs" ] && [ "$bs" -gt "$ae" ] && echo "$out" | grep -q "^adopted 1 running" \
   && echo "$out" | grep -q "^adopt  config_files/t9/a.cfg" && echo "$out" | grep -q "finished: 2 of 2"; then
    ok "T9 running simulation adopted: started once, charged (b waits for it), counted when done"
else bad "T9" "rc=$rc a started $na times; $(echo "$out" | tail -n 3 | tr '\n' ' ')"; fi

echo "$pass passed, $fail failed"
[ "$fail" = 0 ]
```

### Step 7e unit tests (9 checks, about 8 s)

| Test | Checks |
|---|---|
| T1 | budget 20 GB, 10 runs of 1.5–14 GB charge: all done, never more than 20 GB charged at once |
| T2 | `MAX_JOBS` 3: never more than 3 at once |
| T3 | second start skips the 10 finished runs and runs nothing |
| T4 | order taken from `ranked.txt` |
| T5 | a 51 GB run with a 20 GB budget runs alone, the others after it |
| T6 | with only 12 GB available it waits (6 GB charge + 10 GB reserve), then starts once memory is freed |
| T7 | 11 GB taken elsewhere during the sweep: a run that fits by charges but not by measured use waits |
| T8 | a failed run is reported, exit code non-zero |
| T9 | a simulation already running (from a runner whose main process was stopped) is adopted: charged, not started again, counted when done |

Checked here: 9/9 pass, three times in a row. Each of four planted bugs (no adoption, no measured-use check,
no budget check, no reserve check) makes at least one test fail.

#### Run (inside the container, after 7d-1 and 7d-2)

**7e-1. Unit tests:**

```bash
cd /DAMOV/simulator && bash tests/alignagg/test_step7_budget.sh
```

Expect `9 passed, 0 failed`.

**7e-2. Start the sweep** (nothing else from the sweep should be running):

```bash
cd /DAMOV/simulator && nohup bash scripts/alignagg_run_budget.sh config_files/main/manifest.csv 68 > sweep.log 2>&1 &
```

**Progress, any time:**

```bash
grep -c "^done" sweep.log; grep FAILED sweep.log; tail -n 3 sweep.log; awk '/MemAvailable/ {printf "available %.1f GB\n", $2 / 1048576}' /proc/meminfo
```

The `start` lines show the charge of each run and the total charged. To stop starting new runs,
stop only the runner's main process (the oldest): `pkill -o -f alignagg_run_budget.sh`. The
simulations going and their helpers keep running and still write their `.done` files. (Plain
`pkill -f alignagg_run_budget.sh` would also kill the helpers: the simulations would finish but
leave no `.done`, so they would run again later.) Starting the runner again adopts the
simulations still running (see 7f) and continues with the rest.

When the log ends with `finished: ...`:

```bash
bash tests/alignagg/check_step5.sh config_files/main/manifest.csv > check_main.txt; tail -n 30 check_main.txt
```

### 7f. More runs at once without restarting (found in run 7e-2)

**What 7e-2 showed** (after ~2.5 h): 5 done, 16 running; load average 25 on 96 CPUs and 82 GB
available: the limit of 16 simulations at once, not memory or CPU, was holding the sweep back.
Simply restarting the runner with a higher limit would start the 16 running simulations a second
time (and delete their files). So the runner now **adopts** simulations that are already running:
at start it looks for processes `.../zsim <cfg>` whose cfg is in the manifest, charges them, does
not start them again, and at the end waits for them. Their old helper (the runner's background
subshell) is still alive and writes their `.done` file.

Checked here with a fake ZSim: a runner with limit 2 was started; after 1 s only its main process
was stopped (`pkill -o -f`); a new runner with limit 4 adopted the 2 running simulations, started
the other 6 (never more than 4 at once), and all 8 ended with a `.done` file. Unit test T9.

#### Run (inside the container)

Order matters: stop the old runner first, then replace the file.

**7f-1. Stop only the old runner's main process** (the oldest process with that name). Its
helpers and the 16 simulations keep running:

```bash
cd /DAMOV/simulator && pkill -o -f alignagg_run_budget.sh; sleep 2; ps -eo args | grep -c "[o]pt/zsim .*cfg"
```

Expect `16` (all simulations still running).

**7f-2. Replace `simulator/scripts/alignagg_run_budget.sh` and
`simulator/tests/alignagg/test_step7_budget.sh`** with the new versions (both in full in 7e
above), then run the tests (expect `9 passed, 0 failed`):

```bash
bash tests/alignagg/test_step7_budget.sh
```

**7f-3. Start the new runner**, same 68 GB budget, up to 40 at once, with its own log (the old
helpers still write to `sweep.log`):

```bash
nohup bash scripts/alignagg_run_budget.sh config_files/main/manifest.csv 68 40 > sweep2.log 2>&1 &
```

```bash
sleep 20; head -n 3 sweep2.log; grep -c "^adopt " sweep2.log; grep "^start" sweep2.log | tail -n 3
```

Expect `adopted 16 running simulations`, 16 `adopt` lines and new `start` lines.

**Progress, any time** (counts `.done` files, so both logs are covered):

```bash
d=$(find zsim_stats/main -name "*.done" | wc -l); r=$(ps -eo args | grep -c "[o]pt/zsim .*cfg"); echo "done $d, running $r, waiting $((576 - d - r))"; grep -h FAILED sweep.log sweep2.log; awk '/MemAvailable/ {printf "available %.1f GB\n", $2 / 1048576}' /proc/meminfo; uptime
```


---

## Step 8: Extract metrics and energy

**Goal:** one CSV row per run with the paper's metrics: aggregation time, speedup over the 1-core
host, words moved across the memory channel or a unit boundary, remote fraction, and energy.
Bash and awk only.

Facts it relies on (checked in the ZSim source):
- ZSim counts only the measured region: `zsim_roi_end` puts it back into fast-forward
  (`zsim.cpp`, `HandleMagicOp`).
- `zsim.out` can hold several dumps separated by `===`; the last one is final.
- Both templates run at 2400 MHz.
- The NDP template's `l3` is a pass-through (`bypass = true`), so NDP cores have their 32 kB L1
  only, as in Table I.

Metric definitions:

| column | definition |
|---|---|
| cycles | largest per-core `cycles` in the last dump (the measured region ends when the last core finishes) |
| time_ms | cycles / 2400 MHz |
| speedup | time of the 1-core `host` run with the same model, K and variant / this time |
| instrs | sum of per-core `instrs` in the last dump |
| dram_reqs | Ramulator `read_requests` + `write_requests` (64 B each) |
| words_moved | host: every DRAM request crosses the channel; NDP: every remote-vault request crosses a unit boundary; 16 words (4 B) per request |
| remote_frac, remote_penalty_ns | Step 3 and Step 6 statistics |
| hops | `network_delay_cycles` / (6 × reads + 5 × writes) / requests, i.e. delay cycles divided by the run's average cycles per hop |
| E_core_uJ | instrs × `E_INSTR_HOST` or `E_INSTR_NDP` |
| E_array_uJ | DRAM bits × `E_ARRAY_BIT` |
| E_move_uJ | host: DRAM bits × `E_OFFCHIP_BIT`; NDP: DRAM bits × `E_TSV_BIT` + hops × 512 × `E_HOP_BIT` |

**The energy parameters are placeholders** (100 / 50 pJ per instruction, 2 pJ/bit array, 15 pJ/bit
off-chip, 1 pJ/bit TSV, 0.5 pJ/bit per hop). Values must be chosen and cited in the paper; each one
can be set from the environment without editing the script, for example
`E_OFFCHIP_BIT=20 bash scripts/alignagg_metrics.sh ...`.

### New file: `simulator/scripts/alignagg_metrics.sh`

```bash
#!/bin/bash
# Extract the paper's metrics from a finished run list (Step 8).
# Needs only bash and awk (no Python).
#
# usage (from simulator/): bash scripts/alignagg_metrics.sh config_files/<tag>/manifest.csv [ROOT]
#   ROOT: folder the stats paths are relative to (default .)
# Writes <manifest dir>/results.csv and prints a summary.
#
# Per run (stats of the measured region only; ZSim fast-forwards outside it):
#   cycles      largest per-core "cycles" in the last dump of <stats>.zsim.out
#   time_ms     cycles / FREQ_MHZ (both templates run at 2400 MHz)
#   speedup     time of the 1-core host run with the same model, K and variant / time
#   instrs      sum of per-core "instrs" in the last dump
#   dram_reqs   ramulator read_requests + write_requests (64 B each)
#   words_moved words (4 B) that cross the memory channel (host: every DRAM request)
#               or a unit boundary (NDP: every remote-vault request): 16 per request
#   remote_frac, penalty_ns   from the Step 3 / Step 6 Ramulator statistics
#   hops        remote-vault hops, from network_delay_cycles (6 cycles per hop for a
#               read, 5 for a write; weighted by the run's read/write mix)
#   energy (uJ) core + DRAM array + data movement, with the parameters below
#
# Energy parameters (pJ). PLACEHOLDERS: choose values and cite their source in the
# paper; override any of them from the environment, e.g. E_OFFCHIP_BIT=15 bash ...
: "${FREQ_MHZ:=2400}"
: "${E_INSTR_HOST:=100}"   # host OOO core, per instruction (incl. its caches)
: "${E_INSTR_NDP:=50}"     # NDP core, per instruction (L1 only)
: "${E_ARRAY_BIT:=2}"      # DRAM array access, per bit (host and NDP)
: "${E_OFFCHIP_BIT:=15}"   # host: off-chip DDR4 channel I/O, per bit
: "${E_TSV_BIT:=1}"        # NDP: through-silicon vias inside the stack, per bit
: "${E_HOP_BIT:=0.5}"      # NDP: logic-layer network, per hop per bit
set -u

MANIFEST="${1:-}"
ROOT="${2:-.}"
if [ -z "$MANIFEST" ]; then sed -n '2,30p' "$0"; exit 2; fi
[ -f "$MANIFEST" ] || { echo "manifest not found: $MANIFEST"; exit 2; }
OUT="$(dirname "$MANIFEST")/results.csv"

# One line per run with the raw numbers ("-" when missing).
raw() {
    local design cores model d K variant layout affinity pim fp cfg stats command
    local zs rs zl rl
    while IFS=, read -r design cores model d K variant layout affinity pim fp cfg stats command; do
        [ "$design" = design ] && continue
        [ -z "$design" ] && continue
        zs="$ROOT/$stats.zsim.out"; rs="$ROOT/$stats.ramulator.stats"
        zl="- -"
        [ -f "$zs" ] && zl=$(awk '
            /^===/ { if (have) { c = cy; i = in_ } cy = 0; in_ = 0; have = 0; next }
            /^ *cycles:/ { have = 1; if ($2 + 0 > cy) cy = $2 + 0 }
            /^ *instrs:/ { in_ += $2 }
            END { if (have) { c = cy; i = in_ } if (c == "") print "- -"; else printf "%.0f %.0f\n", c, i }' "$zs")
        rl="- - - - - -"
        [ -f "$rs" ] && rl=$(awk '
            function v(k) { return (k in s) ? s[k] : "-" }
            $1 ~ /^ramulator\./ { k = substr($1, 11); if (!(k in s)) s[k] = $2 }
            END { print v("read_requests"), v("write_requests"), v("remote_vault_requests"),
                        v("remote_vault_fraction"), v("network_delay_cycles"), v("remote_penalty_ns_avg") }' "$rs")
        echo "$design $cores $model $d $K $variant $pim $zl $rl"
    done < <(tr -d '\r' < "$MANIFEST")
}

raw | awk -v f="$FREQ_MHZ" -v eih="$E_INSTR_HOST" -v ein="$E_INSTR_NDP" -v ea="$E_ARRAY_BIT" \
          -v eo="$E_OFFCHIP_BIT" -v et="$E_TSV_BIT" -v eh="$E_HOP_BIT" -v out="$OUT" '
function num(x) { return x == "-" ? 0 : x + 0 }
{
    n++
    design[n] = $1; cores[n] = $2; model[n] = $3; K[n] = $5; variant[n] = $6; pim[n] = $7
    cyc[n] = $8; ins[n] = $9; rd[n] = $10; wr[n] = $11; rem[n] = $12; frac[n] = $13
    dly[n] = $14; pen[n] = $15
    ok[n] = (cyc[n] != "-" && cyc[n] > 0)
    t[n] = ok[n] ? cyc[n] / (f * 1000.0) : 0               # ms
    key = model[n] " " K[n] " " variant[n]
    if (design[n] == "host" && cores[n] == 1 && ok[n]) base[key] = t[n]
}
END {
    print "design,cores,model,K,variant,cycles,time_ms,speedup,instrs,dram_reqs,words_moved,remote_frac,remote_penalty_ns,hops,E_core_uJ,E_array_uJ,E_move_uJ,E_total_uJ" > out
    printf "%-9s %5s %-24s %12s %10s %8s %12s %7s %10s\n", "design", "cores", "run", "cycles", "time_ms", "speedup", "words_moved", "remote", "E_tot_uJ"
    missing = 0
    for (i = 1; i <= n; i++) {
        key = model[i] " " K[i] " " variant[i]
        reqs = num(rd[i]) + num(wr[i])
        bits = reqs * 512
        if (pim[i] == 1) {
            words = num(rem[i]) * 16
            mix = reqs > 0 ? (6 * num(rd[i]) + 5 * num(wr[i])) / reqs : 6
            hops = num(dly[i]) / mix
            ecore = num(ins[i]) * ein
            emove = bits * et + hops * 512 * eh
        } else {
            words = reqs * 16
            hops = 0
            ecore = num(ins[i]) * eih
            emove = bits * eo
        }
        earr = bits * ea
        sp = (ok[i] && (key in base)) ? base[key] / t[i] : ""
        if (!ok[i]) missing++
        printf "%s,%s,%s,%s,%s,%s,%s,%s,%s,%.0f,%.0f,%s,%s,%.0f,%.3f,%.3f,%.3f,%.3f\n",
            design[i], cores[i], model[i], K[i], variant[i],
            ok[i] ? cyc[i] : "", ok[i] ? sprintf("%.6f", t[i]) : "", sp == "" ? "" : sprintf("%.4f", sp),
            ins[i] == "-" ? "" : ins[i], reqs, words,
            frac[i] == "-" ? "" : frac[i], pen[i] == "-" ? "" : pen[i], hops,
            ecore / 1e6, earr / 1e6, emove / 1e6, (ecore + earr + emove) / 1e6 > out
        printf "%-9s %5s %-24s %12s %10s %8s %12.0f %7s %10.1f\n", design[i], cores[i],
            model[i] "_K" K[i] "_" variant[i], ok[i] ? cyc[i] : "-", ok[i] ? sprintf("%.3f", t[i]) : "-",
            sp == "" ? "-" : sprintf("%.2f", sp), words, frac[i] == "-" ? "-" : sprintf("%.4f", frac[i]),
            (ecore + earr + emove) / 1e6
    }
    print ""
    print n " runs, " missing " without results; written to " out
    exit missing > 0 ? 1 : 0
}'
```

### New file: `simulator/tests/alignagg/test_step8_metrics.sh`

```bash
#!/bin/bash
# Step 8 unit tests: scripts/alignagg_metrics.sh on fabricated stats with known answers.
# usage (from simulator/): bash tests/alignagg/test_step8_metrics.sh
set -u
SIM="$(cd "$(dirname "$0")/../.." && pwd)"
GEN="$SIM/scripts/alignagg_configs.sh"
MET="$SIM/scripts/alignagg_metrics.sh"
TMP="$(mktemp -d "${TMPDIR:-/tmp}/alignagg_step8_XXXXXX")"
trap 'rm -rf "$TMP"' EXIT
PASS=0; FAIL=0
CHECK() { if [ "$1" = 0 ]; then PASS=$((PASS + 1)); else FAIL=$((FAIL + 1)); echo "   FAIL: $2"; fi; }
near() { awk -v a="$1" -v b="$2" 'BEGIN { d = a - b; if (d < 0) d = -d; exit !(d <= 1e-6 * (b < 0 ? -b : b) + 1e-9) }'; }

bash "$GEN" --root "$TMP" --tag t --models tiny --clients 8 --variants dense,sparse1 --cores 1,4 \
     --fedavg /x/fedavg > /dev/null
M="$TMP/config_files/t/manifest.csv"

# Fabricated results. Cycles per core are given per run; the zsim.out has an
# earlier partial dump that must be ignored.
# zsim_out STATS "c0 c1 ..." "i0 i1 ..."
zsim_out() {
    local f="$TMP/$1.zsim.out" k=0
    local -a ins=($3)
    {
        echo "# zsim stats"; echo "==="
        echo "root: # Stats"; echo " ooo: # Core stats"
        echo "  ooo-0: # Core stats"; echo "   cycles: 5 # x"; echo "   instrs: 7 # x"
        echo "==="
        echo "root: # Stats"; echo " ooo: # Core stats"
        for c in $2; do
            echo "  ooo-$k: # Core stats"; echo "   cycles: $c # x"; echo "   cCycles: 999999999 # x"
            echo "   instrs: ${ins[$k]} # x"; echo "   approxInstrs: 123 # x"; k=$((k + 1))
        done
        echo "==="
    } > "$f"
}
# ram_stats STATS reads writes [remote frac delay penalty]
ram_stats() {
    local f="$TMP/$1.ramulator.stats"
    {
        printf "ramulator.read_requests %s # x\n 0 %s\n" "$2" "$2"
        printf "ramulator.write_requests %s # x\n 0 %s\n" "$3" "$3"
        if [ $# -gt 3 ]; then
            printf "ramulator.remote_vault_requests %s # x\n" "$4"
            printf "ramulator.remote_vault_fraction %s # x\n" "$5"
            printf "ramulator.network_delay_cycles %s # x\n" "$6"
            printf "ramulator.remote_penalty_ns_avg %s # x\n" "$7"
        fi
    } > "$f"
}
st() { echo "zsim_stats/t/$1/$2/tiny_K8_$3"; }

for v in dense sparse1; do
    # host, 1 core: 2,400,000 cycles = 1 ms
    zsim_out "$(st host 1 $v)" "2400000" "1000"
    ram_stats "$(st host 1 $v)" 900 100
    zsim_out "$(st host 4 $v)" "1200000 1000000 600000 900000" "10 20 30 40"
    ram_stats "$(st host 4 $v)" 900 100
    zsim_out "$(st host_pref 1 $v)" "1200000" "1000"
    ram_stats "$(st host_pref 1 $v)" 900 100
    zsim_out "$(st host_pref 4 $v)" "600000 600000 600000 600000" "1 1 1 1"
    ram_stats "$(st host_pref 4 $v)" 900 100
    # NDP: 1000 requests, 960 remote; delay 6*hops for 800 reads + 5*hops for 200 writes
    zsim_out "$(st ndp_cm 1 $v)" "4800000" "2000"
    ram_stats "$(st ndp_cm 1 $v)" 800 200 960 0.96 5800 18.5
    zsim_out "$(st ndp_cm 4 $v)" "800000 800000 800000 800000" "500 500 500 500"
    ram_stats "$(st ndp_cm 4 $v)" 800 200 960 0.96 5800 18.5
    zsim_out "$(st ndp_aa 1 $v)" "4800000" "2000"
    ram_stats "$(st ndp_aa 1 $v)" 800 200 960 0.96 5800 18.5
    zsim_out "$(st ndp_aa 4 $v)" "300000 300000 300000 300000" "500 500 500 500"
    ram_stats "$(st ndp_aa 4 $v)" 800 200 0 0.0 0 0
done

out=$(E_INSTR_HOST=100 E_INSTR_NDP=50 E_ARRAY_BIT=2 E_OFFCHIP_BIT=15 E_TSV_BIT=1 E_HOP_BIT=0.5 \
      bash "$MET" "$M" "$TMP" 2>&1); rc=$?
R="$TMP/config_files/t/results.csv"
col() {  # col DESIGN CORES VARIANT COLUMN-NAME
    awk -F, -v d="$1" -v c="$2" -v v="$3" -v name="$4" '
        NR == 1 { for (i = 1; i <= NF; i++) h[$i] = i; next }
        $1 == d && $2 == c && $5 == v { print $(h[name]) }' "$R"
}

echo "T1 output"
CHECK $([ "$rc" = 0 ] && [ -f "$R" ]; echo $?) "metrics failed (rc $rc): $out"
CHECK $([ "$(tail -n +2 "$R" | wc -l)" = 16 ]; echo $?) "expected 16 result rows"

echo "T2 cycles from the last dump, largest core; instructions summed"
CHECK $([ "$(col host 4 dense cycles)" = 1200000 ]; echo $?) "host/4 cycles $(col host 4 dense cycles), expected 1200000"
CHECK $([ "$(col host 4 dense instrs)" = 100 ]; echo $?) "host/4 instrs $(col host 4 dense instrs), expected 100 (not 7, not approxInstrs)"
near "$(col host 1 dense time_ms)" 1; CHECK $? "host/1 time $(col host 1 dense time_ms), expected 1 ms"

echo "T3 speedup over the 1-core host of the same model, K and variant"
near "$(col host 1 dense speedup)" 1;   CHECK $? "host/1 speedup should be 1"
near "$(col host 4 dense speedup)" 2;   CHECK $? "host/4 speedup $(col host 4 dense speedup), expected 2"
near "$(col ndp_aa 4 dense speedup)" 8; CHECK $? "ndp_aa/4 speedup $(col ndp_aa 4 dense speedup), expected 8"
near "$(col ndp_cm 1 sparse1 speedup)" 0.5; CHECK $? "ndp_cm/1 sparse1 speedup, expected 0.5"

echo "T4 words moved: host = all DRAM requests, NDP = remote requests (16 words each)"
CHECK $([ "$(col host 1 dense words_moved)" = 16000 ]; echo $?) "host words $(col host 1 dense words_moved), expected 16000"
CHECK $([ "$(col ndp_cm 4 dense words_moved)" = 15360 ]; echo $?) "ndp_cm words $(col ndp_cm 4 dense words_moved), expected 15360"
CHECK $([ "$(col ndp_aa 4 dense words_moved)" = 0 ]; echo $?) "ndp_aa/4 words $(col ndp_aa 4 dense words_moved), expected 0"

echo "T5 hops from network_delay_cycles and the read/write mix"
# mix = (6*800 + 5*200) / 1000 = 5.8 cycles per hop; 5800 / 5.8 = 1000 hops
CHECK $([ "$(col ndp_cm 4 dense hops)" = 1000 ]; echo $?) "hops $(col ndp_cm 4 dense hops), expected 1000"

echo "T6 energy"
# host/1: core 1000*100 pJ; array 1000*512*2; move 1000*512*15 (pJ) -> uJ
near "$(col host 1 dense E_core_uJ)" 0.1;     CHECK $? "host E_core $(col host 1 dense E_core_uJ), expected 0.1"
near "$(col host 1 dense E_array_uJ)" 1.024;  CHECK $? "host E_array $(col host 1 dense E_array_uJ), expected 1.024"
near "$(col host 1 dense E_move_uJ)" 7.68;    CHECK $? "host E_move $(col host 1 dense E_move_uJ), expected 7.68"
near "$(col host 1 dense E_total_uJ)" 8.804;  CHECK $? "host E_total $(col host 1 dense E_total_uJ), expected 8.804"
# ndp_cm/4: core 2000*50; array 512000*2; move 512000*1 + 1000 hops*512*0.5
near "$(col ndp_cm 4 dense E_core_uJ)" 0.1;   CHECK $? "ndp E_core $(col ndp_cm 4 dense E_core_uJ), expected 0.1"
near "$(col ndp_cm 4 dense E_move_uJ)" 0.768; CHECK $? "ndp E_move $(col ndp_cm 4 dense E_move_uJ), expected 0.768"
near "$(col ndp_aa 4 dense E_move_uJ)" 0.512; CHECK $? "ndp_aa E_move $(col ndp_aa 4 dense E_move_uJ), expected 0.512"
E_OFFCHIP_BIT=30 bash "$MET" "$M" "$TMP" > /dev/null 2>&1
near "$(col host 1 dense E_move_uJ)" 15.36;   CHECK $? "E_OFFCHIP_BIT from the environment not applied"

echo "T7 remote fraction and penalty passed through; host has none"
CHECK $([ "$(col ndp_cm 4 dense remote_frac)" = 0.96 ]; echo $?) "remote_frac $(col ndp_cm 4 dense remote_frac)"
CHECK $([ "$(col ndp_cm 4 dense remote_penalty_ns)" = 18.5 ]; echo $?) "penalty $(col ndp_cm 4 dense remote_penalty_ns)"
CHECK $([ -z "$(col host 4 dense remote_frac)" ]; echo $?) "host remote_frac should be empty"

echo "T8 a run without results is reported"
rm -f "$TMP/$(st ndp_aa 4 dense).zsim.out"
out=$(bash "$MET" "$M" "$TMP" 2>&1); rc=$?
CHECK $([ "$rc" = 1 ] && echo "$out" | grep -q "1 without results"; echo $?) "missing run not reported (rc $rc)"
CHECK $([ -z "$(col ndp_aa 4 dense speedup)" ]; echo $?) "missing run should have no speedup"


echo "T9 counts above 2^31 are not cut off (real runs move billions of words)"
ram_stats "$(st host_pref 4 sparse1)" 200000000 100000000      # 3e8 requests -> 4.8e9 words
out=$(bash "$MET" "$M" "$TMP" 2>&1)
CHECK $([ "$(col host_pref 4 sparse1 words_moved)" = 4800000000 ]; echo $?) "words $(col host_pref 4 sparse1 words_moved), expected 4800000000"
CHECK $([ "$(col host_pref 4 sparse1 dram_reqs)" = 300000000 ]; echo $?) "dram_reqs $(col host_pref 4 sparse1 dram_reqs), expected 300000000"
CHECK $(echo "$out" | grep "^host_pref .* 4 tiny_K8_sparse1 " | grep -q " 4800000000 "; echo $?) "printed table cuts off words_moved"
echo
echo "$PASS checks passed, $FAIL failed"
if [ "$FAIL" = 0 ]; then echo "STEP 8 METRICS TESTS PASSED"; exit 0; else echo "STEP 8 METRICS TESTS FAILED"; exit 1; fi
```

### Step 8 unit tests (29 checks)

| Test | What it checks |
|---|---|
| T1 | one row per manifest run |
| T2 | cycles = largest core of the **last** dump (an earlier dump and `cCycles` are ignored); instrs summed (not `approxInstrs`); 2,400,000 cycles = 1 ms |
| T3 | speedup against the 1-core `host` run of the same model, K and variant |
| T4 | words moved: host = all DRAM requests × 16; NDP = remote requests × 16 |
| T5 | hops from the delay cycles and the read/write mix |
| T6 | every energy term against a hand calculation; a parameter from the environment is used |
| T7 | remote fraction and penalty copied; empty for host |
| T8 | a run without results is reported (exit code 1) and gets no speedup |
| T9 | counts above 2³¹ (4.8·10⁹ words) are printed in full, in the CSV and the table |

**Checked in the cloud session:** 26/26. Planted bugs, each caught: first dump used (9 failures),
cycles summed over cores (3), NDP words counted from all requests (2), speedup against `host_pref`
(4), hops without the read/write mix (2), `approxInstrs` counted (4).

### Run (inside the container; safe while the sweep runs)

```bash
cd /DAMOV/simulator && bash tests/alignagg/test_step8_metrics.sh
```

On the real calibration results (checks the parser against real ZSim and Ramulator files):

```bash
bash scripts/alignagg_metrics.sh config_files/cal/manifest.csv && head -3 config_files/cal/results.csv
```

Pass conditions: `STEP 8 METRICS TESTS PASSED`; for `cal`: `16 runs, 0 without results`, cycles of
the 1-core runs equal to those from 7a (host 59157307, ndp_aa 146738834), host 1-core speedup 1.00,
host rows with an empty remote fraction.

### 8b. Fix found on the partial `main` results: large counts cut off at 2³¹ − 1

On the partial results (2026-12-13), `words_moved` showed `2147483647` for every large run. The
container's `mawk` prints `%d` values above 2³¹ − 1 as 2147483647. Energy was not affected (it is
computed in floating point); only the printed `dram_reqs` and `words_moved` were. Fix: print them
with `%.0f`.

**Edit `simulator/scripts/alignagg_metrics.sh`** (2 lines).

Find:

```awk
        printf "%s,%s,%s,%s,%s,%s,%s,%s,%s,%d,%d,%s,%s,%.0f,%.3f,%.3f,%.3f,%.3f\n",
```

Replace with:

```awk
        printf "%s,%s,%s,%s,%s,%s,%s,%s,%s,%.0f,%.0f,%s,%s,%.0f,%.3f,%.3f,%.3f,%.3f\n",
```

Find:

```awk
        printf "%-9s %5s %-24s %12s %10s %8s %12d %7s %10.1f\n", design[i], cores[i],
```

Replace with:

```awk
        printf "%-9s %5s %-24s %12s %10s %8s %12.0f %7s %10.1f\n", design[i], cores[i],
```

**Edit `simulator/tests/alignagg/test_step8_metrics.sh`**: new test T9 (full file above). The
awk here does not clamp, so T9 can only show the bug on your container; it passes here with and
without the fix.

#### Run (inside the container; safe while the sweep runs)

```bash
cd /DAMOV/simulator && bash tests/alignagg/test_step8_metrics.sh | tail -n 3
```

Expect `29 checks passed, 0 failed`.


---

## Step 9: Kernel v2 for ALIGNAGG (`fedavg_v2`)

**Why.** The partial `main` results (ResNet-50, K = 128) showed ALIGNAGG fold-on-arrival slower than
client-major at 4/16/64 cores (16 cores: 2.84G vs 2.05G cycles) although its remote fraction is ≈ 0.
Diagnosis (your run, 16 cores, fold): instructions +7.7%, cores balanced (max/mean 1.004), but
**row conflicts 400M vs 186M** and **queueing 16.2 vs 9.0 ns**. Two weaknesses of the v1 ALIGNAGG
kernels (not of the simulator):

1. **Vault order with fewer cores than vaults.** A slot that owns several vaults (T < 32) finished
   one vault before starting the next. At 16 cores only 16 of 32 vaults worked at a time, at 4
   cores only 4. v2 lets a slot alternate between its vaults block by block (dense and fold) or
   every 32 pairs (sparse).
2. **Fold placement.** The accumulator `w` was a separate array, so in a vault each fold step
   alternated between the `w` region and the ring region (row conflicts). v2 stores the
   accumulator block of index b as slot S of S + 1 in the ALIGNAGG placement, right after the ring
   slots of b. After the ROI it is copied to `w` for the checksum (not measured).

Client-major is unchanged; T ≥ 32 dense and sparse do the same work in the same order as v1
(each slot owns one vault). Results are bit-identical to v1 (tested). v2 is the same `fedavg.c`
built with `-DFEDAVG_V2` into a separate binary `fedavg_v2`: **the running sweep's `fedavg`
binary is not rebuilt or changed**, and a v1 build of the new source preprocesses to the old code
except for helpers that reduce to it (`fold_slots` = S, `fold_acc` = `w + b·64`, `fold_place` =
`fedavg_place`, `fold_result` = nothing).

**Do not run `make`, `make fedavg` or `make test` in `workloads/fedavg` while the sweep runs**
(they rebuild `fedavg`). `make test9` builds only `fedavg_v1check`, `fedavg_v2` and `test_step9`.

### Updated file: `workloads/fedavg/fedavg.c` (full)

```c
/*
 * fedavg.c: FedAvg aggregation kernel for DAMOV-SIM (ALIGNAGG study).
 *   w[i] = sum_k alpha_k * u_k[i]
 * usage: ./fedavg THREADS LAYOUT D K [AFFINITY] [VARIANT] [PARAM]
 *   LAYOUT   0 = client-major (baseline), 1 = ALIGNAGG (index-aligned)
 *   AFFINITY 0 = unit chosen by OpenMP thread id (default, use natively)
 *            1 = unit chosen by the core the thread runs on (use under ZSim)
 *   VARIANT  0 = dense (default), 1 = fold-on-arrival, 2 = sparse top-k
 *   PARAM    fold: number of client slots S (default 2)
 *            sparse: density in percent, e.g. 1 or 10 (default 1)
 *
 * Build with -DFEDAVG_NO_MAIN to include this file in the unit tests.
 * Build with -DFEDAVG_V2 for kernel v2 (binary fedavg_v2; changes ALIGNAGG only):
 *   - a slot that owns several vaults (T < 32) interleaves them block by block
 *     instead of finishing one vault before the next (all vaults stay busy);
 *   - fold: the accumulator block sits next to the ring slots of the same index
 *     (slot S of S + 1 in the ALIGNAGG placement), so a fold step stays in one
 *     region of the vault instead of alternating between two.
 * Results are bit-identical to v1.
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <omp.h>
#include "zsim_hooks.h"

#define P           32                        /* HMC vaults = NDP units      */
#define BLOCK_BYTES 256                       /* vault interleave (maxblock) */
#define BLOCK_W     (BLOCK_BYTES / sizeof(float))   /* 64 floats per block  */
#define ALIGN_BYTES (P * BLOCK_BYTES)         /* 8 KB: one block per vault   */

enum { LAYOUT_CLIENT_MAJOR = 0, LAYOUT_ALIGNAGG = 1 };
enum { AFFINITY_THREAD_ID = 0, AFFINITY_CORE_ID = 1 };
enum { VARIANT_DENSE = 0, VARIANT_FOLD = 1, VARIANT_SPARSE = 2 };

/* Test hook: called once per aggregated block with (slot, block).
 * Empty in the real benchmark, so it adds no instructions to the ROI. */
#ifndef FEDAVG_ON_BLOCK
#define FEDAVG_ON_BLOCK(s, b) ((void)0)
#endif

/* Core the calling thread runs on. Under ZSim the getcpu system call returns the
 * simulated core id (simulator/src/virt/cpu.cpp). The raw system call is used
 * because newer glibc answers sched_getcpu() from rseq without a system call,
 * which ZSim would not intercept. The tests override FEDAVG_GET_CORE. */
static inline int fedavg_getcpu(void) {
    unsigned cpu = 0;
    if (syscall(SYS_getcpu, &cpu, NULL, NULL) != 0) return -1;
    return (int)cpu;
}
#ifndef FEDAVG_GET_CORE
#define FEDAVG_GET_CORE(t) fedavg_getcpu()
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

/* The measured kernel. T > P requires T to be a multiple of P.
 * ALIGNAGG gives each thread a slot s in 0..T-1: its OpenMP thread id, or (with
 * AFFINITY_CORE_ID) the core it runs on. Slot s works on unit(s) s, s+T, ...
 * (T < P) or on unit s % P (T >= P). slot_begin[t] and core_end[t] (may be NULL)
 * record the slot at the start and the core at the end, for affinity_ok(). */
static void fedavg_aggregate_ex(float *w, const float *U, const float *alpha,
                                size_t K, size_t nblk, size_t dp, int T, int layout,
                                int affinity, int *slot_begin, int *core_end) {
    size_t rows = nblk / P;
    if (layout == LAYOUT_CLIENT_MAJOR) {
        /* Baseline: contiguous slice of blocks per thread; operands in every vault. */
        #pragma omp parallel for schedule(static) num_threads(T)
        for (size_t b = 0; b < nblk; b++) {
            FEDAVG_ON_BLOCK(omp_get_thread_num(), b);
            agg_block(w + b * BLOCK_W, U, alpha, b, K, dp, layout);
        }
    } else {
        #pragma omp parallel num_threads(T)
        {
            int t = omp_get_thread_num();
            int s = (affinity == AFFINITY_CORE_ID) ? FEDAVG_GET_CORE(t) : t;
            if (slot_begin) slot_begin[t] = s;
            if (s < 0 || s >= T) s = t;        /* invalid core: reported after the ROI */
            size_t share = (T > P) ? (size_t)(T / P) : 1;  /* slots per unit   */
            size_t sub   = (T > P) ? (size_t)(s / P) : 0;  /* this slot's rows */
            size_t step  = (T < P) ? (size_t)T : P;
#ifdef FEDAVG_V2
            /* v2: rows outer, the slot's vaults inner (all of them busy when T < P). */
            for (size_t r = sub; r < rows; r += share)
                for (size_t p = s % P; p < P; p += step) {
#else
            for (size_t p = s % P; p < P; p += step)
                for (size_t r = sub; r < rows; r += share) {
#endif
                    size_t b = r * P + p;
                    FEDAVG_ON_BLOCK(s, b);
                    agg_block(w + b * BLOCK_W, U, alpha, b, K, dp, layout);
                }
            if (core_end) core_end[t] = (affinity == AFFINITY_CORE_ID) ? FEDAVG_GET_CORE(t) : t;
        }
    }
}

/* Step 1 interface: slots by OpenMP thread id. */
static inline void fedavg_aggregate(float *w, const float *U, const float *alpha,
                                    size_t K, size_t nblk, size_t dp, int T, int layout) {
    fedavg_aggregate_ex(w, U, alpha, K, nblk, dp, T, layout, AFFINITY_THREAD_ID, NULL, NULL);
}

/* 1 if the slots are a permutation of 0..T-1 and no thread changed core.
 * *migrated (may be NULL) receives the number of threads that changed core. */
static inline int affinity_ok(const int *slot_begin, const int *core_end, int T, int *migrated) {
    char *seen = calloc((size_t)T, 1);
    int ok = 1, moved = 0;
    for (int t = 0; t < T; t++) {
        int s = slot_begin[t];
        if (s < 0 || s >= T || seen[s]++) ok = 0;
        if (core_end[t] != s) moved++;
    }
    free(seen);
    if (migrated) *migrated = moved;
    return ok && moved == 0;
}

/* ======================================================================
 * Step 4: extensions (fold-on-arrival, sparse top-k)
 * ====================================================================== */

/* Blocks (or sparse buckets) owned by ALIGNAGG slot s, as in fedavg_aggregate_ex:
 * units p = p0, p0+pstep, ... < P; rows r = r0, r0+rstep, ... */
typedef struct { size_t p0, pstep, r0, rstep; } slot_range;
static inline slot_range slot_blocks(int s, int T) {
    slot_range sr;
    sr.p0    = (size_t)(s % P);
    sr.pstep = (T < P) ? (size_t)T : P;
    sr.r0    = (T > P) ? (size_t)(s / P) : 0;
    sr.rstep = (T > P) ? (size_t)(T / P) : 1;
    return sr;
}

/* Slot of OpenMP thread t inside an ALIGNAGG parallel region (records it). */
static inline int alignagg_slot(int t, int T, int affinity, int *slot_begin) {
    int s = (affinity == AFFINITY_CORE_ID) ? FEDAVG_GET_CORE(t) : t;
    if (slot_begin) slot_begin[t] = s;
    return (s < 0 || s >= T) ? t : s;    /* invalid core: reported after the ROI */
}
static inline void alignagg_slot_end(int t, int affinity, int *core_end) {
    if (core_end) core_end[t] = (affinity == AFFINITY_CORE_ID) ? FEDAVG_GET_CORE(t) : t;
}

/* Client k's block b, written block-wise: same values as gen(k, b*BLOCK_W + j)
 * with one modulo per block. Models the NIC writing an arriving segment. */
static inline void gen_block(float *dst, size_t k, size_t b) {
    size_t base = (k * 31 + b * BLOCK_W * 7) % 1000;
    for (size_t j = 0; j < BLOCK_W; j++) {
        size_t v = base + 7 * j;              /* < 1000 + 441, so one subtraction */
        if (v >= 1000) v -= 1000;
        dst[j] = (float)v * 1e-3f;
    }
}

/* ---------------- Fold-on-arrival (Section II.C) ----------------
 * Only S client slots exist (a ring); client k arrives in slot k % S. For each
 * client in order, every block is folded into the accumulator w (w += alpha_k * u_k),
 * then the slot is refilled with client k + S (the next arrival). w must be zero.
 * Before the ROI the ring holds clients 0..S-1 (fedavg_place with K = S).
 * The refill writes are inside the measured region: they stand for the NIC's
 * writes of arriving data, which batch aggregation does before the ROI. */
/* Ring slots per index and the accumulator block of index b. v1: S slots, w separate.
 * v2 ALIGNAGG: S + 1 slots, slot S is the accumulator (next to the slots of index b). */
static inline size_t fold_slots(size_t S, int layout) {
#ifdef FEDAVG_V2
    if (layout == LAYOUT_ALIGNAGG) return S + 1;
#endif
    (void)layout;
    return S;
}
static inline float *fold_acc(float *w, float *ring, size_t b, size_t S, int layout) {
#ifdef FEDAVG_V2
    if (layout == LAYOUT_ALIGNAGG) return ring + align_off(b, S, S + 1);
#endif
    (void)ring; (void)S; (void)layout;
    return w + b * BLOCK_W;
}
/* Receive path for fold (not measured): clients 0..S-1 into the ring. */
static inline void fold_place(float *ring, size_t S, size_t nblk, size_t dp, int layout) {
    size_t n = fold_slots(S, layout);
    #pragma omp parallel for schedule(static)
    for (size_t k = 0; k < S; k++)
        for (size_t b = 0; b < nblk; b++) {
            float *dst = ring + block_off(b, k, n, dp, layout);
            for (size_t j = 0; j < BLOCK_W; j++) dst[j] = gen(k, b * BLOCK_W + j);
        }
}
/* After the ROI (not measured): copy the result to w (v2 ALIGNAGG only). */
static inline void fold_result(float *w, float *ring, size_t nblk, size_t S, int layout) {
#ifdef FEDAVG_V2
    if (layout == LAYOUT_ALIGNAGG)
        for (size_t b = 0; b < nblk; b++)
            memcpy(w + b * BLOCK_W, fold_acc(w, ring, b, S, layout), BLOCK_BYTES);
#endif
    (void)w; (void)ring; (void)nblk; (void)S; (void)layout;
}

static inline void fold_block(float *restrict w, float *restrict ring, float a,
                              size_t b, size_t k, size_t K, size_t S, size_t dp, int layout) {
    float *src = ring + block_off(b, k % S, fold_slots(S, layout), dp, layout);
    float *dst = fold_acc(w, ring, b, S, layout);
    for (size_t j = 0; j < BLOCK_W; j++) dst[j] += a * src[j];
    if (k + S < K) gen_block(src, k + S, b);
}

static inline void fedavg_fold_ex(float *w, float *ring, const float *alpha,
                                  size_t K, size_t S, size_t nblk, size_t dp, int T, int layout,
                                  int affinity, int *slot_begin, int *core_end) {
    size_t rows = nblk / P;
    if (layout == LAYOUT_CLIENT_MAJOR) {
        /* Same static split for every client, so a thread always owns the same
         * blocks and no barrier is needed between clients. */
        #pragma omp parallel num_threads(T)
        for (size_t k = 0; k < K; k++) {
            #pragma omp for schedule(static) nowait
            for (size_t b = 0; b < nblk; b++) {
                FEDAVG_ON_BLOCK(omp_get_thread_num(), b);
                fold_block(w, ring, alpha[k], b, k, K, S, dp, layout);
            }
        }
    } else {
        #pragma omp parallel num_threads(T)
        {
            int t = omp_get_thread_num();
            int s = alignagg_slot(t, T, affinity, slot_begin);
            slot_range sr = slot_blocks(s, T);
            for (size_t k = 0; k < K; k++)
#ifdef FEDAVG_V2
                for (size_t r = sr.r0; r < rows; r += sr.rstep)
                    for (size_t p = sr.p0; p < P; p += sr.pstep) {
#else
                for (size_t p = sr.p0; p < P; p += sr.pstep)
                    for (size_t r = sr.r0; r < rows; r += sr.rstep) {
#endif
                        size_t b = r * P + p;
                        FEDAVG_ON_BLOCK(s, b);
                        fold_block(w, ring, alpha[k], b, k, K, S, dp, layout);
                    }
            alignagg_slot_end(t, affinity, core_end);
        }
    }
}

/* ---------------- Sparse top-k (Section II.D) ----------------
 * Client k sends m (index, value) pairs with distinct indices.
 * Client-major: all pairs of client k contiguous, in arrival order.
 * ALIGNAGG: the receive path buckets pairs by owner. Bucket u belongs to slot u:
 * NU = max(T, P) buckets; the pair with index i (block b = i / BLOCK_W) goes to
 * bucket (b % P) + P * ((b / P) % (NU / P)), i.e. the slot that owns block b in
 * the dense kernel. Bucket u is stored in vault u % P ("arena", below). */
typedef struct { uint32_t idx; float val; } pair_t;
#define PAIRS_PER_BLOCK (BLOCK_BYTES / sizeof(pair_t))   /* 32 */

static inline size_t gcd_size(size_t a, size_t b) { while (b) { size_t t = a % b; a = b; b = t; } return a; }

/* Index of pair q of client k: (offset_k + q * step) mod d, step coprime with d,
 * so the m indices are distinct and spread over the whole model. */
typedef struct { size_t d, m, step; } sparse_gen;
static inline sparse_gen make_sparse_gen(size_t d, double density_pct) {
    sparse_gen g;
    g.d = d;
    g.m = (size_t)(density_pct / 100.0 * (double)d + 0.5);
    if (g.m < 1) g.m = 1;
    if (g.m > d) g.m = d;
    g.step = (d / g.m) | 1;
    while (gcd_size(g.step, d) != 1) g.step += 2;
    if (d == 1) g.step = 1;
    return g;
}
static inline size_t sparse_index(const sparse_gen *g, size_t k, size_t q) {
    return ((k * 7919) % g->d + q * (g->step % g->d)) % g->d;
}

/* Bucket of index i for T threads. */
static inline size_t bucket_of(size_t i, int T) {
    size_t b = i / BLOCK_W, nu = (T > P) ? (size_t)T : P;
    return (b % P) + P * ((b / P) % (nu / P));
}

/* Client-major pairs: client k's pair q at cm[k * m + q]. */
static inline void sparse_place_cm(pair_t *cm, const sparse_gen *g, size_t K) {
    #pragma omp parallel for schedule(static)
    for (size_t k = 0; k < K; k++)
        for (size_t q = 0; q < g->m; q++) {
            size_t i = sparse_index(g, k, q);
            cm[k * g->m + q].idx = (uint32_t)i;
            cm[k * g->m + q].val = gen(k, i);
        }
}

/* ALIGNAGG arena: bucket u's logical pair q is in vault-local block
 * vstart[u] + q / 32 of vault u % P, at byte ((vstart[u] + q/32) * P + u % P) * 256. */
typedef struct {
    size_t nu, K;
    size_t *cnt;      /* cnt[u * K + k]: pairs of client k in bucket u        */
    size_t *start;    /* start[u * K + k]: first logical pair of (u, k)       */
    size_t *vstart;   /* vstart[u]: first vault-local block of bucket u       */
    size_t blocks_per_vault;   /* arena rows                                 */
    pair_t *arena;
} sparse_buckets;

static inline pair_t *bucket_pair(const sparse_buckets *sb, size_t u, size_t q) {
    size_t blk = sb->vstart[u] + q / PAIRS_PER_BLOCK;
    char *base = (char *)sb->arena + (blk * P + u % P) * BLOCK_BYTES;
    return (pair_t *)base + q % PAIRS_PER_BLOCK;
}

/* Receive path (not measured): bucket every client's pairs by owner. */
static inline void sparse_place_alignagg(sparse_buckets *sb, const sparse_gen *g, size_t K, int T) {
    size_t nu = (T > P) ? (size_t)T : P;
    sb->nu = nu; sb->K = K;
    sb->cnt = calloc(nu * K, sizeof(size_t));
    sb->start = calloc(nu * K, sizeof(size_t));
    sb->vstart = calloc(nu, sizeof(size_t));
    for (size_t k = 0; k < K; k++)                       /* pass 1: count */
        for (size_t q = 0; q < g->m; q++)
            sb->cnt[bucket_of(sparse_index(g, k, q), T) * K + k]++;
    size_t *vfill = calloc(P, sizeof(size_t));           /* blocks used per vault */
    for (size_t u = 0; u < nu; u++) {
        size_t tot = 0;
        for (size_t k = 0; k < K; k++) { sb->start[u * K + k] = tot; tot += sb->cnt[u * K + k]; }
        sb->vstart[u] = vfill[u % P];
        vfill[u % P] += (tot + PAIRS_PER_BLOCK - 1) / PAIRS_PER_BLOCK;
    }
    sb->blocks_per_vault = 1;
    for (size_t p = 0; p < P; p++) if (vfill[p] > sb->blocks_per_vault) sb->blocks_per_vault = vfill[p];
    free(vfill);
    sb->arena = xalloc(sb->blocks_per_vault * P * BLOCK_BYTES);
    size_t *fill = calloc(nu * K, sizeof(size_t));       /* pass 2: fill */
    for (size_t k = 0; k < K; k++)
        for (size_t q = 0; q < g->m; q++) {
            size_t i = sparse_index(g, k, q), u = bucket_of(i, T);
            pair_t *pr = bucket_pair(sb, u, sb->start[u * K + k] + fill[u * K + k]++);
            pr->idx = (uint32_t)i;
            pr->val = gen(k, i);
        }
    free(fill);
}

static inline void sparse_free(sparse_buckets *sb) {
    free(sb->cnt); free(sb->start); free(sb->vstart); free(sb->arena);
}

/* Test hook: called once per applied pair with (slot, index). */
#ifndef FEDAVG_ON_PAIR
#define FEDAVG_ON_PAIR(s, i) ((void)0)
#endif

/* The measured sparse kernel: w[idx] += alpha_k * val for every pair, clients in
 * order for every index (so both layouts give bit-identical results). */
static inline void fedavg_sparse_ex(float *w, const pair_t *cm, const sparse_buckets *sb,
                                    const float *alpha, size_t K, size_t m, int T, int layout,
                                    int affinity, int *slot_begin, int *core_end) {
    if (layout == LAYOUT_CLIENT_MAJOR) {
        /* Natural layout: split each client's list; the barrier at the end of each
         * omp for keeps two clients from updating the same index concurrently. */
        #pragma omp parallel num_threads(T)
        for (size_t k = 0; k < K; k++) {
            #pragma omp for schedule(static)
            for (size_t q = 0; q < m; q++) {
                const pair_t *pr = &cm[k * m + q];
                FEDAVG_ON_PAIR(omp_get_thread_num(), pr->idx);
                w[pr->idx] += alpha[k] * pr->val;
            }
        }
    } else {
        /* Each slot scatter-adds its own buckets into its own part of w: no barrier. */
        #pragma omp parallel num_threads(T)
        {
            int t = omp_get_thread_num();
            int s = alignagg_slot(t, T, affinity, slot_begin);
            size_t nu = sb->nu, step = (T < P) ? (size_t)T : nu;
#ifdef FEDAVG_V2
            /* v2: per client, the slot's buckets (one per vault it owns) take turns,
             * PAIRS_PER_BLOCK pairs (one 256 B block) at a time, so all its vaults stay
             * busy. Per index the clients are still applied in order: bit-identical. */
            for (size_t k = 0; k < K; k++) {
                const float a = alpha[k];
                size_t most = 0;
                for (size_t u = (size_t)s; u < nu; u += step)
                    if (sb->cnt[u * K + k] > most) most = sb->cnt[u * K + k];
                for (size_t c = 0; c < most; c += PAIRS_PER_BLOCK)
                    for (size_t u = (size_t)s; u < nu; u += step) {
                        size_t q0 = sb->start[u * K + k], n = sb->cnt[u * K + k];
                        if (c >= n) continue;
                        size_t e = (c + PAIRS_PER_BLOCK < n) ? c + PAIRS_PER_BLOCK : n;
                        for (size_t q = q0 + c; q < q0 + e; q++) {
                            const pair_t *pr = bucket_pair(sb, u, q);
                            FEDAVG_ON_PAIR(s, pr->idx);
                            w[pr->idx] += a * pr->val;
                        }
                    }
            }
#else
            for (size_t u = (size_t)s; u < nu; u += step)
                for (size_t k = 0; k < K; k++) {
                    size_t q0 = sb->start[u * K + k], n = sb->cnt[u * K + k];
                    const float a = alpha[k];
                    for (size_t q = q0; q < q0 + n; q++) {
                        const pair_t *pr = bucket_pair(sb, u, q);
                        FEDAVG_ON_PAIR(s, pr->idx);
                        w[pr->idx] += a * pr->val;
                    }
                }
#endif
            alignagg_slot_end(t, affinity, core_end);
        }
    }
}

#ifndef FEDAVG_NO_MAIN
int main(int argc, char **argv) {
    if (argc < 5) {
        fprintf(stderr, "usage: %s THREADS LAYOUT(0=client-major,1=alignagg) D K "
                        "[AFFINITY(0=thread id,1=core id)] "
                        "[VARIANT(0=dense,1=fold,2=sparse)] [PARAM]\n"
                        "  PARAM: fold = client slots S (default 2); "
                        "sparse = density in percent (default 1)\n", argv[0]);
        return 1;
    }
    int    T        = atoi(argv[1]);
    int    layout   = atoi(argv[2]);
    size_t d        = strtoull(argv[3], NULL, 10);
    size_t K        = strtoull(argv[4], NULL, 10);
    int    affinity = (argc > 5) ? atoi(argv[5]) : AFFINITY_THREAD_ID;
    int    variant  = (argc > 6) ? atoi(argv[6]) : VARIANT_DENSE;
    double param    = (argc > 7) ? atof(argv[7]) : (variant == VARIANT_FOLD ? 2 : 1);

    if (T < 1 || (T > P && T % P != 0)) {
        fprintf(stderr, "THREADS must be 1..%d or a multiple of %d\n", P, P);
        return 1;
    }
    if (variant < VARIANT_DENSE || variant > VARIANT_SPARSE) {
        fprintf(stderr, "VARIANT must be 0, 1 or 2\n");
        return 1;
    }

    size_t nblk = padded_blocks(d);
    size_t dp   = nblk * BLOCK_W;
    omp_set_num_threads(T);
    static const char *vname[] = {"dense", "fold", "sparse"};
    printf("fedavg: layout=%s variant=%s T=%d d=%zu (padded %zu) K=%zu affinity=%s\n",
           layout == LAYOUT_ALIGNAGG ? "alignagg" : "client-major", vname[variant],
           T, d, dp, K, affinity == AFFINITY_CORE_ID ? "core-id" : "thread-id");

    float *alpha = malloc(K * sizeof(float));
    make_alpha(alpha, K);
    float *w = xalloc(dp * sizeof(float));
    int *slot_begin = calloc((size_t)T, sizeof(int));
    int *core_end   = calloc((size_t)T, sizeof(int));
    float *U = NULL;
    pair_t *cm = NULL;
    sparse_buckets sb;
    memset(&sb, 0, sizeof sb);
    sparse_gen g;
    memset(&g, 0, sizeof g);
    size_t S = 0, footprint = dp * sizeof(float);       /* accumulator / result */

    /* Receive path (not measured). */
    if (variant == VARIANT_DENSE) {
        U = xalloc(K * dp * sizeof(float));
        fedavg_place(U, K, nblk, dp, layout);
        footprint += K * dp * sizeof(float);
    } else if (variant == VARIANT_FOLD) {
        S = (size_t)param;
        if (S < 1) S = 1;
        if (S > K) S = K;
        U = xalloc(fold_slots(S, layout) * dp * sizeof(float));
        fold_place(U, S, nblk, dp, layout);              /* clients 0..S-1 */
        footprint += S * dp * sizeof(float);
        printf("fold: S=%zu client slots\n", S);
    } else {
        g = make_sparse_gen(d, param);
        if (layout == LAYOUT_CLIENT_MAJOR) {
            cm = xalloc(K * g.m * sizeof(pair_t));
            sparse_place_cm(cm, &g, K);
            footprint += K * g.m * sizeof(pair_t);
        } else {
            sparse_place_alignagg(&sb, &g, K, T);
            footprint += sb.blocks_per_vault * P * BLOCK_BYTES;
        }
        printf("sparse: density=%.3f%% m=%zu pairs per client\n", param, g.m);
    }
    printf("footprint: %zu bytes (%.1f MB)\n", footprint, footprint / 1e6);

    double t0 = omp_get_wtime();
    zsim_roi_begin();
    if (variant == VARIANT_DENSE)
        fedavg_aggregate_ex(w, U, alpha, K, nblk, dp, T, layout, affinity, slot_begin, core_end);
    else if (variant == VARIANT_FOLD)
        fedavg_fold_ex(w, U, alpha, K, S, nblk, dp, T, layout, affinity, slot_begin, core_end);
    else
        fedavg_sparse_ex(w, cm, &sb, alpha, K, g.m, T, layout, affinity, slot_begin, core_end);
    zsim_roi_end();
    double t1 = omp_get_wtime();

    /* Affinity report (not measured). Only ALIGNAGG depends on it. */
    if (layout == LAYOUT_ALIGNAGG) {
        int migrated = 0;
        int ok = affinity_ok(slot_begin, core_end, T, &migrated);
        printf("slot map (thread:slot):");
        for (int t = 0; t < T; t++) printf(" %d:%d", t, slot_begin[t]);
        printf("\naffinity: %s (migrated=%d)\n", ok ? "OK" : "BROKEN", migrated);
    }

    /* Checksum (not measured): must be identical for both layouts. */
    if (variant == VARIANT_FOLD) fold_result(w, U, nblk, S, layout);
    double sum = 0;
    for (size_t i = 0; i < d; i++) sum += w[i];
    printf("checksum=%.6f time=%.3f ms\n", sum, (t1 - t0) * 1e3);

    free(U); free(cm); sparse_free(&sb);
    free(w); free(alpha); free(slot_begin); free(core_end);
    return 0;
}
#endif
```

### Updated file: `workloads/fedavg/Makefile` (full)

```make
CC      ?= gcc
HOOKS   := ../../simulator/misc/hooks
# Plain x86-64 (SSE2): the Pin version used by ZSim may not decode AVX/AVX-512.
CFLAGS  := -O3 -fopenmp -march=x86-64 -Wall -I$(HOOKS)
TESTS   := test_step1 test_step2 test_step4

fedavg: fedavg.c
	$(CC) $(CFLAGS) -o $@ $<

# Kernel v2 (Step 9): same source, -DFEDAVG_V2. Changes ALIGNAGG only.
# v1 built under another name, so test9 never rebuilds the fedavg binary a sweep is using.
fedavg_v1check: fedavg.c
	$(CC) $(CFLAGS) -o $@ $<

fedavg_v2: fedavg.c
	$(CC) $(CFLAGS) -DFEDAVG_V2 -o $@ $<

test_step9: test_step9.c fedavg.c
	$(CC) $(CFLAGS) -DFEDAVG_V2 -o $@ $< -lm

# v2 unit tests, then v2 against v1 on every variant (checksums must be equal).
test9: fedavg_v1check fedavg_v2 test_step9
	./test_step9
	@for args in "4 1 1000000 8 0 0" "16 1 1000000 8 0 0" "64 1 1000000 8 0 0" \
	            "4 1 1000000 8 0 1 2" "16 1 1000000 8 0 1 3" "64 1 1000000 8 0 1 2" \
	            "4 1 1000000 8 0 2 1" "16 1 1000000 8 0 2 10" "64 1 1000000 8 0 2 10"; do \
	   A=$$(./fedavg_v1check $$args | grep -o 'checksum=[0-9.]*'); B=$$(./fedavg_v2 $$args | grep -o 'checksum=[0-9.]*'); \
	   [ -n "$$A" ] && [ "$$A" = "$$B" ] || { echo "V2 END-TO-END: '$$args' v1 $$A v2 $$B"; exit 1; }; done; \
	 echo "V2 END-TO-END: v2 checksums equal v1 (dense, fold, sparse; 4/16/64 threads)"

test_%: test_%.c fedavg.c
	$(CC) $(CFLAGS) -o $@ $< -lm

test: fedavg $(TESTS)
	@for t in $(TESTS); do ./$$t || exit 1; echo; done
	./fedavg 4 0 1000000 8 | grep checksum > out_cm.txt
	./fedavg 4 1 1000000 8 | grep checksum > out_aa.txt
	@if [ "$$(cut -d' ' -f1 out_cm.txt)" = "$$(cut -d' ' -f1 out_aa.txt)" ]; \
	  then echo "END-TO-END: checksums match"; \
	  else echo "END-TO-END: checksums DIFFER"; exit 1; fi
	@./fedavg 4 1 1000000 8 0 | grep -q "affinity: OK" \
	  && echo "END-TO-END: thread-id affinity OK" \
	  || { echo "END-TO-END: thread-id affinity BROKEN"; exit 1; }
	@D=$$(./fedavg 4 0 1000000 8 0 0 | grep -o 'checksum=[0-9.]*'); \
	 for L in 0 1; do F=$$(./fedavg 4 $$L 1000000 8 0 1 2 | grep -o 'checksum=[0-9.]*'); \
	   [ "$$F" = "$$D" ] || { echo "END-TO-END: fold layout $$L $$F differs from dense $$D"; exit 1; }; done; \
	 echo "END-TO-END: fold checksums equal dense"
	@for E in 1 10; do \
	   A=$$(./fedavg 4 0 1000000 8 0 2 $$E | grep -o 'checksum=[0-9.]*'); \
	   B=$$(./fedavg 4 1 1000000 8 0 2 $$E | grep -o 'checksum=[0-9.]*'); \
	   [ -n "$$A" ] && [ "$$A" = "$$B" ] || { echo "END-TO-END: sparse $$E% layouts differ ($$A / $$B)"; exit 1; }; done; \
	 echo "END-TO-END: sparse checksums match (1% and 10%)"

clean:
	rm -f fedavg fedavg_v2 fedavg_v1check test_step9 $(TESTS) out_cm.txt out_aa.txt

.PHONY: test test9 clean
```

### New file: `workloads/fedavg/test_step9.c`

```c
/*
 * test_step9.c: unit tests for kernel v2 (fedavg_v2, built with -DFEDAVG_V2).
 *   - results bit-identical to the client-major (v1) result: dense, fold, sparse
 *   - every block / pair handled by its owning slot, exactly as often as needed
 *   - a slot that owns several vaults (T < 32) interleaves them: its first n
 *     blocks are in n different vaults (v1 finished one vault first)
 *   - fold: the accumulator block of index b is in vault b % 32, right after the
 *     ring slots of b (same region of the vault)
 * Build and run: make test9
 */
#include <math.h>

#define MAX_T 128
static int g_core[MAX_T];
static int fake_core(int t) { return g_core[t]; }
#define FEDAVG_GET_CORE(t) fake_core(t)

/* Per block / index: owner slot and count. Per slot: the first SEQ_N blocks it handled. */
#define SEQ_N 64
static int *g_owner;
static int *g_count;
static int g_owner_bad;
static long g_seq[MAX_T][SEQ_N];
static int g_seqn[MAX_T];
#define FEDAVG_ON_BLOCK(s, b) do {                                   \
        if (g_count[(b)] > 0 && g_owner[(b)] != (s)) g_owner_bad = 1; \
        g_owner[(b)] = (s);                                          \
        _Pragma("omp atomic") g_count[(b)]++;                        \
        if (g_seqn[(s)] < SEQ_N) g_seq[(s)][g_seqn[(s)]++] = (long)(b); \
    } while (0)
#define FEDAVG_ON_PAIR(s, i) FEDAVG_ON_BLOCK((s), (i))

#ifndef FEDAVG_V2
#error "build test_step9 with -DFEDAVG_V2 (make test9)"
#endif
#define FEDAVG_NO_MAIN
#include "fedavg.c"

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...) do {                                        \
        if (cond) { g_pass++; }                                      \
        else { g_fail++; printf("  FAIL %s:%d: ", __FILE__, __LINE__); \
               printf(__VA_ARGS__); printf("\n"); }                  \
    } while (0)

static unsigned g_seed = 909;
static unsigned rnd(void) { g_seed = g_seed * 1103515245u + 12345u; return g_seed >> 8; }
static void set_cores(int T, int shuffle) {
    for (int t = 0; t < T; t++) g_core[t] = t;
    if (shuffle)
        for (int t = T - 1; t > 0; t--) {
            int j = (int)(rnd() % (unsigned)(t + 1));
            int x = g_core[t]; g_core[t] = g_core[j]; g_core[j] = x;
        }
}
static void hooks_reset(size_t n) {
    free(g_owner); free(g_count);
    g_owner = calloc(n, sizeof(int));
    g_count = calloc(n, sizeof(int));
    g_owner_bad = 0;
    memset(g_seqn, 0, sizeof g_seqn);
}
static int owner_of_block(size_t b, int T) {
    if (T >= P) return (int)((b % P) + P * ((b / P) % (size_t)(T / P)));
    return (int)((b % P) % (size_t)T);
}
/* Vaults a slot owns (T < P: ceil-ish count of p = s, s+T, ... < P; else 1). */
static int vaults_of_slot(int s, int T) {
    if (T >= P) return 1;
    int n = 0;
    for (int p = s; p < P; p += T) n++;
    return n;
}
/* The first n blocks of slot s (n = vaults it owns, at most SEQ_N) are in n different vaults. */
static int interleaved(int s, int T, int n_have) {
    int n = vaults_of_slot(s, T);
    if (n > SEQ_N) n = SEQ_N;
    if (n_have < n) return 0;
    int seen[P] = {0};
    for (int i = 0; i < n; i++) {
        int v = (int)(g_seq[s][i] % P);
        if (seen[v]++) return 0;
    }
    return 1;
}
static void dense_reference(float *w, size_t d, size_t K, int T) {
    size_t nblk = padded_blocks(d), dp = nblk * BLOCK_W;
    float *alpha = malloc(K * sizeof(float));
    make_alpha(alpha, K);
    float *U = xalloc(K * dp * sizeof(float));
    fedavg_place(U, K, nblk, dp, LAYOUT_CLIENT_MAJOR);
    hooks_reset(nblk);
    fedavg_aggregate(w, U, alpha, K, nblk, dp, T, LAYOUT_CLIENT_MAJOR);
    free(U); free(alpha);
}

/* T1 dense v2: identical result, owner, once per block, interleaved vaults. */
static void check_dense(size_t d, size_t K, int T, int shuffle) {
    size_t nblk = padded_blocks(d), dp = nblk * BLOCK_W;
    float *ref = xalloc(dp * sizeof(float));
    dense_reference(ref, d, K, T);
    float *alpha = malloc(K * sizeof(float));
    make_alpha(alpha, K);
    float *U = xalloc(K * dp * sizeof(float));
    float *w = xalloc(dp * sizeof(float));
    int slot_begin[MAX_T], core_end[MAX_T];
    fedavg_place(U, K, nblk, dp, LAYOUT_ALIGNAGG);
    hooks_reset(nblk);
    set_cores(T, shuffle);
    fedavg_aggregate_ex(w, U, alpha, K, nblk, dp, T, LAYOUT_ALIGNAGG,
                        shuffle ? AFFINITY_CORE_ID : AFFINITY_THREAD_ID, slot_begin, core_end);
    size_t wrong = 0, wrong_owner = 0;
    for (size_t b = 0; b < nblk; b++) {
        if (g_count[b] != 1) wrong++;
        if (g_owner[b] != owner_of_block(b, T)) wrong_owner++;
    }
    int bad_order = 0;
    for (int s = 0; s < T; s++) if (!interleaved(s, T, g_seqn[s])) bad_order++;
    CHECK(memcmp(w, ref, d * sizeof(float)) == 0, "dense v2 d=%zu K=%zu T=%d: differs from client-major", d, K, T);
    CHECK(wrong == 0, "dense v2 T=%d: %zu blocks not done exactly once", T, wrong);
    CHECK(wrong_owner == 0 && !g_owner_bad, "dense v2 T=%d: %zu blocks on the wrong slot", T, wrong_owner);
    CHECK(bad_order == 0, "dense v2 T=%d: %d slots do not interleave their vaults", T, bad_order);
    CHECK(affinity_ok(slot_begin, core_end, T, NULL), "dense v2 T=%d: affinity BROKEN", T);
    free(ref); free(U); free(w); free(alpha);
}
static void test_dense(void) {
    printf("T1 dense v2: bit-identical, owner, once per block, vaults interleaved\n");
    int Ts[] = {1, 2, 3, 4, 7, 16, 31, 32, 64, 128};
    for (int i = 0; i < 10; i++) {
        check_dense(300001, 5, Ts[i], 0);
        check_dense(300001, 8, Ts[i], 1);
    }
}

/* T2 fold v2: equals dense for both layouts, owner, K folds per block, interleaved. */
static void check_fold(size_t d, size_t K, size_t S, int T, int layout, int shuffle) {
    size_t nblk = padded_blocks(d), dp = nblk * BLOCK_W;
    float *ref = xalloc(dp * sizeof(float));
    dense_reference(ref, d, K, T);
    float *alpha = malloc(K * sizeof(float));
    make_alpha(alpha, K);
    float *ring = xalloc(fold_slots(S, layout) * dp * sizeof(float));
    float *w = xalloc(dp * sizeof(float));
    int slot_begin[MAX_T], core_end[MAX_T];
    fold_place(ring, S, nblk, dp, layout);
    hooks_reset(nblk);
    set_cores(T, shuffle);
    fedavg_fold_ex(w, ring, alpha, K, S, nblk, dp, T, layout,
                   shuffle ? AFFINITY_CORE_ID : AFFINITY_THREAD_ID, slot_begin, core_end);
    fold_result(w, ring, nblk, S, layout);
    size_t wrong = 0, wrong_owner = 0;
    for (size_t b = 0; b < nblk; b++) {
        if ((size_t)g_count[b] != K) wrong++;
        if (layout == LAYOUT_ALIGNAGG && g_owner[b] != owner_of_block(b, T)) wrong_owner++;
    }
    CHECK(memcmp(w, ref, d * sizeof(float)) == 0,
          "fold v2 layout=%d d=%zu K=%zu S=%zu T=%d: differs from dense", layout, d, K, S, T);
    CHECK(wrong == 0, "fold v2 layout=%d T=%d: %zu blocks not folded K times", layout, T, wrong);
    if (layout == LAYOUT_ALIGNAGG) {
        int bad_order = 0;
        for (int s = 0; s < T; s++) if (!interleaved(s, T, g_seqn[s])) bad_order++;
        CHECK(wrong_owner == 0 && !g_owner_bad, "fold v2 T=%d: %zu blocks on the wrong slot", T, wrong_owner);
        CHECK(bad_order == 0, "fold v2 T=%d: %d slots do not interleave their vaults", T, bad_order);
        CHECK(affinity_ok(slot_begin, core_end, T, NULL), "fold v2 T=%d: affinity BROKEN", T);
    }
    free(ref); free(ring); free(w); free(alpha);
}
static void test_fold(void) {
    printf("T2 fold v2: equals dense, owner, K folds per block, vaults interleaved\n");
    int Ts[] = {1, 3, 4, 16, 32, 64};
    size_t Ks[] = {1, 5, 8};
    for (int ti = 0; ti < 6; ti++)
        for (int ki = 0; ki < 3; ki++) {
            size_t K = Ks[ki];
            size_t Ss[] = {1, 2, 3, K};
            for (int si = 0; si < 4; si++) {
                size_t S = Ss[si] > K ? K : Ss[si];
                for (int layout = 0; layout < 2; layout++) check_fold(30001, K, S, Ts[ti], layout, 0);
                check_fold(30001, K, S, Ts[ti], LAYOUT_ALIGNAGG, 1);
            }
        }
}

/* T3 fold v2 placement: accumulator of index b in vault b % P, right after ring slot S-1 of b;
 * ring slots stay in their vault; client-major placement unchanged. */
static void test_fold_placement(void) {
    printf("T3 fold v2 placement: accumulator next to the ring slots of its index\n");
    size_t dp = 4 * P * BLOCK_W, bad_vault = 0, bad_next = 0, bad_ring = 0, bad_cm = 0;
    float base[1];
    for (size_t S = 1; S <= 4; S++) {
        CHECK(fold_slots(S, LAYOUT_ALIGNAGG) == S + 1 && fold_slots(S, LAYOUT_CLIENT_MAJOR) == S,
              "fold_slots(%zu) wrong", S);
        for (size_t b = 0; b < 4 * P; b++) {
            size_t acc = (size_t)(fold_acc(base, base, b, S, LAYOUT_ALIGNAGG) - base);
            size_t last = block_off(b, S - 1, S + 1, dp, LAYOUT_ALIGNAGG);
            if (vault_of(acc * sizeof(float)) != b % P) bad_vault++;
            if (acc != last + P * BLOCK_W) bad_next++;          /* next block of the same vault */
            for (size_t k = 0; k < S; k++)
                if (vault_of(block_off(b, k, S + 1, dp, LAYOUT_ALIGNAGG) * sizeof(float)) != b % P) bad_ring++;
            if (fold_acc(base, base, b, S, LAYOUT_CLIENT_MAJOR) != base + b * BLOCK_W) bad_cm++;
        }
    }
    CHECK(bad_vault == 0, "%zu accumulator blocks outside their vault", bad_vault);
    CHECK(bad_next == 0, "%zu accumulator blocks not right after the ring slots", bad_next);
    CHECK(bad_ring == 0, "%zu ring blocks outside their vault", bad_ring);
    CHECK(bad_cm == 0, "%zu client-major accumulator blocks moved", bad_cm);
}

/* T4 sparse v2: bit-identical to client-major, owner, every pair once, buckets interleaved. */
static void check_sparse(size_t d, size_t K, double density, int T, int shuffle) {
    float *alpha = malloc(K * sizeof(float));
    make_alpha(alpha, K);
    sparse_gen g = make_sparse_gen(d, density);
    size_t dp = padded_blocks(d) * BLOCK_W;
    float *w0 = xalloc(dp * sizeof(float)), *w1 = xalloc(dp * sizeof(float));
    int slot_begin[MAX_T], core_end[MAX_T];
    pair_t *cm = xalloc(K * g.m * sizeof(pair_t));
    sparse_place_cm(cm, &g, K);
    hooks_reset(d);
    fedavg_sparse_ex(w0, cm, NULL, alpha, K, g.m, T, LAYOUT_CLIENT_MAJOR, AFFINITY_THREAD_ID, NULL, NULL);
    free(cm);
    sparse_buckets sb;
    sparse_place_alignagg(&sb, &g, K, T);
    hooks_reset(d);
    set_cores(T, shuffle);
    fedavg_sparse_ex(w1, NULL, &sb, alpha, K, g.m, T, LAYOUT_ALIGNAGG,
                     shuffle ? AFFINITY_CORE_ID : AFFINITY_THREAD_ID, slot_begin, core_end);
    size_t applied = 0, wrong_owner = 0;
    for (size_t i = 0; i < d; i++) {
        applied += (size_t)g_count[i];
        if (g_count[i] && g_owner[i] != owner_of_block(i / BLOCK_W, T)) wrong_owner++;
    }
    /* interleaving: a slot's first pairs come from different vaults (dense data, T < P) */
    int bad_order = 0;
    if (density >= 100 && T < P)
        for (int s = 0; s < T; s++) {
            int n = vaults_of_slot(s, T), seen[P] = {0}, nv = 0;
            for (int i = 0; i < g_seqn[s]; i++) {
                int v = (int)((g_seq[s][i] / BLOCK_W) % P);
                if (!seen[v]++) nv++;
            }
            if (g_seqn[s] == SEQ_N && nv < (n < 2 ? n : 2)) bad_order++;
        }
    CHECK(applied == K * g.m, "sparse v2 T=%d: %zu pairs applied, expected %zu", T, applied, K * g.m);
    CHECK(wrong_owner == 0 && !g_owner_bad, "sparse v2 T=%d: %zu indices on the wrong slot", T, wrong_owner);
    CHECK(memcmp(w0, w1, d * sizeof(float)) == 0, "sparse v2 d=%zu K=%zu %.0f%% T=%d: differs", d, K, density, T);
    CHECK(bad_order == 0, "sparse v2 T=%d: %d slots stay in one vault", T, bad_order);
    CHECK(affinity_ok(slot_begin, core_end, T, NULL), "sparse v2 T=%d: affinity BROKEN", T);
    free(w0); free(w1); free(alpha); sparse_free(&sb);
}
static void test_sparse(void) {
    printf("T4 sparse v2: bit-identical, owner, every pair once\n");
    int Ts[] = {1, 4, 16, 31, 32, 64};
    double dens[] = {1, 10, 100};
    for (int ti = 0; ti < 6; ti++)
        for (int ei = 0; ei < 3; ei++) {
            check_sparse(100003, 1, dens[ei], Ts[ti], 0);
            check_sparse(100003, 4, dens[ei], Ts[ti], 1);
        }
}

int main(void) {
    test_dense();
    test_fold();
    test_fold_placement();
    test_sparse();
    free(g_owner); free(g_count);
    printf("\n%d checks passed, %d failed\n", g_pass, g_fail);
    printf(g_fail ? "STEP 9 TESTS FAILED\n" : "STEP 9 TESTS PASSED\n");
    return g_fail != 0;
}
```

### Step 9 unit tests (1152 checks + 9 end-to-end)

| Test | Checks |
|---|---|
| T1 | dense v2, T = 1, 2, 3, 4, 7, 16, 31, 32, 64, 128 (in-order and shuffled cores): bit-identical to client-major, every block once, on its owner, a slot's first n blocks in its n different vaults, affinity OK |
| T2 | fold v2, T = 1, 3, 4, 16, 32, 64, K = 1/5/8, S = 1/2/3/K, both layouts: equals dense bit for bit, K folds per block, owner, vaults interleaved |
| T3 | fold v2 placement: accumulator of b in vault b % 32, the next vault-local block after ring slot S − 1 of b; ring slots in their vault; client-major unchanged |
| T4 | sparse v2, T = 1, 4, 16, 31, 32, 64, density 1/10/100%: bit-identical to client-major, every pair once, owner, a slot's first 64 pairs from ≥ 2 vaults when it owns ≥ 2 |
| end-to-end | `fedavg_v2` and `fedavg_v1check` print the same checksum for dense, fold and sparse at 4/16/64 threads |

Checked here: all pass; v1 `make test` still passes (411 + 392 + 919 checks and the end-to-end
checks); `fedavg` (old source) and the new source built as v1 and as v2 print identical
footprints and checksums on 9 cases. Planted bugs, each caught: v1 dense order under v2 (T1),
accumulator not co-located (T3), sparse whole bucket at a time (T4), wrong fold slot stride
(crash).

### Run (inside the container; safe while the sweep runs)

**9a. Build v2 and run its tests** (does not touch `fedavg`):

```bash
cd /DAMOV/workloads/fedavg && make test9
```

Expect `STEP 9 TESTS PASSED` and `V2 END-TO-END: v2 checksums equal v1 ...`.

**9b. A/B experiment: v2 ALIGNAGG against v1**, MobileNetV2, K = 32, dense and fold, 4/16/64 cores
(6 runs, 0.46 GB each; the v1 and client-major runs come from `main`):

```bash
cd /DAMOV/simulator && bash scripts/alignagg_configs.sh --tag v2ab --designs ndp_aa --models mobilenetv2 --clients 32 --variants dense,fold2 --cores 4,16,64 --fedavg /DAMOV/workloads/fedavg/fedavg_v2
```

```bash
grep -h "command = " config_files/v2ab/ndp_aa/*/*.cfg
```

Every command must start with `/DAMOV/workloads/fedavg/fedavg_v2`. Then:

```bash
nohup bash scripts/alignagg_run.sh config_files/v2ab/runlist.txt 6 > v2ab.log 2>&1 &
```

**9c. Compare** (when `v2ab.log` ends with `finished: 6 of 6`; the `main` runs must be done too):

```bash
for c in 4 16 64; do for v in dense fold2; do for x in main/ndp_cm main/ndp_aa v2ab/ndp_aa; do f=zsim_stats/$x/$c/mobilenetv2_K32_$v; [ -f $f.done ] || { printf "%-12s %3s %-6s not done\n" $x $c $v; continue; }; cyc=$(awk '/^===/ {if (m) l = m; m = 0} /^ *cycles:/ {if ($2 + 0 > m) m = $2 + 0} END {print (m ? m : l)}' $f.zsim.out); rc=$(awk '$1 == "ramulator.row_conflicts" {print $2; exit}' $f.ramulator.stats); q=$(awk '$1 == "ramulator.queueing_latency_ns_avg" {print $2; exit}' $f.ramulator.stats); printf "%-12s %3s %-6s cycles %12s row_conflicts %11s queue_ns %s\n" $x $c $v $cyc $rc $q; done; done; done
```

`main/ndp_aa` is ALIGNAGG v1, `v2ab/ndp_aa` is v2.

**9b-2. v1 and client-major for the same cases** (tag `v1ab`, default `fedavg` binary; same results as `main`, but available at once):

```bash
cd /DAMOV/simulator && bash scripts/alignagg_configs.sh --tag v1ab --designs ndp_cm,ndp_aa --models mobilenetv2 --clients 32 --variants dense,fold2 --cores 4,16,64
nohup bash scripts/alignagg_run.sh config_files/v1ab/runlist.txt 6 > v1ab.log 2>&1 &
```

Compare with the 9c loop, reading `v1ab/ndp_cm v1ab/ndp_aa v2ab/ndp_aa`. Fold diagnostic (reads/writes, row conflicts split, remote):

```bash
cd /DAMOV/simulator && for c in 16 64; do for x in v1ab/ndp_cm v1ab/ndp_aa v2ab/ndp_aa; do f=zsim_stats/$x/$c/mobilenetv2_K32_fold2.ramulator.stats; printf "%-12s %3s" $x $c; for s in read_requests write_requests read_row_conflicts write_row_conflicts read_latency_ns_avg remote_vault_fraction remote_penalty_ns_avg; do printf " %s=%s" ${s%%_avg} $(awk -v k="ramulator.$s" '$1 == k {print $2; exit}' $f); done; echo; done; done
```

**9d. Sparse A/B** (v2 also changed the sparse kernel):

```bash
cd /DAMOV/simulator && bash scripts/alignagg_configs.sh --tag v2sp --designs ndp_aa --models mobilenetv2 --clients 32 --variants sparse1,sparse10 --cores 4,16,64 --fedavg /DAMOV/workloads/fedavg/fedavg_v2
bash scripts/alignagg_configs.sh --tag v1sp --designs ndp_cm,ndp_aa --models mobilenetv2 --clients 32 --variants sparse1,sparse10 --cores 4,16,64
nohup bash -c 'bash scripts/alignagg_run.sh config_files/v2sp/runlist.txt 6; bash scripts/alignagg_run.sh config_files/v1sp/runlist.txt 6' > sp.log 2>&1 &
```

Done when `grep -c "^done" sp.log` prints 18. Compare:

```bash
cd /DAMOV/simulator && for c in 4 16 64; do for v in sparse1 sparse10; do for x in v1sp/ndp_cm v1sp/ndp_aa v2sp/ndp_aa; do f=zsim_stats/$x/$c/mobilenetv2_K32_$v; [ -f $f.done ] || { printf "%-12s %3s %-8s not done\n" $x $c $v; continue; }; cyc=$(awk '/^===/ {if (m) l = m; m = 0} /^ *cycles:/ {if ($2 + 0 > m) m = $2 + 0} END {print (m ? m : l)}' $f.zsim.out); rc=$(awk '$1 == "ramulator.row_conflicts" {print $2; exit}' $f.ramulator.stats); q=$(awk '$1 == "ramulator.queueing_latency_ns_avg" {print $2; exit}' $f.ramulator.stats); printf "%-12s %3s %-8s cycles %12s row_conflicts %11s queue_ns %s\n" $x $c $v $cyc $rc $q; done; done; done
```

**9e. Sparse diagnostic and v2 change.** The 9d A/B showed bucket interleaving gave no gain, so it was removed from v2. Diagnostic (instructions, core balance, remote):

```bash
cd /DAMOV/simulator && for c in 4 64; do for v in sparse1 sparse10; do for x in v1sp/ndp_cm v1sp/ndp_aa; do f=zsim_stats/$x/$c/mobilenetv2_K32_$v; r=$(awk '/^===/ {if (n) L = s " " mx " " mn; s = 0; mx = 0; mn = 0; n = 0} /^ *instrs:/ {s += $2} /^ *cycles:/ {c = $2 + 0; if (c > mx) mx = c; if (c > 0 && (mn == 0 || c < mn)) mn = c; n++} END {print (n ? s " " mx " " mn : L)}' $f.zsim.out); set -- $r; rf=$(awk '$1 == "ramulator.remote_vault_fraction" {print $2; exit}' $f.ramulator.stats); rq=$(awk '$1 == "ramulator.read_requests" {print $2; exit}' $f.ramulator.stats); printf "%-12s %3s %-8s instrs %12s core_cycles max %11s min %11s remote %s reads %s\n" $x $c $v $1 $2 $3 $rf $rq; done; done; done
```

ALIGNAGG ran 2x the instructions with balanced cores: `bucket_pair()` per pair.

**9f. Sparse pointer walk (v2).** In `fedavg_sparse_ex`, ALIGNAGG branch, the per-client loop becomes:

```c
                    size_t q0 = sb->start[u * K + k], n = sb->cnt[u * K + k];
                    const float a = alpha[k];
#ifdef FEDAVG_V2
                    /* v2: one address computation per 256 B block (32 pairs), then a plain
                     * pointer walk; v1 computed every pair's address (2x the instructions,
                     * 9e-1). Same pairs, same order: bit-identical. */
                    size_t q = q0, e = q0 + n;
                    while (q < e) {
                        size_t stop = (q / PAIRS_PER_BLOCK + 1) * PAIRS_PER_BLOCK;
                        if (stop > e) stop = e;
                        const pair_t *pr = bucket_pair(sb, u, q), *end = pr + (stop - q);
                        for (; pr < end; pr++) {
                            FEDAVG_ON_PAIR(s, pr->idx);
                            w[pr->idx] += a * pr->val;
                        }
                        q = stop;
                    }
#else
                    for (size_t q = q0; q < q0 + n; q++) {
                        const pair_t *pr = bucket_pair(sb, u, q);
                        FEDAVG_ON_PAIR(s, pr->idx);
                        w[pr->idx] += a * pr->val;
                    }
#endif
```

Test: `cd /DAMOV/workloads/fedavg && make test9` (1116 checks). A/B:

```bash
cd /DAMOV/simulator && bash scripts/alignagg_configs.sh --tag v2sp2 --designs ndp_aa --models mobilenetv2 --clients 32 --variants sparse1,sparse10 --cores 4,16,64 --fedavg /DAMOV/workloads/fedavg/fedavg_v2
nohup bash scripts/alignagg_run.sh config_files/v2sp2/runlist.txt 6 > v2sp2.log 2>&1 &
```

Compare with the 9d loop, reading `v1sp/ndp_cm v1sp/ndp_aa v2sp2/ndp_aa`.

**9g. Rerun every ALIGNAGG run with `fedavg_v2`** (tag `aav2`, 144 runs, same models/K/variants/cores as `main`):

```bash
cd /DAMOV/simulator && bash scripts/alignagg_configs.sh --tag aav2 --designs ndp_aa --fedavg /DAMOV/workloads/fedavg/fedavg_v2
bash scripts/alignagg_split.sh config_files/aav2/manifest.csv
grep -h "command = " config_files/aav2/ndp_aa/*/*.cfg | grep -vc "fedavg_v2 "
nohup bash scripts/alignagg_run_budget.sh config_files/aav2/manifest.csv 45 > aav2.log 2>&1 &
```

The `grep -vc` must print 0. Budget 45 GB while the last `main` runs finish (the runner charges only
its own manifest); 68 GB is fine once `main` is done. Results for the paper: `ndp_aa` from `aav2`,
the other designs from `main`.

## Step 10: Final results (after `main` 576/576 and `aav2` 144/144)

Merge the two sweeps (ALIGNAGG from `aav2`, the other designs from `main`) and extract the metrics:

```bash
cd /DAMOV/simulator && mkdir -p config_files/final && { head -1 config_files/main/manifest.csv; awk -F, 'NR > 1 && $1 != "ndp_aa"' config_files/main/manifest.csv; awk -F, 'NR > 1' config_files/aav2/manifest.csv; } > config_files/final/manifest.csv && wc -l config_files/final/manifest.csv
bash scripts/alignagg_metrics.sh config_files/final/manifest.csv > final_metrics.txt 2>&1; tail -2 final_metrics.txt
```

`wc -l` must print 577; the last line must say `576 runs, 0 without results`. Energy uses the
placeholder parameters at this point: `results.csv` keeps instructions, DRAM requests and hops,
so the final energy values are applied afterwards without rerunning anything.

### 10b. Energy with the DAMOV energy model

Parameters from the DAMOV paper [4], Table 1 (caches: L1 15/33, L2 46/93, L3 945/1904 pJ per
hit/miss; HMC: 2 pJ/bit internal, 8 pJ/bit logic layer, 2 pJ/bit links) and Section 4 (NoC: 63 pJ
per request per router, 71 pJ per link traversal). New files: `simulator/scripts/alignagg_energy.sh`
and `simulator/tests/alignagg/test_step10_energy.sh`. The host is charged DAMOV's HMC off-chip
cost (12 pJ/bit), which is below DDR4's, so the savings are conservative. No core pipeline energy
(as in DAMOV).

```bash
cd /DAMOV/simulator && bash tests/alignagg/test_step10_energy.sh
bash scripts/alignagg_energy.sh config_files/final/manifest.csv > final_energy.txt 2>&1; tail -40 final_energy.txt
```

Tests: 14 checks (cache counting incl. filtered L1 hits and banked L3, last dump only, NDP L3
ignored, DRAM / network energy, summary, parameter override); 2 planted bugs caught.
Output: `config_files/final/energy.csv` and a summary (ALIGNAGG 64 cores vs host 16 cores and vs
client-major 64 cores, per model / K / variant).

## Step 11: Extra experiments for the ESL letter

All runs use the Step 5 tools: `scripts/alignagg_configs.sh` makes the configs and the manifest,
`scripts/alignagg_run_budget.sh <manifest> <GB>` runs them under a memory budget (two chains in
parallel with 33 GB each), and `scripts/alignagg_metrics.sh` / `scripts/alignagg_energy.sh` extract
the results. Commands are run from `/DAMOV/simulator` in the container. Raw results are in
`docs/alignagg/results/`; the numbers are in `PAPER_NUMBERS.md`.

### 11a. Run-to-run variation (24 runs; `results/repeats.csv`)

Two repeats of the Table III cases (MobileNetV2, K = 32, 4 and 64 cores, dense / fold2 / sparse1):

```bash
for r in 1 2; do bash scripts/alignagg_configs.sh --tag rep${r}_cm --designs ndp_cm --models mobilenetv2 --clients 32 --cores 4,64 --variants dense,fold2,sparse1; bash scripts/alignagg_configs.sh --tag rep${r}_aa --designs ndp_aa --models mobilenetv2 --clients 32 --cores 4,64 --variants dense,fold2,sparse1 --fedavg /DAMOV/workloads/fedavg/fedavg_v2; done
```

Result: ALIGNAGG varies by at most 1.4%, client-major by at most 3.4%, except one client-major fold
run at 4 cores in the main sweep (18% faster than both repeats and the pilot). Table III uses medians.

### 11b. Host on the same HMC as the NDP cores (72 + 24 runs)

`--host-mem hmc` gives the host DAMOV's host template on the HMC instead of DDR4-2400:

```bash
bash scripts/alignagg_configs.sh --tag hosthmc --designs host,host_pref --host-mem hmc --cores 4,16,64 --clients 32
bash scripts/alignagg_configs.sh --tag hosthmc2 --designs host,host_pref --host-mem hmc --cores 16,64 --clients 8,128 --variants dense
```

Results: `results/hosthmc_raw.txt`, `results/hosthmc2_raw.txt`. This host is the main baseline of
the letter (for dense updates its fastest configuration is always 64 cores).

### 11c. In-order NDP cores (72 runs; `results/inorder_raw.txt`)

New designs `ndp_cm_io` and `ndp_aa_io` in `scripts/alignagg_configs.sh` (template
`template_pim_inorder.cfg`, which got the `//networkOverhead = false;` line of the OOO template so
the remote-vault penalty can be switched on):

```bash
bash scripts/alignagg_configs.sh --tag inorder_cm --designs ndp_cm_io --cores 4,16,64 --clients 32
bash scripts/alignagg_configs.sh --tag inorder_aa --designs ndp_aa_io --cores 4,16,64 --clients 32 --fedavg /DAMOV/workloads/fedavg/fedavg_v2
```

### 11d. Arrival writes charged (12 runs; `results/arrive_raw.txt`)

`workloads/fedavg/fedavg.c` with `-DFEDAVG_ARRIVE` (binary `fedavg_arrive`, kernel v2 otherwise):
after a block of client k is read, the next round's block is written in its place, so every word is
written once and read once in the measured region, as when a NIC writes the arriving updates.
`agg_block_arrive` reads `v = src[j]`, accumulates `a * v`, then writes `src[j] = v + 1.0f`; the
macro `AGG_BLOCK` selects it, and both calls in `fedavg_aggregate_ex` use `AGG_BLOCK`. Other
binaries are unchanged. Makefile target:

```make
fedavg_arrive: fedavg.c
	$(CC) $(CFLAGS) -DFEDAVG_V2 -DFEDAVG_ARRIVE -o $@ $<
```

```bash
cd /DAMOV/workloads/fedavg && make fedavg_arrive && cd /DAMOV/simulator
bash scripts/alignagg_configs.sh --tag arrive_host --designs host,host_pref --host-mem hmc --cores 64 --clients 32 --variants dense --fedavg /DAMOV/workloads/fedavg/fedavg_arrive
bash scripts/alignagg_configs.sh --tag arrive_ndp --designs ndp_cm,ndp_aa --cores 64 --clients 32 --variants dense --fedavg /DAMOV/workloads/fedavg/fedavg_arrive
```

### 11e. Native analyses (no simulator; `workloads/fedavg/analysis/`)

`skew.c` (per-unit load imbalance of sparse buckets under four skewed index distributions) and
`bucket_cost.c` (instructions of server-side bucketing vs aggregation). Build and run commands are
in `workloads/fedavg/analysis/README.md`.

## Step 12: Rated memory clock (`sys.mem.ratedMemClock`)

**Problem.** DAMOV's ZSim-Ramulator wrapper calls `wrapper->tick()` once per core cycle (its clock
divider is commented out), and all templates use 2.4 GHz cores. DDR4-2400 (tCK 0.833 ns) therefore
runs 2.0x and the HMC (tCK 0.8 ns) 1.92x faster than rated, and the hop penalty of 6 / 5 memory
cycles is 2.5 / 2.1 ns instead of 4.8 / 4.0 ns. The main results keep DAMOV's clocking; the key
configurations are repeated at the rated clock.

**Change** (default off, so all earlier runs are unchanged):

`simulator/src/ramulator_mem_ctrl.h`, in the class members and after `tick`:

```cpp
    unsigned long long tickCounter = 0;
    // ALIGNAGG: rated memory clock (sys.mem.ratedMemClock). Off by default, as in
    // DAMOV: Ramulator then advances one memory cycle per core cycle.
    bool ratedClock = false;
    long long clkAcc = 0, cpuFs = 0, memFs = 0;   // femtoseconds
...
    uint32_t tick(uint64_t cycle);
    // On: advance Ramulator at its own clock (tCK) instead of once per core cycle.
    void setRatedClock(bool on, unsigned coreFreqMHz);
```

`simulator/src/ramulator_mem_ctrl.cpp`:

```cpp
void Ramulator::setRatedClock(bool on, unsigned coreFreqMHz) {
  ratedClock = on;
  cpuFs = (long long)(1e9 / coreFreqMHz);
  memFs = (long long)(tCK * 1e6);
  clkAcc = 0;
  info("[RAMULATOR] rated memory clock: %s (core %lld fs, memory %lld fs per cycle)",
       on ? "on" : "off", cpuFs, memFs);
}
// in tick(), replacing the single wrapper->tick():
  if (!ratedClock || memFs <= 0) {
    wrapper->tick();
  } else {
    clkAcc += cpuFs;
    while (clkAcc >= memFs) { clkAcc -= memFs; wrapper->tick(); }
  }
```

`simulator/src/init.cpp`, after `zinfo -> ramulator = static_cast<Ramulator*>(mem);` (in the memory
controller setup, where `frequency` is defined; not inside `BuildCacheBank`):

```cpp
        zinfo->ramulator->setRatedClock(config.get<bool>("sys.mem.ratedMemClock", false), frequency);
```

Check after rebuilding: `grep -c RatedClock` gives 1 / 1 / 1 for the .h / .cpp / init.cpp
(case-sensitive; the `setRatedClock` declaration, definition and call). Clock test (host DDR4, 16 cores, tiny, K = 8): off 2,672,451 cycles at 35.1 GB/s
(above the 19.2 GB/s peak); on 5,350,728 cycles at 17.5 GB/s (91% of peak).

**Runs (30; `results/rated_raw.txt`):** dense, K = 32, 64 cores, all three models.

```bash
C="--cores 64 --clients 32 --variants dense"; V=/DAMOV/workloads/fedavg/fedavg_v2; A=/DAMOV/workloads/fedavg/fedavg_arrive
bash scripts/alignagg_configs.sh --tag r_hmc_host --designs host,host_pref --host-mem hmc $C --fedavg $V > /dev/null && bash scripts/alignagg_configs.sh --tag r_ndp --designs ndp_cm,ndp_aa $C --fedavg $V > /dev/null && bash scripts/alignagg_configs.sh --tag r_ddr4 --designs host,host_pref $C --fedavg $V > /dev/null && bash scripts/alignagg_configs.sh --tag r_arr_host --designs host,host_pref --host-mem hmc $C --fedavg $A > /dev/null && bash scripts/alignagg_configs.sh --tag r_arr_ndp --designs ndp_cm,ndp_aa $C --fedavg $A > /dev/null
for t in r_hmc_host r_ndp r_ddr4 r_arr_host r_arr_ndp; do sed -i 's/^\([[:space:]]*\)ramulatorConfig = \(.*\)$/&\n\1ratedMemClock = true;/' config_files/$t/*/64/*.cfg; done
```

Check before running (expected 30, 6, 6, 6, 6):

```bash
grep -l 'ratedMemClock = true' config_files/r_*/*/64/*.cfg | wc -l && grep -l 'DDR4-config' config_files/r_ddr4/*/64/*.cfg | wc -l && grep -l 'HMC-config' config_files/r_hmc_host/*/64/*.cfg | wc -l && grep -c fedavg_arrive config_files/r_arr_host/manifest.csv config_files/r_arr_ndp/manifest.csv
```

After the runs every log must contain `rated memory clock: on`, with memory 800000 fs per cycle (HMC)
or 833333 fs (DDR4):

```bash
grep -h 'rated memory clock' zsim_stats/r_*/*/64/*.log | sort | uniq -c
```

Result: ALIGNAGG 2.55-2.83x vs the HMC host, 6.1-6.4x vs DDR4 (DDR4 host at 94% of 19.2 GB/s),
1.80-1.93x vs client-major; energy unchanged; with arrival writes 0.41-0.42 Tb/s (one 400 Gb/s port).

## Step 14: Aligned client-major baseline (`ndp_cmv`, CAL review issue 1)

**Why.** Our client-major buffers are allocated 8 kB-aligned (`posix_memalign(..., P*B)`) and padded
to whole rows of P blocks (`dp = padded_blocks(d) * 64`), so block b of every client is already in
vault b mod P. Client-major is 96.9% remote only because each thread takes a contiguous range of
blocks, which cycles through all vaults. ALIGNAGG vs client-major therefore mixes two effects:
(a) the work assignment (each core walks only its vault's blocks) and (b) Eq. 2's order inside a
vault (the K copies of a block are adjacent; in client-major they are a whole client buffer apart).
The new layout 2 (`cm-vault`) keeps the client-major buffers and uses ALIGNAGG's traversal, so
ALIGNAGG vs `ndp_cmv` isolates (b), and `ndp_cmv` vs `ndp_cm` isolates (a).

**Code** (applied as manual edits 14a-14d; `docs/alignagg/patches/step14_cmv.patch` holds the same change):
- `workloads/fedavg/fedavg.c`: `LAYOUT_CM_VAULT = 2` in the layout enum. No kernel change is needed:
  `block_off` already gives client-major offsets for any layout other than ALIGNAGG, and
  `fedavg_aggregate_ex` uses the vault traversal for any layout other than client-major. `main`
  accepts layout 2 only with the dense variant, prints `layout=cm-vault`, and runs the affinity
  check for it.
- `workloads/fedavg/Makefile`: binary `fedavg_cmv` (same flags as `fedavg_v2`, separate name so the
  binaries of earlier sweeps stay untouched), `test_cmv`, and target `testcmv`.
- `workloads/fedavg/test_cmv.c`: C1 every client's block b is in vault b mod P (K = 1/8/32/128);
  C2 every block aggregated once, by a slot of its vault (T = 1/4/16/32/64); C3 placement and
  result bit-identical to client-major (T = 1/4/16/64). 27 checks.
- `simulator/scripts/alignagg_configs.sh`: design `ndp_cmv` = `template_pim_ooo.cfg`, layout 2,
  core-id affinity, PIM; refuses any variant other than dense.

**Tests** (from `/DAMOV/workloads/fedavg`): `make testcmv` must print `27 checks, 0 failed` and
`CMV END-TO-END: layout 2 checksums equal layouts 0 and 1 (1/4/16/64 threads); fold rejected`.
Planted bug (layout 2 routed to the client-major traversal): caught, 4 failures.

**Runs.** Dense, 3 models x K = 8/32/128 x 4/16/64 cores (27 runs; compare with `ndp_cm` and
`ndp_aa` in `results/final_results.csv`), plus the K = 32, 64-core cases at the rated clock (3 runs;
compare with `results/rated_raw.txt`):

```bash
cd /DAMOV/simulator
bash scripts/alignagg_configs.sh --tag cmv --designs ndp_cmv --cores 4,16,64 --clients 8,32,128 --variants dense --fedavg /DAMOV/workloads/fedavg/fedavg_cmv
bash scripts/alignagg_configs.sh --tag r_cmv --designs ndp_cmv --cores 64 --clients 32 --variants dense --fedavg /DAMOV/workloads/fedavg/fedavg_cmv
sed -i 's/^\([[:space:]]*\)ramulatorConfig = \(.*\)$/&\n\1ratedMemClock = true;/' config_files/r_cmv/*/64/*.cfg
```

Report cycles, remote fraction and the Ramulator row statistics (`row_hits`, `row_misses`,
`row_conflicts`) for `ndp_cmv`, and the same statistics for `ndp_cm` and `ndp_aa` of the main sweep.

**Results (14h).** 30/30 runs; raw lines in `results/cmv_raw.txt`, Ramulator row stats of `ndp_cm`,
`ndp_aa` and `ndp_cmv` in `results/cmv_rowstats.txt`, full table in PAPER_NUMBERS.md.
- `ndp_cmv` has the same remote fraction as ALIGNAGG and the same row-buffer hit rate (about 74-75%,
  vs 24-50% for client-major).
- Geomean speedup of `ndp_cmv` over `ndp_cm`: 1.27x / 1.28x / 1.60x at 4 / 16 / 64 cores. ALIGNAGG over
  `ndp_cmv`: 1.017x / 1.024x / 1.057x (64 cores: 0.93x-1.25x); rated clock, K = 32: 1.06x-1.09x.
- Conclusion: most of the gain is the vault-aware work assignment; Eq. 2's intra-vault order adds a
  few percent at 64 cores, and not through row-buffer hits (CMV has fewer row conflicts than ALIGNAGG
  in some 64-core cases yet is slower).

## Step 15: Open items of the CAL letter (energy of AlignAgg-C, DDR5 energy, what limits NDP)

**15a. Energy of AlignAgg-C (`ndp_cmv`).** No code change; the Step 10b energy script reads the
cmv stats (from `/DAMOV/simulator`):

```bash
bash scripts/alignagg_energy.sh config_files/cmv/manifest.csv
bash scripts/alignagg_energy.sh config_files/r_cmv/manifest.csv
cat config_files/cmv/energy.csv config_files/r_cmv/energy.csv
```

**15b. What limits NDP (read-only).** Ramulator latency, queueing and bandwidth, and the cores'
instructions, micro-ops and load stalls (summed over cores, last dump), for ResNet-18, K = 32,
64 cores: AlignAgg, client-major and AlignAgg-C at DAMOV clocking and at the rated clock, and the
host on HMC. Little's law (requests in flight = request rate x latency) then says whether the
cores run out of load-queue/ROB slots (32 loads / 128 uops per core) or the vaults saturate.

```bash
for f in aav2/ndp_aa main/ndp_cm cmv/ndp_cmv r_ndp/ndp_aa r_ndp/ndp_cm r_cmv/ndp_cmv hosthmc/host; do
  p=zsim_stats/$f/64/resnet18_K32_dense; echo "== $f"
  [ -f $p.ramulator.stats ] || { echo missing; continue; }
  grep -E '\.(read_latency_avg|queueing_latency_avg|read_req_queue_length_avg|read_bandwidth|maximum_internal_bandwidth|read_requests|dram_cycles) ' $p.ramulator.stats | awk '{print $1, $2}'
  awk '/^===/{delete s} $1=="instrs:"||$1=="uops:"||$1=="loadStallsTotal:"{s[$1]+=$2} END{for(k in s) print k, s[k]}' $p.zsim.out
done
```

**15c. DDR5 host energy (no runs).** Host DRAM traffic x a cited DDRx energy per bit, plus the
host's measured cache energy. ResNet-18, K = 32, 16-core host: 24.84 M requests x 64 B = 12.72 Gbit.
At DAMOV's 12 pJ/bit (HMC: 2 array + 8 logic + 2 link) the host uses 206.3 mJ (ALIGNAGG 133.6 mJ,
35% less). At 25 pJ/bit, the DDRx figure of Salami et al. (DATE 2021, arXiv 2101.00969; HBM about 7),
DRAM is 317.9 mJ and the host 371.6 mJ, so ALIGNAGG uses 64% less. The letter can give 35-64%.

## Step 16: Where AlignAgg-I's gain comes from (bank stagger, CAL review round 2, item 2) -- DROPPED

**Status: not run (decided 21 Dec 2026).** The code below was reverted; the letter instead presents
AlignAgg-I as the placement fold-on-arrival needs and no longer discusses the source of its dense gain.
The bank analysis is kept as a hypothesis for the HPDC version.

**Hypothesis.** Ramulator's HMC mapping is RoCoBaVa: byte-address bits 8-12 pick the vault, bits
13-15 the bank (bank group x bank, 8 per vault), higher bits column and row. In AlignAgg (layout 2)
client k's copy of block b sits k x (dp / 8 kB) slots after client 0's, so its bank is
(slot_b + k x s) mod 8 with s = (padded blocks / 32) mod 8:

| model | slots per client | s | banks used by the K copies | AlignAgg-I / AlignAgg, 64 cores, K = 8 / 32 / 128 |
|---|---|---|---|---|
| MobileNetV2 | 1712 | 0 | 1 | 0.93 / 1.08 / 1.25 |
| ResNet-18 | 5708 | 4 | 2 | 1.02 / 1.00 / 0.99 |
| ResNet-50 | 12480 | 0 | 1 | 1.01 / 1.15 / 1.13 |

AlignAgg-I places the K copies in consecutive slots, so they rotate over all 8 banks. The models
where AlignAgg-I gains are exactly those whose K copies share one bank. With about 1.6 requests in
flight per vault (Step 15b), two banks are nearly enough, which would explain ResNet-18.

**Test.** Layout 3 (`cm-vault-odd`, design `ndp_cmo`) is layout 2 with the client stride padded to
an odd number of slots (one extra 8 kB slot when the count is even: 1713 / 5709 / 12481). The
copies then rotate over all 8 banks, like AlignAgg-I, while keeping one contiguous buffer per
client. Prediction: `ndp_cmo` matches `ndp_aa` (AlignAgg-I) for MobileNetV2 and ResNet-50 at K = 32
and 128, and changes little for ResNet-18 at DAMOV clocking.

**Code.**
- `workloads/fedavg/fedavg.c`: `LAYOUT_CMV_ODD = 3`; `main` adds one slot to `dp` when
  `(nblk / P)` is even, accepts layout 3 only with dense, prints `layout=cm-vault-odd`.
- `workloads/fedavg/Makefile`: binary `fedavg_odd`, target `testodd`.
- `simulator/scripts/alignagg_configs.sh`: design `ndp_cmo` = `template_pim_ooo.cfg`, layout 3.

**Test** (from `/DAMOV/workloads/fedavg`): `make testodd` prints `ODD: layout 3 checksums equal
layout 0 (1/4/16/64 threads); stride 1713 slots; fold rejected`; `make testcmv` still passes.

**Runs** (30, same set as Step 14):

```bash
cd /DAMOV/simulator
bash scripts/alignagg_configs.sh --tag cmo --designs ndp_cmo --cores 4,16,64 --clients 8,32,128 --variants dense --fedavg /DAMOV/workloads/fedavg/fedavg_odd
bash scripts/alignagg_configs.sh --tag r_cmo --designs ndp_cmo --cores 64 --clients 32 --variants dense --fedavg /DAMOV/workloads/fedavg/fedavg_odd
sed -i 's/^\([[:space:]]*\)ramulatorConfig = \(.*\)$/&\n\1ratedMemClock = true;/' config_files/r_cmo/*/64/*.cfg
```

If confirmed, AlignAgg with the odd stride becomes the main design (Table II, Fig. 2, energy are
re-read from `cmo`), and AlignAgg-I remains only as the placement fold-on-arrival needs.

## Final state: CAL letter sent for internal review (22 Dec 2026)

**Code in use.** Unchanged since Step 15. The binaries behind the letter:
`workloads/fedavg/fedavg` (main sweep, hosts, client-major), the `FEDAVG_V2` build used for the
`aav2` sweep (AlignAgg-I, incl. the sparse bucket runs), `fedavg_arrive` (arrival writes),
`fedavg_cmv` (AlignAgg, layout 2). Step 16 (`LAYOUT_CMV_ODD`, `fedavg_odd`, design `ndp_cmo`) was
reverted and never run; the bank-aliasing hypothesis is kept in the Step 16 section for later work.

**Designs to paper names.**

| Paper | Design tag | Layout | Runs |
|---|---|---|---|
| Host DDR4 / +pref. | `host`, `host_pref` | 0 | main sweep, 576 with ndp_cm and ndp_aa |
| Host HMC | `host` with `--host-mem hmc` | 0 | hosthmc 72, hosthmc2 24 |
| NDP client-major (CM) | `ndp_cm` | 0 | main sweep |
| AlignAgg | `ndp_cmv` | 2 | cmv 27, r_cmv 3 |
| AlignAgg-I (dense, fold) and AlignAgg (buckets) (sparse) | `ndp_aa` | 1 | aav2 sweep |
| in-order | `ndp_cm_io`, `ndp_aa_io` | 0 / 1 | 72 |

**Results files used by the letter** (`docs/alignagg/results/`): `final_results.csv`,
`final_energy.csv`, `hosthmc_raw.txt`, `hosthmc2_raw.txt`, `inorder_raw.txt`, `arrive_raw.txt`,
`rated_raw.txt`, `repeats.csv`, `cmv_raw.txt`, `cmv_rowstats.txt`, `cmv_energy.csv`,
`limits_15b.txt`. Each number's source: PAPER_NUMBERS.md, "Final CAL letter".

**Building the letter.** Copy `docs/alignagg/paper/cal/main.tex` (and the IEEE class files) to a
scratch folder and run `pdflatex main.tex` twice; check 4 pages and no `Overfull` lines in the log.
References are a manual `thebibliography`: keep `\bibitem`s in first-citation order (IEEE).

**Open, not run (by decision):** in-order AlignAgg runs; co-running experiment for the freed host
bandwidth; rated-clock runs for K = 8 / 128.
