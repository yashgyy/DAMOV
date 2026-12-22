/*
 * pud_model.c: timing and energy model of one secure-aggregation round computed inside DRAM
 * (HPDC plan, Step 19b). Every constant comes from docs/alignagg/hpdc/PARAMS.md.
 *
 * Work per lane group (one row of L lanes in one subarray of one bank), per round:
 *   - first surviving update: cloned into the accumulator (R RowClone-FPM copies = R AAP);
 *   - S - 1 further updates: one R-bit add each (5R + 2 AAP, 3R AP: SIMDRAM, 8R + 2);
 *   - mask removal: E = S + D x S PRG expansions (self masks of survivors, pair masks of dropped
 *     clients); each costs PRG work on 32-bit words (shared by floor(32 / R) parameters) and one
 *     R-bit subtract (an add plus R AAP for the NOT);
 *   - misplaced arrival (copy mode only): every arriving row copied into its subarray first.
 *   - spread P (masks only): masks can be generated in any bank, so P banks share a group's mask
 *     work; P - 1 partial sums are copied home (RowClone-PSM) and added. Updates cannot move.
 * Scheduling, per rank of one sub-channel (RS): groups are spread round-robin over RSs, then over
 * banks; a bank works on one group at a time; activations are limited by tFAW (4 per window).
 *   time_RS = max(groups per bank x t_group, groups x ACT_group x w_tra x tFAW / 4)
 * Round compute time = time of the busiest RS / (1 - tRFC / tREFI).
 *
 * Usage: pud_model test            run the unit tests (hand-computed cases)
 *        pud_model                 print the Step 19c tables
 *        pud_model <d> <K> <D> <R> <lanes> <prg> <place> [P]   (P = 0: auto, from idle banks)
 *            prg: none | chacha8 | chacha20;  place: aligned | psm | lisa
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    /* DRAM organisation (PARAMS.md section 1) */
    int channels, subch, ranks, banks;
    double lanes; /* bits per row of one rank of one sub-channel */
    /* timings, ns (sections 1-3) */
    double t_aap, t_ap, t_faw, t_rfc, t_refi;
    double t_psm_4k, t_lisa; /* per row copy: PSM per 4 KB, LISA per row */
    double w_tra;            /* weight of an activation against tFAW (1 = count commands) */
    /* energy, nJ per AAP/AP on a 65,536-lane row; per 4 KB PSM copy (section 4) */
    double e_op, e_psm_4k;
    /* interface */
    double socket_gbs, net_gbps;
} hw_t;

typedef struct {
    double d;  /* parameters (the checksum coordinate is added inside) */
    int K, D;  /* clients, dropped clients */
    int R;     /* modulus bits */
    int prg;   /* 0 none, 8 ChaCha8, 20 ChaCha20 */
    int place; /* 0 aligned, 1 PSM copies, 2 LISA copies */
    int spread; /* banks sharing a group's mask work: 0 or 1 = none, -1 = auto */
} work_t;

typedef struct {
    double groups, aap, ap, acts, t_group;   /* per lane group (t_group: its home bank) */
    int P;                                   /* banks per group used for masks */
    double t_bank, t_faw_bound, t_compute;   /* ns */
    double t_arrival, t_network, t_hostpass; /* ns */
    double energy_mj;
    int faw_bound; /* 1 if tFAW, not bank time, sets the round time */
} res_t;

static hw_t ddr5_default(void) {
    hw_t h = {12, 2, 2, 32, 65536, 52, 48, 13.312, 295, 3900, 551, 122, 1.0, 3.4, 1125, 460.8, 400};
    return h;
}

/* PRG cost per 32-bit output word, in ops: adds and xors (rotations free in bit planes),
   plus R copies of state rows per word (constants and counters via RowClone, PARAMS.md). */
static void prg_ops(int prg, double *adds, double *xors) {
    if (prg == 8) { *adds = 9; *xors = 8; }        /* 8 rounds: (128 + 16) adds, 128 xors / 16 words */
    else if (prg == 20) { *adds = 21; *xors = 20; } /* 20 rounds: (320 + 16) adds, 320 xors / 16 words */
    else { *adds = 0; *xors = 0; }
}

static res_t model(const hw_t *h, const work_t *w);

/* auto spread: the smallest P whose time is within 5% of the fastest P in 1..16 (more banks
   than that only add the energy of copying partial sums home) */
static res_t model_auto(const hw_t *h, const work_t *w) {
    res_t best[17];
    double tmin = 1e300;
    for (int P = 1; P <= 16; P++) {
        work_t v = *w;
        v.spread = P;
        best[P] = model(h, &v);
        if (best[P].t_compute < tmin) tmin = best[P].t_compute;
    }
    for (int P = 1; P <= 16; P++)
        if (best[P].t_compute <= 1.05 * tmin) return best[P];
    return best[16];
}

