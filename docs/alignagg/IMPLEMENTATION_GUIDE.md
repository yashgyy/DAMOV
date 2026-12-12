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
results automatically. DAMOV's own `generate_config_files.py` cannot do this (Python 2
only, fixed core counts 1/4/16/64/256, one command per benchmark, and no way to set the
NDP options), so Step 5 adds a dedicated generator. **No existing file changes.**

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
- `--host-mem ddr4`: host configs use `ramulator-configs/DDR4-config.cfg` (DDR4-2400) instead of
  HMC. **Default: HMC**, DAMOV's own choice (see "Decision needed" below).
- Paths: the run list and manifest hold paths relative to `simulator/`, and the command uses
  `<repo-path>/workloads/fedavg/fedavg`. **Python is not available in the container**, so the
  generator and checker run on the host with `--repo-path /DAMOV` (the repo as the
  container sees it); only `alignagg_run.sh` (bash) runs in the container.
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
| `simulator/scripts/alignagg_configs.py` | config generator (Python 2.7 and 3; runs on the host) |
| `simulator/scripts/alignagg_run.sh` | runs a run list in ZSim, optionally in parallel, resumable (in the container) |
| `simulator/tests/alignagg/check_step5.py` | checks a finished run list (C1–C5; runs on the host) |
| `simulator/tests/alignagg/test_step5_configs.py` | unit tests for the generator and the checker |

### `simulator/scripts/alignagg_configs.py`

