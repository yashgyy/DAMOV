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
