// OCCARB Step 9: minimal neural-network training kernels for FL client workloads (DNN, RNN, LSTM, GRU).
// Self-contained C++11 + OpenMP, float32, synthetic data. Each GEMM reads every weight row exactly once,
// so small-batch training streams the weights and gradients from memory (as on an FL client).
#ifndef OCCARB_NN_H
#define OCCARB_NN_H
#include <vector>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <algorithm>
#include <omp.h>

typedef std::vector<float> Vec;

struct Rng {  // xorshift64, deterministic
    uint64_t s;
    explicit Rng(uint64_t seed) : s(seed * 2654435761ULL + 88172645463325252ULL) {}
    uint64_t next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; }
    float uni() { return (float)(next() >> 40) * (1.0f / 16777216.0f); }
    float sym(float a) { return (2.0f * uni() - 1.0f) * a; }
};

struct Param {
    Vec w, g;
    void init(size_t n, Rng& r, float scale) { w.resize(n); g.assign(n, 0.f); for (auto& x : w) x = r.sym(scale); }
    void zero(size_t n) { w.assign(n, 0.f); g.assign(n, 0.f); }
};

// ---- GEMMs (row-major). Every routine touches each row of W / dW exactly once. ----
// Y[B,N] (+)= X[B,K] * W[K,N]     parallel over column blocks of N
inline void gemm_nn(const float* X, const float* W, float* Y, int B, int K, int N, bool acc) {
    const int BLK = 64, nb = (N + BLK - 1) / BLK;
    #pragma omp parallel for schedule(static)
    for (int j = 0; j < nb; j++) {
        int n0 = j * BLK, n1 = std::min(N, n0 + BLK);
        if (!acc) for (int b = 0; b < B; b++) std::fill(Y + (size_t)b * N + n0, Y + (size_t)b * N + n1, 0.f);
        for (int k = 0; k < K; k++) {
            const float* w = W + (size_t)k * N;
            for (int b = 0; b < B; b++) {
                float xv = X[(size_t)b * K + k];
                float* y = Y + (size_t)b * N;
                for (int n = n0; n < n1; n++) y[n] += xv * w[n];
            }
        }
    }
}
// dX[B,K] (+)= dY[B,N] * W[K,N]^T     parallel over rows of W
inline void gemm_nt(const float* dY, const float* W, float* dX, int B, int K, int N, bool acc) {
    #pragma omp parallel for schedule(static)
    for (int k = 0; k < K; k++) {
        const float* w = W + (size_t)k * N;
        for (int b = 0; b < B; b++) {
            const float* dy = dY + (size_t)b * N;
            float s = 0.f;
            for (int n = 0; n < N; n++) s += dy[n] * w[n];
            dX[(size_t)b * K + k] = acc ? dX[(size_t)b * K + k] + s : s;
        }
    }
}
// dW[K,N] += X[B,K]^T * dY[B,N]     parallel over rows of dW
inline void gemm_tn(const float* X, const float* dY, float* dW, int B, int K, int N) {
    #pragma omp parallel for schedule(static)
    for (int k = 0; k < K; k++) {
        float* dw = dW + (size_t)k * N;
        for (int b = 0; b < B; b++) {
            float xv = X[(size_t)b * K + k];
            const float* dy = dY + (size_t)b * N;
            for (int n = 0; n < N; n++) dw[n] += xv * dy[n];
        }
    }
}
inline void add_bias(float* Y, const float* bias, int B, int N) {
    #pragma omp parallel for schedule(static)
    for (int b = 0; b < B; b++) for (int n = 0; n < N; n++) Y[(size_t)b * N + n] += bias[n];
}
inline void bias_grad(const float* dY, float* db, int B, int N) {
    #pragma omp parallel for schedule(static)
    for (int n = 0; n < N; n++) { float s = 0.f; for (int b = 0; b < B; b++) s += dY[(size_t)b * N + n]; db[n] += s; }
}
inline float sigm(float x) { return 1.0f / (1.0f + std::exp(-x)); }