```python
#!/usr/bin/env python
"""Generate DAMOV-SIM (ZSim) configuration files for the ALIGNAGG evaluation.

One config per (design, cores, model, K, variant). Written under
  simulator/config_files/<tag>/<design>/<cores>/<model>_K<K>_<variant>.cfg
with ZSim statistics going to
  simulator/zsim_stats/<tag>/<design>/<cores>/<model>_K<K>_<variant>.*
plus <tag>/runlist.txt (one config path per line) and <tag>/manifest.csv.

Designs (paper Section III):
  host       host OOO cores, no prefetcher, client-major layout
  host_pref  host OOO cores with L2 stream prefetcher, client-major layout
  ndp_cm     NDP cores, client-major layout
  ndp_aa     NDP cores, ALIGNAGG layout, work chosen by core id

Runs with Python 2.7 and 3.x. Usage (from simulator/):
  python scripts/alignagg_configs.py [options]      (see --help)
"""
from __future__ import print_function

import argparse
import csv
import os
import sys

SIM = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
REPO = os.path.dirname(SIM)

# Model sizes d: torchvision parameter counts. "tiny" is for smoke tests.
MODELS = {
    "tiny": 1000000,
    "mobilenetv2": 3504872,
    "resnet18": 11689512,
    "resnet50": 25557032,
}

# design -> (template, layout, affinity, is_pim)
DESIGNS = {
    "host":      ("template_host_ooo.cfg",          0, 0, False),
    "host_pref": ("template_host_prefetch_ooo.cfg", 0, 0, False),
    "ndp_cm":    ("template_pim_ooo.cfg",           0, 0, True),
    "ndp_aa":    ("template_pim_ooo.cfg",           1, 1, True),
}

# variant name -> (VARIANT argument, PARAM argument)
VARIANTS = {
    "dense":    (0, "0"),
    "fold2":    (1, "2"),
    "sparse1":  (2, "1"),
    "sparse10": (2, "10"),
}

P = 32           # vaults
BLOCK_W = 64     # floats per 256 B block


def padded_d(d):
    nblk = (d + BLOCK_W - 1) // BLOCK_W
    nblk = (nblk + P - 1) // P * P
    return nblk * BLOCK_W


def footprint_bytes(d, K, variant):
    """Bytes of update data + accumulator, as fedavg prints it (ALIGNAGG sparse
    adds at most one 256 B block of padding per bucket, ignored here)."""
    dp = padded_d(d)
    v, param = VARIANTS[variant]
    if v == 0:
        return (K + 1) * dp * 4
    if v == 1:
        S = min(max(int(param), 1), K)
        return (S + 1) * dp * 4
    m = int(float(param) / 100.0 * d + 0.5)
    m = min(max(m, 1), d)
    return K * m * 8 + dp * 4


def csv_list(s):
    return [x.strip() for x in s.split(",") if x.strip()]


def parse_args(argv):
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--tag", default="alignagg", help="output folder name (default alignagg)")
    ap.add_argument("--designs", default="host,host_pref,ndp_cm,ndp_aa")
    ap.add_argument("--cores", default="1,4,16,64")
    ap.add_argument("--models", default="mobilenetv2,resnet18,resnet50",
                    help="any of: " + ",".join(sorted(MODELS)))
    ap.add_argument("--clients", default="8,32,128", help="values of K")
    ap.add_argument("--variants", default="dense,sparse1,sparse10,fold2",
                    help="any of: " + ",".join(sorted(VARIANTS)))
    ap.add_argument("--host-mem", choices=["hmc", "ddr4"], default="hmc",
                    help="host memory: hmc (DAMOV default, same as NDP) or ddr4 (DDR4-2400)")
    ap.add_argument("--max-instrs", type=int, default=200000000000,
                    help="ZSim maxTotalInstrs and maxOffloadInstrs (default 2e11: never truncate)")
    ap.add_argument("--max-gb", type=float, default=0.0,
                    help="skip configurations whose footprint exceeds this many GB (0 = no limit)")
    ap.add_argument("--no-network-overhead", action="store_true",
                    help="do not enable the NDP remote-vault hop latency (sim.networkOverhead)")
    ap.add_argument("--root", default=SIM,
                    help="folder to write config_files/ and zsim_stats/ into (default: simulator/)")
    ap.add_argument("--repo-path", default=REPO,
                    help="path of the DAMOV repo where ZSim runs (use /DAMOV when generating "
                         "on the host for the container; default: this repo)")
    ap.add_argument("--fedavg", default=None,
                    help="path of the fedavg binary used in the commands "
                         "(default: <repo-path>/workloads/fedavg/fedavg)")
    a = ap.parse_args(argv)
    if a.fedavg is None:
        a.fedavg = a.repo_path.rstrip("/") + "/workloads/fedavg/fedavg"
    a.designs = csv_list(a.designs)
    a.cores = [int(c) for c in csv_list(a.cores)]
    a.models = csv_list(a.models)
    a.clients = [int(k) for k in csv_list(a.clients)]
    a.variants = csv_list(a.variants)
    for name, table in (("design", DESIGNS), ("model", MODELS), ("variant", VARIANTS)):
        for x in getattr(a, name + "s"):
            if x not in table:
                ap.error("unknown %s '%s' (choose from %s)" % (name, x, ",".join(sorted(table))))
    for c in a.cores:
        if c < 1 or (c > P and c % P != 0):
            ap.error("cores must be 1..%d or a multiple of %d (got %d)" % (P, P, c))
    return a


def render(template_text, design, cores, stats, command, args):
    """Fill one template and apply the ALIGNAGG settings."""
    _, _, _, is_pim = DESIGNS[design]
    out = []
    for line in template_text.splitlines(True):
        line = line.replace("NUMBER_CORES", str(cores))
        line = line.replace("STATS_PATH", stats)
        line = line.replace("COMMAND_STRING", '"' + command + '";')
        s = line.strip()
        if s.startswith("maxOffloadInstrs") or s.startswith("maxTotalInstrs"):
            key = s.split("=")[0].strip()
            indent = line[:len(line) - len(line.lstrip())]
            line = "%s%s = %dL;\n" % (indent, key, args.max_instrs)
        if is_pim and s.replace(" ", "").startswith("//networkOverhead"):
            indent = line[:len(line) - len(line.lstrip())]
            value = "false" if args.no_network_overhead else "true"
            line = "%snetworkOverhead = %s;\n" % (indent, value)
        if (not is_pim) and args.host_mem == "ddr4" and s.startswith("ramulatorConfig"):
            indent = line[:len(line) - len(line.lstrip())]
            line = '%sramulatorConfig = "ramulator-configs/DDR4-config.cfg";\n' % indent
        out.append(line)
    return "".join(out)


def generate(args):
    templates = {}
    for design in args.designs:
        tname = DESIGNS[design][0]
        with open(os.path.join(SIM, "templates", tname)) as f:
            templates[design] = f.read()

    base_cfg = os.path.join(args.root, "config_files", args.tag)
    rows, skipped = [], []
    for design in args.designs:
        _, layout, affinity, is_pim = DESIGNS[design]
        for cores in args.cores:
            cfg_dir = os.path.join(base_cfg, design, str(cores))
            stats_dir = os.path.join("zsim_stats", args.tag, design, str(cores))
            for model in args.models:
                d = MODELS[model]
                for K in args.clients:
                    for variant in args.variants:
                        fp = footprint_bytes(d, K, variant)
                        name = "%s_K%d_%s" % (model, K, variant)
                        if args.max_gb > 0 and fp > args.max_gb * 1e9:
                            skipped.append((design, cores, name, fp))
                            continue
                        vnum, param = VARIANTS[variant]
                        command = "%s %d %d %d %d %d %d %s" % (
                            args.fedavg, cores, layout, d, K, affinity, vnum, param)
                        stats = os.path.join(stats_dir, name)
                        cfg = os.path.join(cfg_dir, name + ".cfg")
                        rel_cfg = os.path.join("config_files", args.tag, design, str(cores),
                                               name + ".cfg")
                        text = render(templates[design], design, cores, stats, command, args)
                        for dd in (cfg_dir, os.path.join(args.root, stats_dir)):
                            if not os.path.isdir(dd):
                                os.makedirs(dd)
                        with open(cfg, "w") as f:
                            f.write(text)
                        rows.append({"design": design, "cores": cores, "model": model, "d": d,
                                     "K": K, "variant": variant, "layout": layout,
                                     "affinity": affinity, "pim": int(is_pim),
                                     "footprint_bytes": fp, "cfg": rel_cfg, "stats": stats,
                                     "command": command})
    if not os.path.isdir(base_cfg):
        os.makedirs(base_cfg)
    with open(os.path.join(base_cfg, "runlist.txt"), "w") as f:
        for r in rows:
            f.write(r["cfg"] + "\n")
    fields = ["design", "cores", "model", "d", "K", "variant", "layout", "affinity", "pim",
              "footprint_bytes", "cfg", "stats", "command"]
    with open(os.path.join(base_cfg, "manifest.csv"), "w") as f:
        w = csv.DictWriter(f, fieldnames=fields)
        w.writeheader()
        for r in rows:
            w.writerow(r)
    return rows, skipped, base_cfg


def main(argv=None):
    args = parse_args(sys.argv[1:] if argv is None else argv)
    rows, skipped, base = generate(args)
    print("wrote %d configs under %s" % (len(rows), base))
    print("run list: %s" % os.path.join(base, "runlist.txt"))
    print("manifest: %s" % os.path.join(base, "manifest.csv"))
    big = max([r["footprint_bytes"] for r in rows] or [0])
    print("largest footprint: %.2f GB" % (big / 1e9))
    for design, cores, name, fp in skipped:
        print("skipped (footprint %.2f GB > --max-gb): %s/%d/%s" % (fp / 1e9, design, cores, name))
    local_fedavg = os.path.join(REPO, "workloads", "fedavg", "fedavg")
    if not os.path.exists(local_fedavg):
        print("warning: %s does not exist yet (build it with make in workloads/fedavg)" % local_fedavg)
    print("commands use: %s" % args.fedavg)
    return 0


if __name__ == "__main__":
    sys.exit(main())
```

