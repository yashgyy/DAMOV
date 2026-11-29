// OCCARB Step 9: FL client training workloads for ZSim (DNN, RNN, LSTM, GRU).
//   fltrain check                       gradient checks + convergence tests (native, no ZSim)
//   fltrain info  <model> [k=v ...]     parameter bytes and work per iteration
//   fltrain <model> [k=v ...]           train: `warmup` iterations natively, then exactly `iters` iterations
//                                       inside the ZSim region of interest (ROI), then exit
// Keys: B (batch) D (input) H (hidden) T (sequence length) C (classes) L (DNN hidden layers) iters warmup lr seed
#include <cstdlib>
#include <string>
#include <map>
#include <memory>
#include <chrono>
#include "nn.h"
#include "zsim_hooks.h"

struct Cfg {
    std::map<std::string, double> kv;
    double get(const std::string& k, double d) const { auto it = kv.find(k); return it == kv.end() ? d : it->second; }
};

// Default FL-client sizes: batch 8, models larger than the 8 MB L3 (weights + gradients).
static std::unique_ptr<Model> make(const std::string& m, const Cfg& c, uint64_t seed) {
    int B = (int)c.get("B", 8), C = (int)c.get("C", 10);
    if (m == "dnn") {
        int D = (int)c.get("D", 1024), H = (int)c.get("H", 2048), L = (int)c.get("L", 2);
        return std::unique_ptr<Model>(new DNN(B, D, std::vector<int>(L, H), C, seed));
    }
    int D = (int)c.get("D", 256), T = (int)c.get("T", 8);
    if (m == "rnn")  return std::unique_ptr<Model>(new RNN(B, D, (int)c.get("H", 1024), T, C, seed));
    if (m == "lstm") return std::unique_ptr<Model>(new LSTM(B, D, (int)c.get("H", 512), T, C, seed));
    if (m == "gru")  return std::unique_ptr<Model>(new GRU(B, D, (int)c.get("H", 512), T, C, seed));
    fprintf(stderr, "unknown model '%s' (dnn | rnn | lstm | gru)\n", m.c_str()); exit(2);
}

// Synthetic, learnable data: label = argmax over classes of (input summed over time) x Teacher.
struct Data {
    int nb, xsz, B; std::vector<Vec> x; std::vector<std::vector<int>> y;
    Data(const std::string& m, const Cfg& c, int nbatches, uint64_t seed) : nb(nbatches) {
        Rng r(seed);
        B = (int)c.get("B", 8); int C = (int)c.get("C", 10);
        int D = (int)c.get("D", m == "dnn" ? 1024 : 256), T = m == "dnn" ? 1 : (int)c.get("T", 8);
        xsz = T * B * D;
        Vec teach((size_t)D * C); for (auto& v : teach) v = r.sym(1.f);
        for (int i = 0; i < nb; i++) {
            Vec xb((size_t)xsz); for (auto& v : xb) v = r.sym(1.f);
            std::vector<int> yb(B);
            for (int b = 0; b < B; b++) {
                std::vector<double> s(C, 0.0);
                for (int t = 0; t < T; t++) for (int d = 0; d < D; d++)
                    for (int k = 0; k < C; k++) s[k] += xb[((size_t)t * B + b) * D + d] * teach[(size_t)d * C + k];
                yb[b] = (int)(std::max_element(s.begin(), s.end()) - s.begin());
            }
            x.push_back(xb); y.push_back(yb);
        }
    }
};

static int g_fail = 0;
static void report(bool ok, const std::string& name, const std::string& detail) {
    printf("%s %s %s\n", ok ? "PASS" : "FAIL", name.c_str(), detail.c_str()); if (!ok) g_fail++;
}

