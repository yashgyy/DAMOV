/*
 * test_cmv.c: unit tests for LAYOUT_CM_VAULT (client-major buffers walked with
 * the ALIGNAGG traversal; review baseline). Build and run: make testcmv
 */
#include <math.h>

/* Record which slot aggregated each block, and how many times. */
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

/* C1: with 8 KB-aligned, padded client buffers, every client's block b is in
 *     vault b % P (this is why the client-major baseline is already vault-aligned). */
static void test_cm_vault_locality(void) {
    printf("C1 client-major operands are vault-aligned\n");
    size_t ds[] = {1000, 65536, 1000000};
    size_t Ks[] = {1, 8, 32, 128};
    for (size_t i = 0; i < 3; i++)
        for (size_t j = 0; j < 4; j++) {
            size_t nblk = padded_blocks(ds[i]), dp = nblk * BLOCK_W, bad = 0;
            for (size_t k = 0; k < Ks[j]; k++)
                for (size_t b = 0; b < nblk; b++)
                    if (vault_of(block_off(b, k, Ks[j], dp, LAYOUT_CM_VAULT) * sizeof(float)) != b % P) bad++;
            CHECK(bad == 0, "d=%zu K=%zu: %zu operand blocks outside vault b %% P", ds[i], Ks[j], bad);
        }
}

/* C2: each block is aggregated exactly once, by a slot that serves its vault. */
static void test_traversal(void) {
    printf("C2 traversal: every block once, by a slot of its vault\n");
    int Ts[] = {1, 4, 16, 32, 64};
    size_t d = 200000, K = 4, nblk = padded_blocks(d), dp = nblk * BLOCK_W;
    float *U = xalloc(K * dp * sizeof(float)), *w = xalloc(dp * sizeof(float));
    float *alpha = malloc(K * sizeof(float));
    make_alpha(alpha, K);
    fedavg_place(U, K, nblk, dp, LAYOUT_CM_VAULT);
    g_owner = calloc(nblk, sizeof(int)); g_count = calloc(nblk, sizeof(int));
    for (int i = 0; i < 5; i++) {
        int T = Ts[i];
        memset(g_count, 0, nblk * sizeof(int));
        fedavg_aggregate_ex(w, U, alpha, K, nblk, dp, T, LAYOUT_CM_VAULT, AFFINITY_THREAD_ID, NULL, NULL);
        size_t twice = 0, wrong = 0;
        for (size_t b = 0; b < nblk; b++) {
            if (g_count[b] != 1) twice++;
            int s = g_owner[b];
            int ok = (T >= P) ? ((size_t)(s % P) == b % P) : ((b % P) % (size_t)T == (size_t)s);
            if (!ok) wrong++;
        }
        CHECK(twice == 0, "T=%d: %zu blocks not aggregated exactly once", T, twice);
        CHECK(wrong == 0, "T=%d: %zu blocks aggregated by a slot of another vault", T, wrong);
    }
    free(U); free(w); free(alpha); free(g_owner); free(g_count);
}

/* C3: the result equals client-major's bit for bit (same per-index summation order). */
static void test_result(void) {
    printf("C3 result equals client-major\n");
    int Ts[] = {1, 4, 16, 64};
    size_t d = 300001, K = 8, nblk = padded_blocks(d), dp = nblk * BLOCK_W;
    float *U0 = xalloc(K * dp * sizeof(float)), *U2 = xalloc(K * dp * sizeof(float));
    float *w0 = xalloc(dp * sizeof(float)), *w2 = xalloc(dp * sizeof(float));
    float *alpha = malloc(K * sizeof(float));
    make_alpha(alpha, K);
    fedavg_place(U0, K, nblk, dp, LAYOUT_CLIENT_MAJOR);
    fedavg_place(U2, K, nblk, dp, LAYOUT_CM_VAULT);
    CHECK(memcmp(U0, U2, K * dp * sizeof(float)) == 0, "placement differs from client-major");
    g_owner = calloc(nblk, sizeof(int)); g_count = calloc(nblk, sizeof(int));
    for (int i = 0; i < 4; i++) {
        memset(w0, 0, dp * sizeof(float)); memset(w2, 0, dp * sizeof(float));
        fedavg_aggregate_ex(w0, U0, alpha, K, nblk, dp, Ts[i], LAYOUT_CLIENT_MAJOR, AFFINITY_THREAD_ID, NULL, NULL);
        fedavg_aggregate_ex(w2, U2, alpha, K, nblk, dp, Ts[i], LAYOUT_CM_VAULT, AFFINITY_THREAD_ID, NULL, NULL);
        CHECK(memcmp(w0, w2, dp * sizeof(float)) == 0, "T=%d: result differs from client-major", Ts[i]);
    }
    free(U0); free(U2); free(w0); free(w2); free(alpha); free(g_owner); free(g_count);
}

int main(void) {
    test_cm_vault_locality();
    test_traversal();
    test_result();
    printf("%d checks, %d failed\n", g_pass + g_fail, g_fail);
    return g_fail != 0;
}