### `simulator/scripts/alignagg_run.sh`

```bash
#!/bin/bash
# Run ZSim on every config listed in a run list (from scripts/alignagg_configs.py).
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

### `simulator/tests/alignagg/check_step5.py`

```python
#!/usr/bin/env python
"""Check the results of a run list produced by alignagg_configs.py.

usage (from simulator/): python tests/alignagg/check_step5.py config_files/<tag>/manifest.csv

Checks for every run:
  C1  the log exists and the measured region finished ("ROI end")
  C2  all designs and core counts give the same checksum for the same
      model, K and variant
  C3  ALIGNAGG (ndp_aa) runs print "affinity: OK"
  C4  NDP runs: client-major remote_vault_fraction > 0.85; ALIGNAGG within a
      tolerance of 1 - min(T, 32) / 32 (T < 32 cores must also serve vaults
      without a core; from 32 cores on it is ~0)
  C5  host runs count no vault accesses (fraction 0 or not reported)
Runs with Python 2.7 and 3.x.
"""
from __future__ import print_function

import csv
import os
import re
import sys

P = 32


def read(path):
    try:
        with open(path) as f:
            return f.read()
    except (IOError, OSError):
        return None


def remote_fraction(stats_text):
    if stats_text is None:
        return None
    m = re.search(r"^\s*ramulator\.remote_vault_fraction\s+([0-9.eE+-]+)", stats_text, re.M)
    return float(m.group(1)) if m else None