// mean softmax cross-entropy; writes dlogits = (softmax - onehot) / B
inline double softmax_ce(const float* logits, const int* y, float* dl, int B, int C) {
    double loss = 0;
    for (int b = 0; b < B; b++) {
        const float* l = logits + (size_t)b * C;
        float m = *std::max_element(l, l + C);
        double z = 0; for (int c = 0; c < C; c++) z += std::exp((double)(l[c] - m));
        loss += -((double)(l[y[b]] - m) - std::log(z));
        if (dl) for (int c = 0; c < C; c++) dl[(size_t)b * C + c] = (float)((std::exp((double)(l[c] - m)) / z - (c == y[b])) / B);
    }
    return loss / B;
}

// ---- Model interface ----
struct Model {
    std::vector<Param*> params;
    virtual ~Model() {}
    // x: input batch (layout model-specific), y: labels. Returns loss; accumulates gradients if backward.
    virtual double step(const float* x, const int* y, bool backward) = 0;
    virtual const char* name() const = 0;
    virtual double flops_per_iter() const = 0;   // approx. fwd+bwd multiply-adds x2
    size_t param_bytes() const { size_t n = 0; for (auto p : params) n += p->w.size(); return n * sizeof(float); }
    void zero_grad() { for (auto p : params) std::fill(p->g.begin(), p->g.end(), 0.f); }
    void sgd(float lr) {
        for (auto p : params) {
            float* w = p->w.data(); float* g = p->g.data(); long n = (long)p->w.size();
            #pragma omp parallel for schedule(static)
            for (long i = 0; i < n; i++) { w[i] -= lr * g[i]; g[i] = 0.f; }
        }
    }
};

// ---- DNN (MLP): D -> H1 -> ... -> C, ReLU ----
struct DNN : Model {
    int B, D, C; std::vector<int> dims; std::vector<Param> W, b; std::vector<Vec> act, dact; Vec logits, dl;
    DNN(int B_, int D_, std::vector<int> hidden, int C_, uint64_t seed) : B(B_), D(D_), C(C_) {
        Rng r(seed); dims.push_back(D); for (int h : hidden) dims.push_back(h); dims.push_back(C);
        int L = (int)dims.size() - 1; W.resize(L); b.resize(L);
        for (int l = 0; l < L; l++) { W[l].init((size_t)dims[l] * dims[l + 1], r, std::sqrt(6.0f / dims[l])); b[l].zero(dims[l + 1]); }
        for (int l = 0; l < L; l++) { params.push_back(&W[l]); params.push_back(&b[l]); }
        act.resize(L + 1); dact.resize(L + 1);
        for (int l = 0; l <= L; l++) { act[l].assign((size_t)B * dims[l], 0.f); dact[l].assign((size_t)B * dims[l], 0.f); }
        dl.assign((size_t)B * C, 0.f);
    }
    const char* name() const { return "dnn"; }
    double flops_per_iter() const { double s = 0; for (size_t l = 0; l + 1 < dims.size(); l++) s += (double)dims[l] * dims[l + 1]; return 6.0 * B * s; }
    double step(const float* x, const int* y, bool backward) {
        int L = (int)dims.size() - 1;
        std::copy(x, x + (size_t)B * D, act[0].begin());
        for (int l = 0; l < L; l++) {
            gemm_nn(act[l].data(), W[l].w.data(), act[l + 1].data(), B, dims[l], dims[l + 1], false);
            add_bias(act[l + 1].data(), b[l].w.data(), B, dims[l + 1]);
            if (l < L - 1) for (auto& v : act[l + 1]) v = v > 0.f ? v : 0.f;
        }
        double loss = softmax_ce(act[L].data(), y, backward ? dl.data() : nullptr, B, C);
        if (!backward) return loss;
        std::copy(dl.begin(), dl.end(), dact[L].begin());
        for (int l = L - 1; l >= 0; l--) {
            gemm_tn(act[l].data(), dact[l + 1].data(), W[l].g.data(), B, dims[l], dims[l + 1]);
            bias_grad(dact[l + 1].data(), b[l].g.data(), B, dims[l + 1]);
            if (l > 0) {
                gemm_nt(dact[l + 1].data(), W[l].w.data(), dact[l].data(), B, dims[l], dims[l + 1], false);
                for (size_t i = 0; i < dact[l].size(); i++) if (act[l][i] <= 0.f) dact[l][i] = 0.f;
            }
        }
        return loss;
    }
};