// Central-difference gradient check on random entries of every parameter tensor.
static void gradcheck(const std::string& m) {
    Cfg c; c.kv = {{"B", 3}, {"D", 7}, {"H", 9}, {"T", 4}, {"C", 4}, {"L", 2}};
    auto model = make(m, c, 7); Data d(m, c, 1, 11); Rng r(5);
    model->zero_grad(); model->step(d.x[0].data(), d.y[0].data(), true);
    int checked = 0, bad = 0; double worst = 0;
    for (auto p : model->params) {
        Vec ana = p->g;
        for (int s = 0; s < 12; s++) {
            size_t i = r.next() % p->w.size(); float w0 = p->w[i]; const float eps = 1e-2f;
            p->w[i] = w0 + eps; double lp = model->step(d.x[0].data(), d.y[0].data(), false);
            p->w[i] = w0 - eps; double lm = model->step(d.x[0].data(), d.y[0].data(), false);
            p->w[i] = w0;
            double num = (lp - lm) / (2 * eps), a = ana[i];
            if (std::fabs(num) < 1e-5 && std::fabs(a) < 1e-5) { checked++; continue; }
            double rel = std::fabs(num - a) / std::max(1e-4, std::fabs(num) + std::fabs(a));
            worst = std::max(worst, rel); checked++; if (rel > 0.05) bad++;
        }
    }
    char buf[160]; snprintf(buf, sizeof buf, "(%d entries, %d over 5%% rel. error, worst %.4f)", checked, bad, worst);
    report(bad <= checked / 20, "9a " + m + ": analytic gradients match numerical gradients", buf);
}

// Training on a small fixed dataset must reduce the loss.
static void converge(const std::string& m) {
    Cfg c; c.kv = {{"B", 16}, {"D", 32}, {"H", 64}, {"T", 6}, {"C", 4}, {"L", 2}};
    auto model = make(m, c, 3); Data d(m, c, 4, 17);
    double first = 0, last = 0; const int N = 200; float lr = m == "dnn" ? 0.05f : 0.2f;
    for (int it = 0; it < N; it++) {
        int k = it % d.nb; double l = model->step(d.x[k].data(), d.y[k].data(), true); model->sgd(lr);
        if (it < d.nb) first += l / d.nb;
        if (it >= N - d.nb) last += l / d.nb;
    }
    char buf[120]; snprintf(buf, sizeof buf, "(loss %.3f -> %.3f)", first, last);
    report(last < 0.5 * first, "9b " + m + ": training reduces the loss by > 2x", buf);
}

int main(int argc, char** argv) {
    if (argc < 2) { fprintf(stderr, "usage: %s check | info <model> [k=v..] | <model> [k=v..]\n", argv[0]); return 2; }
    std::string mode = argv[1];
    if (mode == "check") {
        for (auto m : {"dnn", "rnn", "lstm", "gru"}) gradcheck(m);
        for (auto m : {"dnn", "rnn", "lstm", "gru"}) converge(m);
        printf(g_fail ? "\n%d FAILED\n" : "\nALL FLTRAIN TESTS PASSED\n", g_fail);
        return g_fail ? 1 : 0;
    }
    int ai = 2; std::string m = mode;
    if (mode == "info") { if (argc < 3) return 2; m = argv[2]; ai = 3; }
    Cfg c;
    for (int i = ai; i < argc; i++) {
        std::string s = argv[i]; size_t e = s.find('=');
        if (e == std::string::npos) { fprintf(stderr, "bad arg %s (use key=value)\n", argv[i]); return 2; }
        c.kv[s.substr(0, e)] = atof(s.substr(e + 1).c_str());
    }
    uint64_t seed = (uint64_t)c.get("seed", 1);
    auto model = make(m, c, seed);
    printf("[fltrain] model=%s threads=%d params=%.2f MB (weights) + %.2f MB (grads), work/iter=%.0f MFLOP\n",
           model->name(), omp_get_max_threads(), model->param_bytes() / 1048576.0, model->param_bytes() / 1048576.0,
           model->flops_per_iter() / 1e6);
    if (mode == "info") return 0;

    Data d(m, c, 4, seed + 100);
    int warm = (int)c.get("warmup", 1), iters = (int)c.get("iters", 1); float lr = (float)c.get("lr", 0.01);
    double l = 0;
    for (int it = 0; it < warm; it++) { int k = it % d.nb; l = model->step(d.x[k].data(), d.y[k].data(), true); model->sgd(lr); }
    auto t0 = std::chrono::steady_clock::now();
    zsim_roi_begin();
    for (int it = 0; it < iters; it++) { int k = (warm + it) % d.nb; l = model->step(d.x[k].data(), d.y[k].data(), true); model->sgd(lr); }
    zsim_roi_end();
    double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    printf("[fltrain] %d ROI iteration(s) done, last loss %.4f, native time %.3f s\n", iters, l, sec);
    return 0;
}