def expected_aa_fraction(cores):
    return 1.0 - min(cores, P) / float(P)


def tolerance(variant):
    return 0.10 if variant.startswith("sparse") else 0.05


def check(manifest, root="."):
    rows = list(csv.DictReader(open(manifest)))
    results, failures = [], []
    checksums = {}
    for r in rows:
        cores = int(r["cores"])
        base = os.path.join(root, r["stats"])
        log = read(base + ".log")
        frac = remote_fraction(read(base + ".ramulator.stats"))
        problems = []
        if log is None:
            problems.append("C1 no log")
        elif "ROI end" not in log:
            problems.append("C1 ROI not finished")
        cs = None
        if log is not None:
            m = re.search(r"checksum=([0-9.]+)", log)
            cs = m.group(1) if m else None
            if cs is None:
                problems.append("C2 no checksum")
            else:
                checksums.setdefault((r["model"], r["K"], r["variant"]), []).append((cs, r))
        if r["design"] == "ndp_aa" and (log is None or "affinity: OK" not in log):
            problems.append("C3 affinity not OK")
        if r["pim"] == "1":
            if frac is None:
                problems.append("C4 no remote_vault_fraction")
            elif r["design"] == "ndp_cm" and not frac > 0.85:
                problems.append("C4 client-major fraction %.4f <= 0.85" % frac)
            elif r["design"] == "ndp_aa":
                exp = expected_aa_fraction(cores)
                if abs(frac - exp) > tolerance(r["variant"]):
                    problems.append("C4 ALIGNAGG fraction %.4f, expected %.3f +- %.2f"
                                    % (frac, exp, tolerance(r["variant"])))
        elif frac not in (None, 0.0):
            problems.append("C5 host run counted vault accesses (%.4f)" % frac)
        results.append((r, frac, cs, problems))
    for key, lst in checksums.items():
        values = set(cs for cs, _ in lst)
        if len(values) > 1:
            failures.append("C2 checksums differ for %s K=%s %s: %s"
                            % (key[0], key[1], key[2], ", ".join(sorted(values))))
    for r, frac, cs, problems in results:
        for p in problems:
            failures.append("%s/%s/%s_K%s_%s: %s" % (r["design"], r["cores"], r["model"],
                                                      r["K"], r["variant"], p))
    return results, failures


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    if not argv:
        print(__doc__)
        return 2
    results, failures = check(argv[0], argv[1] if len(argv) > 1 else ".")
    print("%-10s %5s  %-28s %10s  %-16s %s" % ("design", "cores", "run", "remote", "checksum", "status"))
    for r, frac, cs, problems in results:
        name = "%s_K%s_%s" % (r["model"], r["K"], r["variant"])
        print("%-10s %5s  %-28s %10s  %-16s %s" % (
            r["design"], r["cores"], name, "-" if frac is None else "%.4f" % frac,
            cs or "-", "ok" if not problems else "FAIL"))
    print()
    for f in failures:
        print("FAIL  " + f)
    print("STEP 5 RUN CHECK PASSED" if not failures else "STEP 5 RUN CHECK FAILED")
    return 0 if not failures else 1


if __name__ == "__main__":
    sys.exit(main())
```

### `simulator/tests/alignagg/test_step5_configs.py`

```python
#!/usr/bin/env python
"""Unit tests for Step 5: the config generator and the result checker.

usage (from simulator/): python tests/alignagg/test_step5_configs.py
Runs with Python 2.7 and 3.x; writes only into a temporary folder.
"""
from __future__ import print_function

import csv
import os
import re
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SIM = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(SIM, "scripts"))
sys.path.insert(0, HERE)
import alignagg_configs as gen   # noqa: E402
import check_step5 as chk        # noqa: E402

