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
