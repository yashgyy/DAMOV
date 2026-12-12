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