PASS = [0]
FAIL = [0]


def CHECK(cond, msg):
    if cond:
        PASS[0] += 1
    else:
        FAIL[0] += 1
        print("  FAIL: " + msg)


class Quiet(object):
    """Silence stdout and stderr (generator messages, expected argparse errors)."""
    def __enter__(self):
        self.saved = sys.stdout, sys.stderr
        sys.stdout = sys.stderr = open(os.devnull, "w")
    def __exit__(self, *exc):
        sys.stdout.close()
        sys.stdout, sys.stderr = self.saved


def run_gen(tmp, extra):
    args = ["--root", tmp, "--fedavg", "/x/fedavg", "--tag", "t"] + extra
    with Quiet():
        gen.main(args)
    rows = list(csv.DictReader(open(os.path.join(tmp, "config_files", "t", "manifest.csv"))))
    ROOT[0] = tmp
    return rows


ROOT = [None]   # folder the configs were generated into (paths in the manifest are relative)


def cfg_text(r):
    return open(os.path.join(ROOT[0], r["cfg"])).read()


def test_full_matrix(tmp):
    print("T1 full default matrix")
    rows = run_gen(tmp, [])
    CHECK(len(rows) == 4 * 4 * 3 * 3 * 4, "expected 576 configs, got %d" % len(rows))
    runlist = open(os.path.join(tmp, "config_files", "t", "runlist.txt")).read().split()
    CHECK(runlist == [r["cfg"] for r in rows], "runlist does not list the configs in manifest order")
    CHECK(len(set(r["stats"] for r in rows)) == len(rows), "stats paths are not unique")
    CHECK(len(set(r["cfg"] for r in rows)) == len(rows), "config paths are not unique")
    CHECK(all(os.path.isdir(os.path.join(tmp, os.path.dirname(r["stats"]))) for r in rows),
          "stats folders not created")
    return rows


def test_placeholders_and_settings(rows):
    print("T2 placeholders filled, per-design settings")
    bad = []
    for r in rows:
        t = cfg_text(r)
        for ph in ("NUMBER_CORES", "STATS_PATH", "COMMAND_STRING", "THREADS", "PIM_ROOT"):
            if ph in t:
                bad.append("%s: %s left" % (r["cfg"], ph))
        cores = re.findall(r"^\s*cores = (\d+);", t, re.M)
        if not cores or any(int(c) != int(r["cores"]) for c in cores):
            bad.append("%s: cores %s" % (r["cfg"], cores))
        caches = re.findall(r"^\s*caches = (\d+);", t, re.M)
        if str(r["cores"]) not in caches:
            bad.append("%s: per-core caches not set" % r["cfg"])
        pim = re.search(r"pimMode = (\w+);", t).group(1)
        if pim != ("true" if r["pim"] == "1" else "false"):
            bad.append("%s: pimMode %s" % (r["cfg"], pim))
        no = re.search(r"^\s*networkOverhead = (\w+);", t, re.M)
        if r["pim"] == "1" and (not no or no.group(1) != "true"):
            bad.append("%s: networkOverhead not enabled" % r["cfg"])
        if r["pim"] == "0" and no:
            bad.append("%s: networkOverhead set on host" % r["cfg"])
        if ("l2prefetcher" in t) != (r["design"] == "host_pref"):
            bad.append("%s: prefetcher presence wrong" % r["cfg"])
        for key in ("maxTotalInstrs", "maxOffloadInstrs"):
            m = re.search(key + r" = (\d+)L;", t)
            if not m or int(m.group(1)) != 200000000000:
                bad.append("%s: %s not raised" % (r["cfg"], key))
        if 'stats = "%s";' % r["stats"] not in t:
            bad.append("%s: stats path not in config" % r["cfg"])
        if t.count("{") != t.count("}"):
            bad.append("%s: unbalanced braces" % r["cfg"])
        if 'ramulator-configs/HMC-config.cfg' not in t:
            bad.append("%s: memory config not HMC" % r["cfg"])
    for b in bad[:5]:
        print("   " + b)
    CHECK(not bad, "%d config problems" % len(bad))


