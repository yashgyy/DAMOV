// test_step6_ramulator.cpp: unit tests for Step 6 (remote-vault network penalty).
// Drives Ramulator's HMC model directly through RamulatorWrapper, without ZSim.
// usage: ./test_step6_ramulator CORES MODE(pim|host) OVERHEAD(on|off) HMC_CONFIG
// Build and run all cases: make test6
//
// In PIM mode every request carries depart_hmc, the memory cycle at which the vault
// finished it. The test records the cycle at which the requester's callback runs;
// the difference is the network delay the model added.
#include "RamulatorWrapper.h"
#include "Request.h"
#include "StatType.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace ramulator;

static const int VAULTS = 32;     // HMC_4GB in HMC-config.cfg
static const double TCK = 0.8;    // H1MC_2500: ns per memory cycle
static int g_pass = 0, g_fail = 0;
#define CHECK(cond, ...) do {                                          \
        if (cond) { g_pass++; }                                        \
        else { g_fail++; std::printf("  FAIL %s:%d: ", __FILE__, __LINE__); \
               std::printf(__VA_ARGS__); std::printf("\n"); }          \
    } while (0)

static double read_scalar(const std::string &file, const std::string &name) {
    std::ifstream in(file);
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream ls(line);
        std::string key, val;
        ls >> key >> val;
        if (key == "ramulator." + name) return std::atof(val.c_str());
    }
    return -1;
}

static unsigned g_seed = 4242;
static unsigned rnd() { g_seed = g_seed * 1103515245u + 12345u; return g_seed >> 8; }
static long addr_in_vault(int v, int line) {
    long high = rnd() & ((1L << 19) - 1);           // bits 13..31
    return (high << 13) | ((long)v << 8) | ((long)line << 6);
}

// Expected delay: DAMOV's mesh, vault v at (v / 6, v % 6), core c at its home
// vault c % 32; 6 cycles per hop for a read, 5 for a write.
static int hops(int c, int v) {
    int o = c % VAULTS;
    return std::abs(v / 6 - o / 6) + std::abs(v % 6 - o % 6);
}
static int expected_delay(int c, int v, bool write, bool overhead) {
    if (!overhead) return 0;
    return hops(c, v) * (write ? 5 : 6);
}

struct Sent {
    int c, v; bool write; long issued, done_vault, delivered;
    Sent(int c_, int v_, bool w_) : c(c_), v(v_), write(w_), issued(-1), done_vault(-1), delivered(-1) {}
};