// ---- Recurrent models: many-to-one classification over T steps. x layout [T][B][D]. ----
struct RNNBase : Model {
    int B, D, H, T, C, G;   // G = gate multiplier (1 RNN, 4 LSTM, 3 GRU)
    Param Wx, Wh, bx, Wo, bo;
    Vec hs, logits, dl, dh, dhprev;
    RNNBase(int B_, int D_, int H_, int T_, int C_, int G_, uint64_t seed) : B(B_), D(D_), H(H_), T(T_), C(C_), G(G_) {
        Rng r(seed);
        Wx.init((size_t)D * G * H, r, 1.0f / std::sqrt((float)D)); Wh.init((size_t)H * G * H, r, 1.0f / std::sqrt((float)H));
        bx.zero((size_t)G * H); Wo.init((size_t)H * C, r, 1.0f / std::sqrt((float)H)); bo.zero(C);
        params = {&Wx, &Wh, &bx, &Wo, &bo};
        hs.assign((size_t)(T + 1) * B * H, 0.f); logits.assign((size_t)B * C, 0.f); dl.assign((size_t)B * C, 0.f);
        dh.assign((size_t)B * H, 0.f); dhprev.assign((size_t)B * H, 0.f);
    }
    float* h(int t) { return hs.data() + (size_t)t * B * H; }          // h(0) = initial state (zeros)
    double flops_per_iter() const { return 6.0 * B * T * (double)(D + H) * G * H + 6.0 * B * H * C; }
    double head(bool backward, const int* y) {
        gemm_nn(h(T), Wo.w.data(), logits.data(), B, H, C, false); add_bias(logits.data(), bo.w.data(), B, C);
        double loss = softmax_ce(logits.data(), y, backward ? dl.data() : nullptr, B, C);
        if (backward) {
            gemm_tn(h(T), dl.data(), Wo.g.data(), B, H, C); bias_grad(dl.data(), bo.g.data(), B, C);
            gemm_nt(dl.data(), Wo.w.data(), dh.data(), B, H, C, false);
        }
        return loss;
    }
};

struct RNN : RNNBase {   // h_t = tanh(x_t Wx + h_{t-1} Wh + b)
    RNN(int B_, int D_, int H_, int T_, int C_, uint64_t seed) : RNNBase(B_, D_, H_, T_, C_, 1, seed) {}
    const char* name() const { return "rnn"; }
    double step(const float* x, const int* y, bool backward) {
        for (int t = 1; t <= T; t++) {
            float* ht = h(t);
            gemm_nn(x + (size_t)(t - 1) * B * D, Wx.w.data(), ht, B, D, H, false);
            gemm_nn(h(t - 1), Wh.w.data(), ht, B, H, H, true);
            add_bias(ht, bx.w.data(), B, H);
            for (size_t i = 0; i < (size_t)B * H; i++) ht[i] = std::tanh(ht[i]);
        }
        double loss = head(backward, y);
        if (!backward) return loss;
        Vec dz((size_t)B * H);
        for (int t = T; t >= 1; t--) {
            float* ht = h(t);
            for (size_t i = 0; i < dz.size(); i++) dz[i] = dh[i] * (1.f - ht[i] * ht[i]);
            gemm_tn(x + (size_t)(t - 1) * B * D, dz.data(), Wx.g.data(), B, D, H);
            gemm_tn(h(t - 1), dz.data(), Wh.g.data(), B, H, H);
            bias_grad(dz.data(), bx.g.data(), B, H);
            gemm_nt(dz.data(), Wh.w.data(), dh.data(), B, H, H, false);
        }
        return loss;
    }
};

