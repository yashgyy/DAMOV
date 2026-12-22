/*
 * maskbench.c: go/no-go measurement for the HPDC plan (hpdc/NOVELTY.md section 10).
 *
 * Measures, on the host CPU, the two server-side costs of one secure-aggregation round:
 *   1. mask regeneration and removal: for each of K clients, expand a PRG (AES-128-CTR or
 *      ChaCha20, OpenSSL EVP, so AES-NI / AVX2 / AVX-512 code paths) over d words and
 *      subtract it from the accumulator (acc -= mask, mod 2^32), streamed in L2-sized chunks;
 *   2. the plain aggregation pass: acc += update_k for K clients, 32-bit and 16-bit integers.
 * Also reports raw keystream throughput (no memory traffic) in cycles/byte.
 *
 * Usage: maskbench <d> <K> <threads> <GHz>
 *   e.g. maskbench 11689512 32 4 2.8   (ResNet-18, K = 32)
 * Self-check: the accumulator checksum after unmasking must not depend on the thread count
 * (counter splitting is correct) and AES/ChaCha keystreams are checked against a 1-thread run.
 */
#define _GNU_SOURCE
#include <openssl/evp.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define CHUNK_WORDS 16384 /* 64 kB keystream chunk, stays in L2 */
#define NUPD 128          /* one update buffer per client (K <= 128), so the add pass streams from DRAM */

enum { PRG_AES = 0, PRG_CHACHA = 1 };

static size_t D;
static int K, T;

static double now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

/* Fill buf with nwords keystream words of client k, starting at word w0 of its stream. */
static void keystream(EVP_CIPHER_CTX *c, int prg, int k, size_t w0, uint32_t *buf, size_t nwords) {
    unsigned char key[32] = {0}, iv[16] = {0};
    static const unsigned char zero[CHUNK_WORDS * 4];
    int outl;
    memcpy(key, &k, sizeof k); /* per-client seed (stands in for the reconstructed b_k) */
    if (prg == PRG_AES) {
        uint64_t blk = (uint64_t)w0 / 4; /* 16-byte blocks; w0 is a multiple of 4 */
        for (int i = 0; i < 8; i++) iv[15 - i] = (unsigned char)(blk >> (8 * i));
        EVP_EncryptInit_ex(c, EVP_aes_128_ctr(), NULL, key, iv);
    } else {
        uint32_t blk = (uint32_t)(w0 / 16); /* 64-byte blocks; w0 is a multiple of 16 */
        memcpy(iv, &blk, 4);                /* little-endian block counter, then 12-byte nonce */
        EVP_EncryptInit_ex(c, EVP_chacha20(), NULL, key, iv);
    }
    EVP_EncryptUpdate(c, (unsigned char *)buf, &outl, zero, (int)(nwords * 4));
}

typedef struct {
    int id, prg, mode;
    uint32_t *acc;
    uint32_t **upd32;
    uint16_t *acc16, **upd16;
    double raw_bytes;
} arg_t;

enum { MODE_UNMASK, MODE_RAW, MODE_ADD32, MODE_ADD16, MODE_INIT };

static void *worker(void *p) {
    arg_t *a = p;
    cpu_set_t cs; /* pin thread i to CPU i, so its first-touched memory stays on its NUMA node */
    CPU_ZERO(&cs);
    CPU_SET(a->id % (int)sysconf(_SC_NPROCESSORS_ONLN), &cs);
    pthread_setaffinity_np(pthread_self(), sizeof cs, &cs);
    size_t per = (D + T - 1) / T;
    per = (per + CHUNK_WORDS - 1) / CHUNK_WORDS * CHUNK_WORDS; /* chunk-aligned ranges */
    size_t lo = (size_t)a->id * per, hi = lo + per < D ? lo + per : D;
    if (lo >= D) return NULL;
    if (a->mode == MODE_INIT) { /* parallel first touch: each thread's range lands on its node */
        for (size_t j = lo; j < hi; j++) { a->acc[j] = 0; a->acc16[j] = 0; }
        for (int k = 0; k < K; k++)
            for (size_t j = lo; j < hi; j++) {
                a->upd32[k][j] = (uint32_t)(j * 2654435761u + k);
                a->upd16[k][j] = (uint16_t)a->upd32[k][j];
            }
        return NULL;
    }
    if (a->mode == MODE_ADD32) { /* chunk-outer: accumulator read and written once */
        for (size_t j0 = lo; j0 < hi; j0 += CHUNK_WORDS) {
            size_t j1 = j0 + CHUNK_WORDS < hi ? j0 + CHUNK_WORDS : hi;
            for (int k = 0; k < K; k++) {
                const uint32_t *u = a->upd32[k % NUPD];
                for (size_t j = j0; j < j1; j++) a->acc[j] += u[j];
            }
        }
        return NULL;
    }
    if (a->mode == MODE_ADD16) {
        for (size_t j0 = lo; j0 < hi; j0 += CHUNK_WORDS) {
            size_t j1 = j0 + CHUNK_WORDS < hi ? j0 + CHUNK_WORDS : hi;
            for (int k = 0; k < K; k++) {
                const uint16_t *u = a->upd16[k % NUPD];
                for (size_t j = j0; j < j1; j++) a->acc16[j] += u[j];
            }
        }
        return NULL;
    }
    EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
    uint32_t *buf = aligned_alloc(64, CHUNK_WORDS * 4);
    /* chunk-outer, client-inner: the accumulator chunk stays in L2 (best host loop order) */
    for (size_t j = lo; j < hi; j += CHUNK_WORDS) {
        for (int k = 0; k < K; k++) {
            size_t n = hi - j < CHUNK_WORDS ? hi - j : CHUNK_WORDS;
            size_t nr = (n + 15) / 16 * 16; /* whole cipher blocks */
            keystream(c, a->prg, k, j, buf, nr);
            if (a->mode == MODE_UNMASK)
                for (size_t i = 0; i < n; i++) a->acc[j + i] -= buf[i];
            else
                a->raw_bytes += nr * 4.0;
        }
    }
    free(buf);
    EVP_CIPHER_CTX_free(c);
    return NULL;
}

