// test_step3_ramulator.cpp: unit tests for Step 3 (Ramulator vault counters).
// Drives Ramulator's HMC model directly through RamulatorWrapper, without ZSim.
// usage: ./test_step3_ramulator CORES MODE(pim|host) CONFIG
// Build and run all cases: make test
#include "RamulatorWrapper.h"
#include "Request.h"
#include "StatType.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

using namespace ramulator;

static const int VAULTS = 32;     // HMC_4GB in HMC-config.cfg
static int g_pass = 0, g_fail = 0;
#define CHECK(cond, ...) do {                                          \
        if (cond) { g_pass++; }                                        \
        else { g_fail++; std::printf("  FAIL %s:%d: ", __FILE__, __LINE__); \
               std::printf(__VA_ARGS__); std::printf("\n"); }          \
    } while (0)

// Read a stat from Ramulator's stats file. Vector stats print a total on the
// header line, then one line per element.
struct Stat { double total = -1; std::vector<double> elem; };
static Stat read_stat(const std::string &file, const std::string &name, int n) {
    std::ifstream in(file);
    std::string line;
    Stat s;
    while (std::getline(in, line)) {
        std::istringstream ls(line);
        std::string key, val;
        ls >> key >> val;
        if (key != "ramulator." + name) continue;
        s.total = std::atof(val.c_str());
        for (int i = 0; i < n && std::getline(in, line); i++) {
            std::istringstream es(line);
            std::string idx, v;
            es >> idx >> v;
            s.elem.push_back(std::atof(v.c_str()));
        }
        break;
    }
    return s;
}

static unsigned g_seed = 777;
static unsigned rnd() { g_seed = g_seed * 1103515245u + 12345u; return g_seed >> 8; }

// An address in vault v: (addr >> 8) & 31 == v; other bits random (below 4 GB).
static long addr_in_vault(int v, int line) {
    long high = rnd() & ((1L << 19) - 1);           // bits 13..31
    return (high << 13) | ((long)v << 8) | ((long)line << 6);
}

int main(int argc, char **argv) {
    if (argc < 4) {
        std::fprintf(stderr, "usage: %s CORES MODE(pim|host) HMC_CONFIG\n", argv[0]);
        return 2;
    }
    int cores = std::atoi(argv[1]);
    bool pim = std::string(argv[2]) == "pim";
    std::string stats = std::string("step3_") + argv[1] + "_" + argv[2] + ".stats";
    std::printf("Ramulator vault counters: cores=%d mode=%s\n", cores, pim ? "pim" : "host");

    Stats_ramulator::statlist.output(stats);
    RamulatorWrapper mem(argv[3], cores, 64, pim, false, "step3", false);
    auto cb = [](Request &) {};

    // Every core sends reads to every vault (1-3 per vault, every cache line of
    // the 256 B block), plus writes: one to its home vault, two to another vault.
    std::vector<double> exp_local(cores, 0), exp_remote(cores, 0), exp_vault(VAULTS, 0);
    auto issue = [&](int c, int v, Request::Type type) {
        Request req(addr_in_vault(v, rnd() % 4), type, cb, c);
        while (!mem.send(req)) mem.tick();
        exp_vault[v]++;
        if (v == c % VAULTS) exp_local[c]++; else exp_remote[c]++;
    };
    for (int c = 0; c < cores; c++) {
        for (int v = 0; v < VAULTS; v++)
            for (int n = 0; n < 1 + (c + v) % 3; n++) issue(c, v, Request::Type::READ);
        issue(c, c % VAULTS, Request::Type::WRITE);
        issue(c, (c + 5) % VAULTS, Request::Type::WRITE);
        issue(c, (c + 5) % VAULTS, Request::Type::WRITE);
    }
    for (int i = 0; i < 200000; i++) mem.tick();
    mem.finish();
    Stats_ramulator::statlist.printall();

    Stat chan = read_stat(stats, "incoming_requests_per_channel", VAULTS);
    Stat loc = read_stat(stats, "local_vault_requests", cores);
    Stat rem = read_stat(stats, "remote_vault_requests", cores);
    Stat frac = read_stat(stats, "remote_vault_fraction", 0);

    // T1: the counters exist in the stats file.
    std::printf("T1 counters are reported\n");
    CHECK(loc.total >= 0 && rem.total >= 0 && frac.total >= 0,
          "missing stats: local=%g remote=%g fraction=%g", loc.total, rem.total, frac.total);
    CHECK((int)loc.elem.size() == cores && (int)rem.elem.size() == cores,
          "expected %d per-core entries, got %zu/%zu", cores, loc.elem.size(), rem.elem.size());

    // T2: address-to-vault mapping is (addr >> 8) & 31 (the Step 1 assumption).
    std::printf("T2 vault mapping (addr >> 8) & 31\n");
    int bad_vaults = 0;
    for (int v = 0; v < VAULTS && v < (int)chan.elem.size(); v++)
        if (chan.elem[v] != exp_vault[v]) bad_vaults++;
    CHECK((int)chan.elem.size() == VAULTS && bad_vaults == 0,
          "%d vaults received a different number of requests than addressed", bad_vaults);

    if (pim) {
        // T3: per-core local/remote counts, home vault = core % 32 (also for 64 cores).
        std::printf("T3 local/remote per core\n");
        int bad = 0;
        for (int c = 0; c < cores && c < (int)loc.elem.size() && c < (int)rem.elem.size(); c++)
            if (loc.elem[c] != exp_local[c] || rem.elem[c] != exp_remote[c]) {
                if (bad++ < 3)
                    std::printf("  core %d: local %g (exp %g) remote %g (exp %g)\n", c,
                                loc.elem[c], exp_local[c], rem.elem[c], exp_remote[c]);
            }
        CHECK(bad == 0, "%d cores with wrong local/remote counts", bad);

        // T4: fraction = remote / (local + remote).
        std::printf("T4 remote fraction\n");
        double L = 0, R = 0;
        for (int c = 0; c < cores; c++) { L += exp_local[c]; R += exp_remote[c]; }
        CHECK(std::fabs(frac.total - R / (L + R)) < 1e-5,
              "fraction %g, expected %g", frac.total, R / (L + R));
    } else {
        // T5: in host (non-PIM) mode, nothing is counted.
        std::printf("T5 host mode counts nothing\n");
        CHECK(loc.total == 0 && rem.total == 0 && frac.total == 0,
              "host mode counted local=%g remote=%g fraction=%g", loc.total, rem.total, frac.total);
    }

    std::printf("%d checks passed, %d failed\n", g_pass, g_fail);
    return g_fail != 0;
}
