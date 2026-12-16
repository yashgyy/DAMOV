/* Instruction cost of the ALIGNAGG receive-path bucketing vs the aggregation kernel.
 * Bucketing: from a received client-major pair list to per-(unit,row) buckets
 * (count pass + scatter pass), as a receive handler would do. */
#define FEDAVG_NO_MAIN
#define FEDAVG_V2
#include "../fedavg.c"

__attribute__((noinline)) void bucketize(sparse_buckets *sb, const pair_t *cm, size_t m, size_t K, int T) {
    size_t nu = sb->nu;
    for (size_t k = 0; k < K; k++)                         /* pass 1: count */
        for (size_t q = 0; q < m; q++)
            sb->cnt[bucket_of(cm[k * m + q].idx, T) * K + k]++;
    size_t *fill = calloc(nu * K, sizeof(size_t));
    for (size_t k = 0; k < K; k++)                         /* pass 2: scatter */
        for (size_t q = 0; q < m; q++) {
            const pair_t *src = &cm[k * m + q];
            size_t u = bucket_of(src->idx, T);
            *bucket_pair(sb, u, sb->start[u * K + k] + fill[u * K + k]++) = *src;
        }
    free(fill);
}
__attribute__((noinline)) void agg_cm(float *w, const pair_t *cm, const float *a, size_t K, size_t m) {
    fedavg_sparse_ex(w, cm, NULL, a, K, m, 1, LAYOUT_CLIENT_MAJOR, AFFINITY_THREAD_ID, NULL, NULL);
}
__attribute__((noinline)) void agg_aa(float *w, const sparse_buckets *sb, const float *a, size_t K, size_t m) {
    fedavg_sparse_ex(w, NULL, sb, a, K, m, 1, LAYOUT_ALIGNAGG, AFFINITY_THREAD_ID, NULL, NULL);
}
__attribute__((noinline)) void bucketize64(sparse_buckets *sb, const pair_t *cm, size_t m, size_t K) {
    /* T = 64 known: bucket = vault + 32 * (row & 1); one fused pass with precomputed write pointers */
    size_t nu = 64; pair_t **wp = malloc(nu * K * sizeof(pair_t *)); size_t *n = calloc(nu * K, sizeof(size_t));
    for (size_t k = 0; k < K; k++) for (size_t q = 0; q < m; q++) { uint32_t b = cm[k * m + q].idx >> 6; n[(((b & 31) | ((b >> 5 & 1) << 5))) * K + k]++; }
    for (size_t k = 0; k < K; k++) for (size_t q = 0; q < m; q++) { const pair_t *src = &cm[k * m + q]; uint32_t b = src->idx >> 6; size_t u = (b & 31) | ((b >> 5 & 1) << 5); size_t j = n[u * K + k]++; *bucket_pair(sb, u, sb->start[u * K + k] + j) = *src; }
    free(wp); free(n);
}
int main(int argc, char **argv) {
    size_t d = strtoull(argv[1], 0, 10), K = strtoull(argv[2], 0, 10); double pct = atof(argv[3]); int T = 64;
    sparse_gen g = make_sparse_gen(d, pct);
    pair_t *cm = xalloc(K * g.m * sizeof(pair_t)); sparse_place_cm(cm, &g, K);
    sparse_buckets sb; memset(&sb, 0, sizeof sb); sparse_place_alignagg(&sb, &g, K, T);  /* sizes the arena */
    sparse_buckets sb2 = sb;                                 /* same layout, fresh counts */
    sb2.cnt = calloc(sb.nu * K, sizeof(size_t));
    bucketize(&sb2, cm, g.m, K, T); bucketize64(&sb2, cm, g.m, K);
    float *a = malloc(K * sizeof(float)); make_alpha(a, K);
    float *w = xalloc(((d + BLOCK_W * P - 1) / (BLOCK_W * P)) * BLOCK_W * P * sizeof(float));
    agg_cm(w, cm, a, K, g.m); agg_aa(w, &sb, a, K, g.m);
    printf("pairs %zu\n", K * g.m);
    return 0;
}