struct LSTM : RNNBase {  // gates [i f g o]
    Vec gates, cs;       // gates per step [T][B][4H] (post-activation), cells [T+1][B][H]
    LSTM(int B_, int D_, int H_, int T_, int C_, uint64_t seed) : RNNBase(B_, D_, H_, T_, C_, 4, seed) {
        gates.assign((size_t)T * B * 4 * H, 0.f); cs.assign((size_t)(T + 1) * B * H, 0.f);
        for (int j = 0; j < H; j++) bx.w[H + j] = 1.0f;   // forget-gate bias 1
    }
    const char* name() const { return "lstm"; }
    double step(const float* x, const int* y, bool backward) {
        for (int t = 1; t <= T; t++) {
            float* a = gates.data() + (size_t)(t - 1) * B * 4 * H;
            gemm_nn(x + (size_t)(t - 1) * B * D, Wx.w.data(), a, B, D, 4 * H, false);
            gemm_nn(h(t - 1), Wh.w.data(), a, B, H, 4 * H, true);
            add_bias(a, bx.w.data(), B, 4 * H);
            float *cp = cs.data() + (size_t)(t - 1) * B * H, *cn = cs.data() + (size_t)t * B * H, *ht = h(t);
            #pragma omp parallel for schedule(static)
            for (int bb = 0; bb < B; bb++) for (int j = 0; j < H; j++) {
                float* g = a + (size_t)bb * 4 * H; size_t k = (size_t)bb * H + j;
                float i_ = sigm(g[j]), f_ = sigm(g[H + j]), g_ = std::tanh(g[2 * H + j]), o_ = sigm(g[3 * H + j]);
                g[j] = i_; g[H + j] = f_; g[2 * H + j] = g_; g[3 * H + j] = o_;
                cn[k] = f_ * cp[k] + i_ * g_; ht[k] = o_ * std::tanh(cn[k]);
            }
        }
        double loss = head(backward, y);
        if (!backward) return loss;
        Vec da((size_t)B * 4 * H), dc((size_t)B * H, 0.f);
        for (int t = T; t >= 1; t--) {
            float* a = gates.data() + (size_t)(t - 1) * B * 4 * H;
            float *cp = cs.data() + (size_t)(t - 1) * B * H, *cn = cs.data() + (size_t)t * B * H;
            #pragma omp parallel for schedule(static)
            for (int bb = 0; bb < B; bb++) for (int j = 0; j < H; j++) {
                float* g = a + (size_t)bb * 4 * H; float* d = da.data() + (size_t)bb * 4 * H; size_t k = (size_t)bb * H + j;
                float i_ = g[j], f_ = g[H + j], g_ = g[2 * H + j], o_ = g[3 * H + j], tc = std::tanh(cn[k]);
                float dct = dh[k] * o_ * (1.f - tc * tc) + dc[k];
                d[j] = dct * g_ * i_ * (1.f - i_);
                d[H + j] = dct * cp[k] * f_ * (1.f - f_);
                d[2 * H + j] = dct * i_ * (1.f - g_ * g_);
                d[3 * H + j] = dh[k] * tc * o_ * (1.f - o_);
                dc[k] = dct * f_;
            }
            gemm_tn(x + (size_t)(t - 1) * B * D, da.data(), Wx.g.data(), B, D, 4 * H);
            gemm_tn(h(t - 1), da.data(), Wh.g.data(), B, H, 4 * H);
            bias_grad(da.data(), bx.g.data(), B, 4 * H);
            gemm_nt(da.data(), Wh.w.data(), dh.data(), B, H, 4 * H, false);
        }
        return loss;
    }
};