def test_commands(rows):
    print("T3 command line per design")
    expect = {"host": (0, 0), "host_pref": (0, 0), "ndp_cm": (0, 0), "ndp_aa": (1, 1)}
    vmap = {"dense": ("0", "0"), "fold2": ("1", "2"), "sparse1": ("2", "1"), "sparse10": ("2", "10")}
    bad = 0
    for r in rows:
        t = cfg_text(r)
        cmd = re.search(r'command = "(.*)";', t).group(1)
        parts = cmd.split()
        want = ["/x/fedavg", r["cores"], str(expect[r["design"]][0]), str(gen.MODELS[r["model"]]),
                r["K"], str(expect[r["design"]][1])] + list(vmap[r["variant"]])
        if parts != want or cmd != r["command"]:
            bad += 1
            if bad <= 3:
                print("   %s: %s, expected %s" % (r["cfg"], parts, want))
    CHECK(bad == 0, "%d wrong command lines" % bad)


def test_footprint():
    print("T4 footprint estimate matches fedavg's formula")
    d = 11689512
    dp = gen.padded_d(d)
    CHECK(dp % (32 * 64) == 0 and dp >= d, "padding")
    CHECK(gen.footprint_bytes(d, 32, "dense") == 33 * dp * 4, "dense footprint")
    CHECK(gen.footprint_bytes(d, 128, "fold2") == 3 * dp * 4, "fold footprint")
    m = int(0.01 * d + 0.5)
    CHECK(gen.footprint_bytes(d, 8, "sparse1") == 8 * m * 8 + dp * 4, "sparse footprint")
    CHECK(gen.footprint_bytes(1000000, 8, "dense") == 36052992, "dense d=1M K=8 equals fedavg's printed 36052992")


def test_options(tmp):
    print("T5 options: ddr4 host, no network overhead, max-gb, subset")
    rows = run_gen(tmp, ["--host-mem", "ddr4", "--no-network-overhead", "--designs", "host,ndp_aa",
                         "--cores", "4", "--models", "tiny", "--clients", "8", "--variants", "dense"])
    CHECK(len(rows) == 2, "expected 2 configs, got %d" % len(rows))
    for r in rows:
        t = cfg_text(r)
        mem = re.search(r'ramulatorConfig = "(.*)";', t).group(1)
        want = "ramulator-configs/DDR4-config.cfg" if r["pim"] == "0" else "ramulator-configs/HMC-config.cfg"
        CHECK(mem == want, "%s: memory %s, expected %s" % (r["design"], mem, want))
        if r["pim"] == "1":
            CHECK(re.search(r"^\s*networkOverhead = false;", t, re.M) is not None,
                  "--no-network-overhead not applied")
    rows = run_gen(tmp, ["--models", "resnet50", "--clients", "8,128", "--variants", "dense",
                         "--designs", "ndp_aa", "--cores", "32", "--max-gb", "4"])
    CHECK([r["K"] for r in rows] == ["8"], "max-gb should keep K=8 (0.9 GB) and skip K=128 (13 GB)")
    # generating on the host for the container: paths relative, command uses the container repo
    with Quiet():
        gen.main(["--root", tmp, "--tag", "h", "--repo-path", "/DAMOV", "--designs", "ndp_aa",
                  "--cores", "4", "--models", "tiny", "--clients", "8", "--variants", "dense"])
    hrows = list(csv.DictReader(open(os.path.join(tmp, "config_files", "h", "manifest.csv"))))
    hlist = open(os.path.join(tmp, "config_files", "h", "runlist.txt")).read().split()
    CHECK(hlist == ["config_files/h/ndp_aa/4/tiny_K8_dense.cfg"],
          "run list paths must be relative to simulator/, got %s" % hlist)
    CHECK(hrows[0]["command"].startswith("/DAMOV/workloads/fedavg/fedavg 4 1 "),
          "--repo-path not used in the command: %s" % hrows[0]["command"])
    htext = open(os.path.join(tmp, hlist[0])).read()
    CHECK(tmp not in htext, "config contains a host path")
    for bad_args, what in ((["--cores", "48"], "48 cores"), (["--models", "vgg"], "unknown model")):
        try:
            with Quiet():
                gen.parse_args(bad_args)
            CHECK(False, what + " accepted")
        except SystemExit:
            CHECK(True, "")