static res_t model(const hw_t *h, const work_t *w) {
    if (w->spread < 0) return model_auto(h, w);
    res_t r;
    memset(&r, 0, sizeof r);
    int S = w->K - w->D;
    double R = w->R;
    r.groups = ceil((w->d + 1) / h->lanes); /* + 1: checksum coordinate */
    /* one R-bit add: 5R + 2 AAP, 3R AP */
    double add_aap = 5 * R + 2, add_ap = 3 * R;
    double aap = R;                                  /* clone of the first update */
    double ap = 0;
    aap += (S - 1) * add_aap;
    ap += (S - 1) * add_ap;
    double p_aap = 0, p_ap = 0;                      /* mask work, can be spread */
    double E = w->prg ? (double)S + (double)w->D * S : 0;
    if (E > 0) {
        double pa, px;
        prg_ops(w->prg, &pa, &px);
        double share = floor(32.0 / R);                                  /* parameters per PRG word */
        double word_aap = pa * (5 * 32 + 2) + px * 32 * 5 + 32;           /* adds, xors (5 AAP/bit), state copies */
        double word_ap = pa * 3 * 32 + px * 32 * 2;                      /* adds (3 AP/bit), xors (2 AP/bit) */
        p_aap = E * (word_aap / share + add_aap + R);                    /* + subtract: add + NOT */
        p_ap = E * (word_ap / share + add_ap);
    }
    double copy_ns = 0, copy_acts = 0, copy_mj = 0;
    if (w->place) { /* every arriving row of every survivor is in the wrong subarray */
        double rows = (double)S * R;
        double row_kb = h->lanes / 8 / 1024;
        if (w->place == 1) { copy_ns = rows * h->t_psm_4k * row_kb / 4; copy_mj = rows * h->e_psm_4k * row_kb / 4 * 1e-6; }
        else { copy_ns = rows * h->t_lisa; copy_mj = rows * h->e_op * 2 * 1e-6; }
        copy_acts = rows * 2;
    }
    double rs = (double)h->channels * h->subch * h->ranks;
    int P = w->spread > 1 ? w->spread : 1;
    if (p_aap == 0) P = 1;
    r.P = P;
    double row_kb = h->lanes / 8 / 1024;
    double c_aap = (P - 1) * add_aap, c_ap = (P - 1) * add_ap;   /* add the P - 1 partial sums */
    double c_ns = (P - 1) * R * h->t_psm_4k * row_kb / 4;          /* move them home (PSM) */
    copy_acts += (P - 1) * R * 2;
    copy_mj += (P - 1) * R * h->e_psm_4k * row_kb / 4 * 1e-6;
    r.aap = aap + p_aap + c_aap;
    r.ap = ap + p_ap + c_ap;
    r.acts = 2 * r.aap + r.ap + copy_acts;
    r.t_group = (aap + p_aap / P + c_aap) * h->t_aap + (ap + p_ap / P + c_ap) * h->t_ap + copy_ns + c_ns;
    double u_rs = ceil(r.groups * P / rs);          /* bank-units per RS */
    double u_bank = ceil(u_rs / h->banks);
    r.t_bank = u_bank * r.t_group;
    r.t_faw_bound = u_rs * (r.acts / P) * h->w_tra * h->t_faw / 4;
    r.faw_bound = r.t_faw_bound > r.t_bank;
    double t = r.faw_bound ? r.t_faw_bound : r.t_bank;
    r.t_compute = t / (1 - h->t_rfc / h->t_refi);
    double bytes_in = (double)S * (w->d + 1) * R / 8;
    r.t_arrival = bytes_in / h->socket_gbs;          /* GB/s = bytes/ns */
    r.t_network = bytes_in * 8 / h->net_gbps;        /* Gb/s = bits/ns */
    r.t_hostpass = (w->d + 1) * R / 8 / h->socket_gbs; /* read result once: checksum + scale */
    double row_scale = h->lanes / 65536;
    r.energy_mj = r.groups * ((r.aap + r.ap) * h->e_op * row_scale * 1e-6 + copy_mj);
    return r;
}

static int fails, checks;
static void expect(const char *what, double got, double want) {
    checks++;
    if (fabs(got - want) > 1e-6 * fabs(want) + 1e-9) {
        fails++;
        printf("FAIL %s: got %.6f, want %.6f\n", what, got, want);
    }
}