static double run(int prg, int mode, uint32_t *acc, uint32_t **u32, uint16_t *acc16, uint16_t **u16, int threads) {
    int saveT = T;
    T = threads;
    pthread_t th[256];
    arg_t a[256];
    double t0 = now();
    for (int i = 0; i < T; i++) {
        a[i] = (arg_t){i, prg, mode, acc, u32, acc16, u16, 0};
        pthread_create(&th[i], NULL, worker, &a[i]);
    }
    for (int i = 0; i < T; i++) pthread_join(th[i], NULL);
    double t = now() - t0;
    T = saveT;
    return t;
}

static uint64_t checksum(const uint32_t *x) {
    uint64_t s = 0;
    for (size_t j = 0; j < D; j++) s = s * 1000003u + x[j];
    return s;
}

int main(int argc, char **argv) {
    if (argc != 5) {
        fprintf(stderr, "usage: %s <d> <K> <threads> <GHz>\n", argv[0]);
        return 2;
    }
    D = strtoull(argv[1], NULL, 10);
    K = atoi(argv[2]);
    int threads = atoi(argv[3]);
    double ghz = atof(argv[4]);
    T = threads;
    uint32_t *acc = aligned_alloc(64, (D * 4 + 63) / 64 * 64);
    uint16_t *acc16 = aligned_alloc(64, (D * 2 + 63) / 64 * 64);
    uint32_t *u32[NUPD];
    uint16_t *u16[NUPD];
    if (K > NUPD) { fprintf(stderr, "K > %d\n", NUPD); return 2; }
    for (int i = 0; i < K; i++) {
        u32[i] = aligned_alloc(64, (D * 4 + 63) / 64 * 64);
        u16[i] = aligned_alloc(64, (D * 2 + 63) / 64 * 64);
    }
    run(0, MODE_INIT, acc, u32, acc16, u16, threads); /* NUMA-aware first touch */
    double mask_bytes = (double)K * D * 4;
    printf("d = %zu, K = %d, threads = %d, clock %.2f GHz, mask output %.3f GB\n", D, K, threads, ghz, mask_bytes / 1e9);

    const char *name[2] = {"AES-128-CTR", "ChaCha20"};
    int fail = 0;
    for (int prg = 0; prg < 2; prg++) {
        /* correctness: 1 thread vs threads give the same unmasked accumulator */
        memset(acc, 0, D * 4);
        run(prg, MODE_UNMASK, acc, u32, acc16, u16, 1);
        uint64_t ref = checksum(acc);
        memset(acc, 0, D * 4);
        double t = run(prg, MODE_UNMASK, acc, u32, acc16, u16, threads);
        uint64_t got = checksum(acc);
        if (got != ref) { printf("FAIL: %s checksum differs between 1 and %d threads\n", name[prg], threads); fail = 1; }
        double traw = run(prg, MODE_RAW, acc, u32, acc16, u16, 1);
        double cpb = traw * ghz * 1e9 / mask_bytes;
        printf("%-12s raw keystream, 1 thread: %.2f GB/s, %.2f cycles/byte\n", name[prg], mask_bytes / traw / 1e9, cpb);
        printf("%-12s unmask (expand + subtract), %d threads: %.1f ms, %.2f core-s\n", name[prg], threads, t * 1e3, t * threads);
    }
    memset(acc, 0, D * 4);
    run(0, MODE_ADD32, acc, u32, acc16, u16, threads); /* warm-up, page faults */
    double t32 = run(0, MODE_ADD32, acc, u32, acc16, u16, threads);
    double t16 = run(0, MODE_ADD16, acc, u32, acc16, u16, threads);
    run(0, MODE_ADD16, acc, u32, acc16, u16, threads);
    t16 = run(0, MODE_ADD16, acc, u32, acc16, u16, threads);
    printf("add pass, 32-bit, %d threads: %.1f ms (%.1f GB/s of updates)\n", threads, t32 * 1e3, mask_bytes / t32 / 1e9);
    printf("add pass, 16-bit, %d threads: %.1f ms (%.1f GB/s of updates)\n", threads, t16 * 1e3, mask_bytes / 2 / t16 / 1e9);
    printf(fail ? "MASKBENCH FAILED\n" : "MASKBENCH PASSED (thread-split checksums match)\n");
    return fail;
}