def write_fake_run(tmp, r, checksum, frac, affinity="OK", roi=True):
    base = os.path.join(tmp, r["stats"])
    with open(base + ".log", "w") as f:
        f.write("[HOOKS] ROI begin\n")
        if roi:
            f.write("[HOOKS] ROI end\n")
        if r["design"] == "ndp_aa":
            f.write("affinity: %s (migrated=0)\n" % affinity)
        f.write("checksum=%s time=1.0 ms\n" % checksum)
    if frac is None:
        if os.path.exists(base + ".ramulator.stats"):
            os.remove(base + ".ramulator.stats")
    else:
        with open(base + ".ramulator.stats", "w") as f:
            f.write("         ramulator.remote_vault_fraction            %.6f   # x\n" % frac)


def test_checker(tmp):
    print("T6 result checker")
    rows = run_gen(tmp, ["--models", "tiny", "--clients", "8", "--variants", "dense,sparse1",
                         "--cores", "4,32"])
    man = os.path.join(tmp, "config_files", "t", "manifest.csv")

    def scenario(mutate=None):
        for r in rows:
            cores = int(r["cores"])
            frac = {"host": 0.0, "host_pref": None, "ndp_cm": 0.968,
                    "ndp_aa": chk.expected_aa_fraction(cores) + 0.01}[r["design"]]
            kw = {"checksum": "499.5" if r["variant"] == "dense" else "4.99", "frac": frac}
            if mutate:
                mutate(r, kw)
            write_fake_run(tmp, r, **kw)
        return chk.check(man, tmp)[1]

    CHECK(scenario() == [], "correct runs reported failures: %s" % scenario()[:3])

    def aa_remote(r, kw):
        if r["design"] == "ndp_aa" and r["cores"] == "32" and r["variant"] == "dense":
            kw["frac"] = 0.5
    CHECK(any("C4 ALIGNAGG" in f for f in scenario(aa_remote)), "high ALIGNAGG fraction not reported")

    def cm_local(r, kw):
        if r["design"] == "ndp_cm":
            kw["frac"] = 0.3
    CHECK(any("C4 client-major" in f for f in scenario(cm_local)), "low client-major fraction not reported")

    def bad_checksum(r, kw):
        if r["design"] == "host" and r["variant"] == "dense":
            kw["checksum"] = "123.4"
    CHECK(any("C2 checksums differ" in f for f in scenario(bad_checksum)), "checksum mismatch not reported")

    def broken(r, kw):
        if r["design"] == "ndp_aa":
            kw["affinity"] = "BROKEN"
    CHECK(any("C3" in f for f in scenario(broken)), "affinity BROKEN not reported")

    def no_roi(r, kw):
        if r["design"] == "host_pref":
            kw["roi"] = False
    CHECK(any("C1" in f for f in scenario(no_roi)), "unfinished ROI not reported")

    def host_counts(r, kw):
        if r["design"] == "host":
            kw["frac"] = 0.4
    CHECK(any("C5" in f for f in scenario(host_counts)), "host vault counts not reported")

    def missing(r, kw):
        if r["design"] == "ndp_cm":
            kw["frac"] = None
    CHECK(any("C4 no remote" in f for f in scenario(missing)), "missing stats not reported")

    CHECK(abs(chk.expected_aa_fraction(4) - 0.875) < 1e-12 and chk.expected_aa_fraction(64) == 0.0,
          "expected ALIGNAGG fraction formula")


def main():
    tmp = tempfile.mkdtemp(prefix="alignagg_step5_")
    try:
        rows = test_full_matrix(tmp)
        test_placeholders_and_settings(rows)
        test_commands(rows)
        test_footprint()
        test_options(tempfile.mkdtemp(dir=tmp))
        test_checker(tempfile.mkdtemp(dir=tmp))
    finally:
        shutil.rmtree(tmp)
    print("\n%d checks passed, %d failed" % (PASS[0], FAIL[0]))
    print("STEP 5 TESTS PASSED" if FAIL[0] == 0 else "STEP 5 TESTS FAILED")
    return 0 if FAIL[0] == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