static int run_tests(void) {
    hw_t h = ddr5_default();
    /* T1: one group, K = 2, no masks, R = 32: clone (32 AAP) + one add (162 AAP, 96 AP) */
    work_t w = {1000, 2, 0, 32, 0, 0, 1};
    res_t r = model(&h, &w);
    expect("T1 groups", r.groups, 1);
    expect("T1 AAP", r.aap, 194);
    expect("T1 AP", r.ap, 96);
    expect("T1 ACT", r.acts, 484);
    expect("T1 t_group ns", r.t_group, 194 * 52 + 96 * 48); /* 14,696 */
    expect("T1 not tFAW-bound", r.faw_bound, 0);
    expect("T1 compute ns", r.t_compute, 14696 / (1 - 295.0 / 3900));
    /* T2: group count with the checksum coordinate: d = 65,535 -> 1 group, 65,536 -> 2 */
    w.d = 65535; expect("T2 groups 65535", model(&h, &w).groups, 1);
    w.d = 65536; expect("T2 groups 65536", model(&h, &w).groups, 2);
    /* T3: one RS, 32 banks, 32 groups: tFAW bound = 32 x 484 x 13.312 / 4 = 51,544.06 ns */
    hw_t h1 = h; h1.channels = 1; h1.subch = 1; h1.ranks = 1;
    w.d = 32.0 * 65536 - 1;
    r = model(&h1, &w);
    expect("T3 groups", r.groups, 32);
    expect("T3 tFAW bound ns", r.t_faw_bound, 32 * 484 * 13.312 / 4);
    expect("T3 is tFAW-bound", r.faw_bound, 1);
    /* T4: one RS, 1 bank, 2 groups: banks serialise, 2 x 14,696 ns > tFAW bound */
    hw_t h2 = h1; h2.banks = 1;
    w.d = 2.0 * 65536 - 1;
    r = model(&h2, &w);
    expect("T4 bank time ns", r.t_bank, 2 * 14696);
    expect("T4 not tFAW-bound", r.faw_bound, 0);
    /* T5: ChaCha8, K = 2, D = 0, R = 32: E = 2 expansions; per word 9 adds, 8 xors, 32 copies */
    w = (work_t){1000, 2, 0, 32, 8, 0, 1};
    r = model(&h, &w);
    double word_aap = 9 * 162 + 8 * 160 + 32, word_ap = 9 * 96 + 8 * 64;
    expect("T5 AAP", r.aap, 194 + 2 * (word_aap + 162 + 32));
    expect("T5 AP", r.ap, 96 + 2 * (word_ap + 96));
    /* T6: R = 16 packs 2 parameters per PRG word: PRG part halves */
    w.R = 16;
    r = model(&h, &w);
    expect("T6 AAP", r.aap, 16 + (5 * 16 + 2) + 2 * (word_aap / 2 + (5 * 16 + 2) + 16));
    /* T7: dropouts: K = 4, D = 1 -> S = 3 survivors, E = 3 + 1 x 3 = 6 expansions */
    w = (work_t){1000, 4, 1, 32, 8, 0, 1};
    r = model(&h, &w);
    expect("T7 AAP", r.aap, 32 + 2 * 162 + 6 * (word_aap + 162 + 32));
    /* T8: PSM placement adds S x R row copies of 8 KB = 2 x 551 ns each; K = 2, R = 32 */
    w = (work_t){1000, 2, 0, 32, 0, 1, 1};
    r = model(&h, &w);
    expect("T8 t_group ns", r.t_group, 14696 + 2 * 32 * 551 * 2);
    expect("T8 ACT", r.acts, 484 + 2 * 32 * 2);
    /* T9: energy: (AAP + AP) x 3.4 nJ x groups; T1 setup -> 290 x 3.4 nJ = 986 nJ */
    w = (work_t){1000, 2, 0, 32, 0, 0, 1};
    expect("T9 energy mJ", model(&h, &w).energy_mj, 290 * 3.4e-6);
    /* T10: arrival and network time: 2 survivors x 1001 words x 4 B = 8008 B */
    r = model(&h, &w);
    expect("T10 network ns", r.t_network, 8008 * 8 / 400.0);
    expect("T10 arrival ns", r.t_arrival, 8008 / 460.8);
    /* T11: spread P = 2, K = 2, ChaCha8, R = 32, one group: home does clone + add + half the masks
       + one partial add; plus 32 PSM row copies of 8 KB (2 x 551 ns each) */
    w = (work_t){1000, 2, 0, 32, 8, 0, 2};
    r = model(&h, &w);
    expect("T11 P", r.P, 2);
    expect("T11 t_group ns", r.t_group, (194 + 5928 / 2 + 162) * 52.0 + (96 + 2944 / 2 + 96) * 48.0 + 32 * 1102);
    expect("T11 ACT", r.acts, 2 * (194 + 5928 + 162) + (96 + 2944 + 96) + 64);
    /* T12: auto spread picks the smallest P within 5% of the fastest: check against a scan */
    w = (work_t){11689512, 32, 0, 32, 8, 0, -1};
    res_t ra = model(&h, &w);
    double tmin = 1e300;
    for (int P = 1; P <= 16; P++) { work_t v = w; v.spread = P; double t = model(&h, &v).t_compute; if (t < tmin) tmin = t; }
    expect("T12 auto within 5%", ra.t_compute <= 1.05 * tmin, 1);
    work_t v = w; v.spread = ra.P - 1;
    expect("T12 auto is smallest", ra.P == 1 || model(&h, &v).t_compute > 1.05 * tmin, 1);
    printf("%d checks, %d failed\n", checks, fails);
    printf(fails ? "PUD MODEL TESTS FAILED\n" : "PUD MODEL TESTS PASSED\n");
    return fails != 0;
}