int main(int argc, char **argv) {
    if (argc < 5) {
        std::fprintf(stderr, "usage: %s CORES MODE(pim|host) OVERHEAD(on|off) HMC_CONFIG\n", argv[0]);
        return 2;
    }
    int cores = std::atoi(argv[1]);
    bool pim = std::string(argv[2]) == "pim";
    bool overhead = std::string(argv[3]) == "on";
    std::string stats = std::string("step6_") + argv[1] + "_" + argv[2] + "_" + argv[3] + ".stats";
    std::printf("Ramulator network penalty: cores=%d mode=%s overhead=%s\n",
                cores, pim ? "pim" : "host", overhead ? "on" : "off");

    Stats_ramulator::statlist.output(stats);
    RamulatorWrapper mem(argv[4], cores, 64, pim, false, "step6", overhead);

    long now = 0;                       // memory cycles ticked so far
    std::vector<Sent> sent;
    sent.reserve(100000);
    auto tick = [&]() { mem.tick(); now++; };
    auto answered = [&]() { size_t n = 0; for (auto &s : sent) if (s.delivered >= 0) n++; return n; };
    auto progress = [&](const char *what) {
        std::fprintf(stderr, "  [%s: %zu requests sent, %zu answered, cycle %ld]\n",
                     what, sent.size(), answered(), now);
        std::fflush(stderr);
    };
    auto issue = [&](int c, int v, bool write) {
        sent.push_back(Sent(c, v, write));
        size_t id = sent.size() - 1;
        auto cb = [&, id](Request &r) {
            sent[id].delivered = now + 1;     // the callback runs inside tick number now+1
            sent[id].done_vault = r.depart_hmc;
        };
        Request req(addr_in_vault(v, rnd() % 4), write ? Request::Type::WRITE : Request::Type::READ, cb, c);
        long waited = 0;
        while (!mem.send(req)) {
            tick();
            if (++waited == 1000000) {   // a vault that never accepts work: report, do not hang
                std::fprintf(stderr, "STUCK: core %d -> vault %d (%s) refused for %ld cycles "
                             "(request %zu, cycle %ld, %zu answered so far)\n", c, v,
                             write ? "write" : "read", waited, id, now, (size_t)answered());
                std::exit(3);
            }
        }
        sent[id].issued = now;
    };
    auto drain = [&]() {
        for (int i = 0; i < 20000; i++) tick();
    };

    // Phase A: one request at a time, every core in a sample to every vault,
    // reads and writes.
    std::vector<int> sample;
    for (int c = 0; c < cores; c++)
        if (c < 2 || c % 7 == 0 || c == 31 || c == 32 || c == 33 || c == cores - 1) sample.push_back(c);
    size_t phaseA_begin = sent.size();
    for (int c : sample)
        for (int v = 0; v < VAULTS; v++)
            for (int w = 0; w < 2; w++) {
                issue(c, v, w == 1);
                size_t id = sent.size() - 1;
                for (int i = 0; i < 5000 && sent[id].delivered < 0; i++) tick();
            }
    size_t phaseA_end = sent.size();
    progress("phase A done");

    // Phase B: many requests in flight at once (every core reads all 32 vaults
    // back to back), so a local response must not wait behind a remote one.
    size_t phaseB_begin = sent.size();
    for (int c = 0; c < cores; c++)
        for (int k = 0; k < VAULTS; k++) issue(c, (c * 7 + k * 13) % VAULTS, false);
    progress("phase B sent");
    drain();
    size_t phaseB_end = sent.size();
    progress("phase B drained");

    mem.finish();
    Stats_ramulator::statlist.printall();

    // T1: every request was answered exactly once.
    std::printf("T1 every request answered\n");
    int missing = 0;
    for (auto &s : sent) if (s.delivered < 0) missing++;
    CHECK(missing == 0, "%d of %zu requests never answered", missing, sent.size());

    if (pim) {
        // T2: delay after the vault = expected (0 when off, 6/5 cycles per hop when on).
        std::printf("T2 network delay per request (one at a time)\n");
        int bad = 0;
        for (size_t i = phaseA_begin; i < phaseA_end; i++) {
            Sent &s = sent[i];
            long got = s.delivered - s.done_vault;
            long want = expected_delay(s.c, s.v, s.write, overhead);
            if (got != want && bad++ < 5)
                std::printf("  core %d -> vault %d %s: delay %ld, expected %ld\n",
                            s.c, s.v, s.write ? "write" : "read", got, want);
        }
        CHECK(bad == 0, "%d requests with the wrong delay", bad);

        // T3: local accesses never pay, including cores 32..63 (DAMOV placed core
        // c >= 32 at mesh position c, outside the 6x6 mesh).
        std::printf("T3 local accesses pay nothing (all cores)\n");
        int bad_local = 0;
        for (size_t i = phaseA_begin; i < phaseB_end; i++) {
            Sent &s = sent[i];
            if (s.v == s.c % VAULTS && s.delivered - s.done_vault != 0) bad_local++;
        }
        CHECK(bad_local == 0, "%d local requests were delayed", bad_local);

        // T4: with many requests in flight each still gets exactly its own delay
        // (no head-of-line blocking behind a remote response).
        std::printf("T4 network delay per request (all in flight)\n");
        int bad_b = 0;
        for (size_t i = phaseB_begin; i < phaseB_end; i++) {
            Sent &s = sent[i];
            if (s.delivered - s.done_vault != expected_delay(s.c, s.v, s.write, overhead)) bad_b++;
        }
        CHECK(bad_b == 0, "%d of %zu in-flight requests with the wrong delay", bad_b, phaseB_end - phaseB_begin);

        // T5: statistics: total delay cycles and average penalty per remote request.
        std::printf("T5 statistics\n");
        double total = 0, remote = 0;
        for (auto &s : sent) {
            total += expected_delay(s.c, s.v, s.write, overhead);
            if (s.v != s.c % VAULTS) remote++;
        }
        double cyc = read_scalar(stats, "network_delay_cycles");
        double avg = read_scalar(stats, "remote_penalty_ns_avg");
        CHECK(cyc == total, "network_delay_cycles %g, expected %g", cyc, total);
        double want_avg = remote > 0 ? total * TCK / remote : 0;
        CHECK(std::fabs(avg - want_avg) < 1e-4, "remote_penalty_ns_avg %g, expected %g", avg, want_avg);
        if (overhead)
            std::printf("  average remote penalty: %.3f ns (%.0f remote requests)\n", avg, remote);
    } else {
        // T6: host mode: the flag changes nothing and no delay is counted.
        std::printf("T6 host mode: no network delay counted\n");
        double cyc = read_scalar(stats, "network_delay_cycles");
        CHECK(cyc == 0, "host mode counted %g network delay cycles", cyc);
    }

    // Host-mode latencies must not depend on the flag: print a fingerprint the
    // Makefile compares between the on and off runs.
    if (!pim) {
        unsigned long long fp = 1469598103934665603ull;
        for (auto &s : sent) { fp ^= (unsigned long long)(s.delivered - s.issued); fp *= 1099511628211ull; }
        std::printf("host latency fingerprint: %llx\n", fp);
    }

    std::printf("%d checks passed, %d failed\n", g_pass, g_fail);
    return g_fail != 0;
}
