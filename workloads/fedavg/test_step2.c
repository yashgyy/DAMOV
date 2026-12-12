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
