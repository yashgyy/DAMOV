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