struct GRU : RNNBase {   // PyTorch form, gates [r z n]: n = tanh(ax_n + r * (h Wh_n + bh_n))
    Param bh; Vec ax, ah, gs;   // per step [T][B][3H]: input part, hidden part, activated gates
    GRU(int B_, int D_, int H_, int T_, int C_, uint64_t seed) : RNNBase(B_, D_, H_, T_, C_, 3, seed) {
        bh.zero((size_t)3 * H); params.push_back(&bh);
        ax.assign((size_t)T * B * 3 * H, 0.f); ah.assign((size_t)T * B * 3 * H, 0.f); gs.assign((size_t)T * B * 3 * H, 0.f);
    }
    const char* name() const { return "gru"; }
    double step(const float* x, const int* y, bool backward) {
        for (int t = 1; t <= T; t++) {
            size_t o = (size_t)(t - 1) * B * 3 * H;
            gemm_nn(x + (size_t)(t - 1) * B * D, Wx.w.data(), ax.data() + o, B, D, 3 * H, false); add_bias(ax.data() + o, bx.w.data(), B, 3 * H);
            gemm_nn(h(t - 1), Wh.w.data(), ah.data() + o, B, H, 3 * H, false);                   add_bias(ah.data() + o, bh.w.data(), B, 3 * H);
            float *hp = h(t - 1), *ht = h(t);
            #pragma omp parallel for schedule(static)
            for (int bb = 0; bb < B; bb++) for (int j = 0; j < H; j++) {
                size_t q = o + (size_t)bb * 3 * H, k = (size_t)bb * H + j;
                float r = sigm(ax[q + j] + ah[q + j]), z = sigm(ax[q + H + j] + ah[q + H + j]);
                float n = std::tanh(ax[q + 2 * H + j] + r * ah[q + 2 * H + j]);
                gs[q + j] = r; gs[q + H + j] = z; gs[q + 2 * H + j] = n;
                ht[k] = (1.f - z) * n + z * hp[k];
            }
        }
        double loss = head(backward, y);
        if (!backward) return loss;
        Vec dax((size_t)B * 3 * H), dah((size_t)B * 3 * H), dhp((size_t)B * H);
        for (int t = T; t >= 1; t--) {
            size_t o = (size_t)(t - 1) * B * 3 * H; float* hp = h(t - 1);
            #pragma omp parallel for schedule(static)
            for (int bb = 0; bb < B; bb++) for (int j = 0; j < H; j++) {
                size_t q = o + (size_t)bb * 3 * H, p = (size_t)bb * 3 * H, k = (size_t)bb * H + j;
                float r = gs[q + j], z = gs[q + H + j], n = gs[q + 2 * H + j], d = dh[k];
                float dn = d * (1.f - z), dz = d * (hp[k] - n);
                float dan = dn * (1.f - n * n), dr = dan * ah[q + 2 * H + j];
                float dar = dr * r * (1.f - r), daz = dz * z * (1.f - z);
                dax[p + j] = dar; dax[p + H + j] = daz; dax[p + 2 * H + j] = dan;
                dah[p + j] = dar; dah[p + H + j] = daz; dah[p + 2 * H + j] = dan * r;
                dhp[k] = d * z;
            }
            gemm_tn(x + (size_t)(t - 1) * B * D, dax.data(), Wx.g.data(), B, D, 3 * H); bias_grad(dax.data(), bx.g.data(), B, 3 * H);
            gemm_tn(hp, dah.data(), Wh.g.data(), B, H, 3 * H);                         bias_grad(dah.data(), bh.g.data(), B, 3 * H);
            gemm_nt(dah.data(), Wh.w.data(), dhp.data(), B, H, 3 * H, true);
            std::copy(dhp.begin(), dhp.end(), dh.begin());
        }
        return loss;
    }
};
#endif
