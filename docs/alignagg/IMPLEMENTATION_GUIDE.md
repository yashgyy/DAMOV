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