```

### Step 5 unit tests

| Test | What it checks |
|---|---|
| T1 matrix | the default options give 576 configs; run list in manifest order; config and stats paths unique; stats folders created |
| T2 settings | in every config: no placeholder left; `cores` and per-core `caches` equal the core count; `pimMode` true only for NDP; `networkOverhead = true` only for NDP; prefetcher only in `host_pref`; instruction limits raised; stats path written; braces balanced; HMC memory by default |
| T3 commands | every command is `fedavg CORES LAYOUT d K AFFINITY VARIANT PARAM` with the right values for the design, model and variant |
| T4 footprint | the estimate equals `fedavg`'s formula (dense d = 1M, K = 8 gives exactly the 36052992 bytes `fedavg` printed) |
| T5 options | `--host-mem ddr4` changes host configs only; `--no-network-overhead`; `--max-gb 4` keeps ResNet-50 K = 8 (0.9 GB) and skips K = 128 (13 GB); 48 cores and unknown models are rejected; `--repo-path /DAMOV` gives relative run-list paths, `/DAMOV/...` commands and no host path in any config |
| T6 checker | on fabricated results: correct runs pass; it reports a high ALIGNAGG fraction, a low client-major fraction, differing checksums, `affinity: BROKEN`, an unfinished ROI, host runs that count vault accesses, and missing stats |

The runner was tested with a fake ZSim that runs the real `fedavg`: 24 configs run with 2
jobs; a second run skips all 24; a crashing run is reported, exits non-zero, and the
checker flags it (C1, C2). Also tested the host/container split: configs generated with
`--repo-path` pointing at a second path to the repo, run from that path, checked from the first:
8/8 done, check PASSED. Found and fixed: the failure message lost the log's folder in
parallel workers.

### How to run Step 5

Python runs **on the host** (ssh shell); ZSim runs **in the container**. Both see the same
files (`/home/neardata_fedavg/DAMOV` on the host is `/DAMOV` in the container).

**5a. Unit tests** (host):

```bash
cd /home/neardata_fedavg/DAMOV/simulator && python3 tests/alignagg/test_step5_configs.py
```

Pass condition: `31 checks passed, 0 failed` and `STEP 5 TESTS PASSED`. (If the host has
only `python`, use it; the scripts work with 2.7 too.)

**5b. A real mini-sweep:** tiny model, K = 8, dense, 4 and 32 cores, all four designs (8
simulations).

Generate (host). `--repo-path /DAMOV` makes the commands use the container's path:

```bash
cd /home/neardata_fedavg/DAMOV/simulator && python3 scripts/alignagg_configs.py --tag smoke5 --models tiny --clients 8 --variants dense --cores 4,32 --repo-path /DAMOV
```

It prints `commands use: /DAMOV/workloads/fedavg/fedavg`. Ignore a warning that the binary
does not exist if it was only built in the container.

Run (container):

```bash
docker exec -it damov_neardata_fedavg bash -c "cd /DAMOV/simulator && bash scripts/alignagg_run.sh config_files/smoke5/runlist.txt"
```

Fix ownership, then check (host):

```bash
sudo chown -R neardata_fedavg:"$(id -gn neardata_fedavg)" /home/neardata_fedavg/DAMOV
```

```bash
cd /home/neardata_fedavg/DAMOV/simulator && python3 tests/alignagg/check_step5.py config_files/smoke5/manifest.csv
```

Pass condition: `STEP 5 RUN CHECK PASSED`. Expected remote fractions: `ndp_cm` ≈ 0.97 at both
core counts; `ndp_aa` ≈ 0.875 at 4 cores and ≈ 0 at 32 cores. All 8 checksums equal.

### Decision needed: host memory

The paper's Table I says the host uses DDR4-2400; DAMOV's host templates use the same
HMC memory as the NDP side (reached through HMC links). The generator supports both
(`--host-mem hmc|ddr4`, default `hmc`). The choice changes the host baselines and must
match what Table I says; it is made before the sweep (Step 7).

### Notes

- `alignagg_run.sh` runs one simulation at a time by default. Each ZSim instance reserves
  `gmMBytes` = 8 GB of shared memory plus the program's footprint, so only raise `JOBS` if
  the machine has the memory.
- A finished run leaves `<stats>.done` and is skipped when the run list is started again,
  so a long sweep can be resumed. Delete the `.done` file to rerun one.
