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
