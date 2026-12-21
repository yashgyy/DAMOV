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
 *   - sparse: one address computation per 256 B block of pairs (v1: per pair).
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

/* LAYOUT_CM_VAULT: client-major buffers (8 KB-aligned and padded, so block b of
 * every client is already in vault b % P) walked with the ALIGNAGG traversal. It
 * separates the work assignment from Eq. 2. Dense only. */
/* LAYOUT_CMV_ODD: as LAYOUT_CM_VAULT, but the client stride is an odd number of
 * 8 KB slots, so the K copies of a block rotate over all banks of their vault. */
enum { LAYOUT_CLIENT_MAJOR = 0, LAYOUT_ALIGNAGG = 1, LAYOUT_CM_VAULT = 2, LAYOUT_CMV_ODD = 3 };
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

/* -DFEDAVG_ARRIVE (binary fedavg_arrive): after a block of client k is read, the
 * next round's block is written in its place. Every word is then written once
 * and read once, as when the NIC writes arriving updates into the same memory.
 * The writes come after the reads, so this round's result is unchanged. */
static inline void agg_block_arrive(float *restrict dst, float *U,
                                    const float *restrict alpha, size_t b,
                                    size_t K, size_t dp, int layout) {
    float acc[BLOCK_W];
    for (size_t j = 0; j < BLOCK_W; j++) acc[j] = 0.0f;
    for (size_t k = 0; k < K; k++) {
        float *src = U + block_off(b, k, K, dp, layout);
        const float a = alpha[k];
        for (size_t j = 0; j < BLOCK_W; j++) {
            float v = src[j];
            acc[j] += a * v;
            src[j] = v + 1.0f;
        }
    }
    for (size_t j = 0; j < BLOCK_W; j++) dst[j] = acc[j];
}
#ifdef FEDAVG_ARRIVE
#define AGG_BLOCK(dst, U, alpha, b, K, dp, layout) \
    agg_block_arrive(dst, (float *)(U), alpha, b, K, dp, layout)
#else
#define AGG_BLOCK agg_block
#endif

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
            AGG_BLOCK(w + b * BLOCK_W, U, alpha, b, K, dp, layout);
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
                    AGG_BLOCK(w + b * BLOCK_W, U, alpha, b, K, dp, layout);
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
            /* Buckets in order (9d A/B: interleaving them gave no gain). */
            for (size_t u = (size_t)s; u < nu; u += step)
                for (size_t k = 0; k < K; k++) {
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
                }
            alignagg_slot_end(t, affinity, core_end);
        }
    }
}

#ifndef FEDAVG_NO_MAIN
int main(int argc, char **argv) {
    if (argc < 5) {
        fprintf(stderr, "usage: %s THREADS LAYOUT(0=client-major,1=alignagg,2=cm-vault) D K "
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
    if (layout < LAYOUT_CLIENT_MAJOR || layout > LAYOUT_CMV_ODD ||
        (layout >= LAYOUT_CM_VAULT && variant != VARIANT_DENSE)) {
        fprintf(stderr, "LAYOUT must be 0, 1, 2 or 3 (2 and 3 only with the dense variant)\n");
        return 1;
    }

    size_t nblk = padded_blocks(d);
    size_t dp   = nblk * BLOCK_W;
    if (layout == LAYOUT_CMV_ODD && (nblk / P) % 2 == 0) dp += P * BLOCK_W;  /* odd slot stride */
    omp_set_num_threads(T);
    static const char *vname[] = {"dense", "fold", "sparse"};
    printf("fedavg: layout=%s variant=%s T=%d d=%zu (padded %zu) K=%zu affinity=%s\n",
           layout == LAYOUT_ALIGNAGG ? "alignagg" :
           layout == LAYOUT_CM_VAULT ? "cm-vault" :
           layout == LAYOUT_CMV_ODD ? "cm-vault-odd" : "client-major", vname[variant],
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

    /* Affinity report (not measured). ALIGNAGG and cm-vault depend on it. */
    if (layout != LAYOUT_CLIENT_MAJOR) {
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
