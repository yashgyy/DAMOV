/* Per-unit load imbalance of ALIGNAGG sparse buckets under skewed top-k.
 * ResNet-18 parameter tensors (torchvision order, weights and biases incl. BN).
 * Pairs per client m = 1% of d; K = 32 clients; units = 32 vaults x 2 rows (T = 64),
 * as bucket_of(): b = i/64, u = (b % 32) + 32 * ((b / 32) % 2).
 * Skew models (per client, indices chosen without replacement inside a layer):
 *   uniform : layer share ~ size (as in our runs, but random positions)
 *   inv     : layer share ~ 1/sqrt(size) (small layers denser)
 *   hot     : 90% of pairs in 3 random layers, 10% spread ~ size
 *   clust   : as uniform, but inside a layer pairs come in runs of 16 consecutive indices */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
static const long L[] = {9408,64,64,36864,64,64,36864,64,64,36864,64,64,36864,64,64,
 73728,128,128,147456,128,128,8192,128,128,147456,128,128,147456,128,128,
 294912,256,256,589824,256,256,32768,256,256,589824,256,256,589824,256,256,
 1179648,512,512,2359296,512,512,131072,512,512,2359296,512,512,2359296,512,512,512000,1000};
#define NL (sizeof L / sizeof L[0])
static unsigned long long s = 88172645463325252ULL;
static unsigned long long rnd(void) { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; }
int main(void) {
    long off[NL + 1]; off[0] = 0; for (size_t l = 0; l < NL; l++) off[l + 1] = off[l] + L[l];
    long d = off[NL], m = d / 100; int K = 32, NU = 64;
    unsigned char *used = malloc(d);
    const char *names[] = {"uniform", "inv", "hot", "clust"};
    printf("d=%ld params, %zu tensors, m=%ld pairs/client\n", d, NL, m);
    for (int model = 0; model < 4; model++) {
        double cnt[64] = {0};
        for (int k = 0; k < K; k++) {
            memset(used, 0, d);
            double w[NL], tot = 0;
            int h[3] = {(int)(rnd() % NL), (int)(rnd() % NL), (int)(rnd() % NL)};
            for (size_t l = 0; l < NL; l++) {
                w[l] = model == 1 ? sqrt((double)L[l]) : (double)L[l];
                tot += w[l];
            }
            long want[NL]; long assigned = 0;
            for (size_t l = 0; l < NL; l++) {
                double share = w[l] / tot;
                if (model == 2) { share *= 0.1; for (int j = 0; j < 3; j++) if (h[j] == (int)l) share += 0.3; }
                want[l] = (long)(share * m); if (want[l] > L[l]) want[l] = L[l]; assigned += want[l];
            }
            for (size_t l = 0; l < NL; l++)
                for (long q = 0; q < want[l]; ) {
                    long run = model == 3 ? 16 : 1, st = off[l] + (long)(rnd() % L[l]);
                    for (long r = 0; r < run && q < want[l]; r++) {
                        long i = st + r; if (i >= off[l + 1]) break;
                        if (used[i]) continue; used[i] = 1; q++;
                        long b = i / 64; cnt[(b % 32) + 32 * ((b / 32) % 2)]++;
                    }
                }
            (void)assigned;
        }
        double mx = 0, sum = 0; for (int u = 0; u < NU; u++) { sum += cnt[u]; if (cnt[u] > mx) mx = cnt[u]; }
        printf("%-8s pairs=%.0f  max/mean over %d buckets = %.3f\n", names[model], sum, NU, mx / (sum / NU));
    }
    return 0;
}