static void row(const char *name, const hw_t *h, work_t w) {
    res_t r = model(h, &w);
    printf("%-12s K=%3d D=%d R=%2d prg=%-2d %-7s P=%2d groups=%4.0f compute=%7.3f ms%s network=%6.2f ms "
           "hostpass=%5.3f ms energy=%7.2f mJ\n",
           name, w.K, w.D, w.R, w.prg, w.place == 0 ? "aligned" : w.place == 1 ? "psm" : "lisa", r.P, r.groups,
           r.t_compute * 1e-6, r.faw_bound ? " (tFAW)" : "       ", r.t_network * 1e-6, r.t_hostpass * 1e-6,
           r.energy_mj);
}

int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "test")) return run_tests();
    hw_t h = ddr5_default();
    if (argc == 8 || argc == 9) {
        work_t w = {atof(argv[1]), atoi(argv[2]), atoi(argv[3]), atoi(argv[4]), 0, 0, argc == 9 ? atoi(argv[8]) : 1};
        if (w.spread == 0) w.spread = -1;
        h.lanes = atof(argv[5]);
        w.prg = !strcmp(argv[6], "chacha8") ? 8 : !strcmp(argv[6], "chacha20") ? 20 : 0;
        w.place = !strcmp(argv[7], "psm") ? 1 : !strcmp(argv[7], "lisa") ? 2 : 0;
        row("custom", &h, w);
        return 0;
    }
    const char *mn[3] = {"MobileNetV2", "ResNet-18", "ResNet-50"};
    double md[3] = {3504872, 11689512, 25557032};
    printf("DDR5-4800, 12 ch x 2 sub-ch x 2 ranks x 32 banks, 65,536 lanes (x4 DIMMs)\n");
    printf("-- adds only (no masks), aligned arrival, K = 32 --\n");
    for (int m = 0; m < 3; m++) row(mn[m], &h, (work_t){md[m], 32, 0, 32, 0, 0, 1});
    printf("-- full SecAgg round: adds + self masks (ChaCha8), aligned, K = 32 --\n");
    for (int m = 0; m < 3; m++) row(mn[m], &h, (work_t){md[m], 32, 0, 32, 8, 0, 1});
    printf("-- ResNet-18, K = 32: PRG, modulus, dropouts, placement --\n");
    row(mn[1], &h, (work_t){md[1], 32, 0, 32, 20, 0, 1});
    row(mn[1], &h, (work_t){md[1], 32, 0, 16, 8, 0, 1});
    row(mn[1], &h, (work_t){md[1], 32, 0, 13, 8, 0, 1});
    row(mn[1], &h, (work_t){md[1], 32, 1, 32, 8, 0, 1});
    row(mn[1], &h, (work_t){md[1], 32, 0, 32, 0, 1, 1});
    row(mn[1], &h, (work_t){md[1], 32, 0, 32, 0, 2, 1});
    printf("-- mask work spread over idle banks (auto P), K = 32, ChaCha8 --\n");
    for (int m = 0; m < 3; m++) row(mn[m], &h, (work_t){md[m], 32, 0, 32, 8, 0, -1});
    row(mn[1], &h, (work_t){md[1], 32, 0, 16, 8, 0, -1});
    row(mn[1], &h, (work_t){md[1], 32, 1, 32, 8, 0, -1});
    printf("-- x8 DIMMs (32,768 lanes), ResNet-18, K = 32, ChaCha8 --\n");
    hw_t h8 = h;
    h8.lanes = 32768;
    row(mn[1], &h8, (work_t){md[1], 32, 0, 32, 8, 0, 1});
    return 0;
}
