// OCCARB Step 8 unit tests: BLISS baseline in the Ramulator controller (no ZSim/Pin).
// Usage: test_bliss <base DDR4 cfg> <scratch dir>     (built and run by occarb/step8/run_check.sh)
#include <cstdio>
#include <string>
#include <vector>
#include <fstream>
#include <functional>
#include "RamulatorWrapper.h"
#include "Request.h"
#include "Memory.h"
#include "DDR4.h"
using namespace ramulator;

static int fails = 0;
static void check(bool ok, const std::string& name, const std::string& detail = "") {
    printf("%s %s %s\n", ok ? "PASS" : "FAIL", name.c_str(), detail.c_str());
    if (!ok) fails++;
}
static std::string fmt(const char* f, double a, double b) { char buf[200]; snprintf(buf, sizeof buf, f, a, b); return buf; }

struct Req { long addr; bool dma; int core; long at; Req(long a, bool d, int c, long t = 0) : addr(a), dma(d), core(c), at(t) {} };
struct Result { std::vector<long> done_at; long blacklistings; };

static int cfg_id = 0;
static std::string make_cfg(const std::string& base, const std::string& dir, const std::vector<std::string>& extra) {
    std::string path = dir + "/bliss_" + std::to_string(cfg_id++) + ".cfg";
    std::ifstream in(base); std::ofstream out(path);
    std::string line;
    while (std::getline(in, line))
        if (line.find("src_policy") == std::string::npos && line.find("bliss_") == std::string::npos) out << line << "\n";
    for (auto& e : extra) out << " " << e << "\n";
    return path;
}
static Controller<DDR4>* ctrl_of(RamulatorWrapper& w) { return dynamic_cast<Memory<DDR4>*>(w.mem)->ctrls[0]; }

// Ask Ramulator how it maps an address: (channel, rank, bankgroup, bank, row)
static std::vector<int> decode(const std::string& cfg, long addr) {
    RamulatorWrapper w(cfg.c_str(), 4, 64, false, false, "occarb_step8_decode", false);
    Request q(addr, Request::Type::READ, [](Request&) {}, 0);
    w.send(q);
    auto v = ctrl_of(w)->readq.q.back().addr_vec;
    return std::vector<int>(v.begin(), v.begin() + int(DDR4::Level::Row) + 1);
}
static bool same_bank(const std::vector<int>& a, const std::vector<int>& b) {
    for (int l = 0; l <= int(DDR4::Level::Bank); l++) if (a[l] != b[l]) return false;
    return true;
}

static Result run(const std::string& cfg, const std::vector<Req>& reqs) {
    RamulatorWrapper w(cfg.c_str(), 4, 64, false, false, "occarb_step8_test", false);
    Result r; r.done_at.assign(reqs.size(), -1);
    long now = 0; size_t done = 0;
    for (size_t i = 0; i < reqs.size(); i++) {      // requests listed in non-decreasing send tick `at`
        while (now < reqs[i].at) { w.tick(); now++; }
        auto cb = [&, i](Request&) { r.done_at[i] = now; done++; };
        Request q(reqs[i].addr, Request::Type::READ, cb, reqs[i].core);
        q.is_dma = reqs[i].dma;
        while (!w.send(q)) { w.tick(); now++; }
    }
    while (done < reqs.size() && now < 10000000) { w.tick(); now++; }
    r.blacklistings = ctrl_of(w)->bliss_blacklistings;
    return r;
}
static double mean_lat(const Result& r, const std::vector<Req>& reqs, bool dma) {
    double s = 0; int n = 0;
    for (size_t i = 0; i < reqs.size(); i++) if (reqs[i].dma == dma) { s += r.done_at[i]; n++; }
    return n ? s / n : 0;
}

int main(int argc, char** argv) {
    if (argc < 3) { fprintf(stderr, "usage: %s <base cfg> <scratch dir>\n", argv[0]); return 2; }
    std::string base = argv[1], dir = argv[2];
    std::string cFR = make_cfg(base, dir, {"src_policy = FRFCFS"});
    std::string cBL = make_cfg(base, dir, {"src_policy = BLISS"});
    std::string cBLnever = make_cfg(base, dir, {"src_policy = BLISS", "bliss_threshold = 1000000000"});
    std::string cBLfast = make_cfg(base, dir, {"src_policy = BLISS", "bliss_clear_cycles = 50"});

    // Workload M: a sequential DMA stream (row hits in one row of bank X) + core reads to OTHER rows of the
    // SAME bank X. FR-FCFS serves the DMA row hits first; BLISS blacklists the NIC after 4 in a row, lets cores in.
    long X0 = 0x60000000L;
    std::vector<int> dx = decode(cFR, X0);
    std::vector<long> xs;
    for (long k = 1; xs.size() < 8 && k < 100000; k++) {
        long a = X0 + k * 0x2000L; std::vector<int> d = decode(cFR, a);
        if (same_bank(d, dx) && d.back() != dx.back()) xs.push_back(a);
    }
    check(xs.size() == 8, "8a found 8 other rows in the DMA stream's bank");
    std::vector<Req> M;
    for (int i = 0; i < 48; i++) M.push_back(Req(X0 + i * 64L, true, 0));
    for (int i = 0; i < 8; i++)  M.push_back(Req(xs[i], false, i % 4, 60));   // cores arrive while the DMA row is open
    Result fr = run(cFR, M), bl = run(cBL, M), never = run(cBLnever, M), fast = run(cBLfast, M);
    bool allDone = true;
    for (auto* r : {&fr, &bl, &never, &fast}) for (long t : r->done_at) allDone = allDone && t >= 0;
    check(allDone, "8a every request completes (FRFCFS, BLISS, BLISS variants)");
    check(bl.blacklistings > 0, "8b BLISS blacklists a source served > 4 times in a row", fmt("(%.0f blacklistings, threshold %.0f)", bl.blacklistings, 4));
    double frc = mean_lat(fr, M, false) - 60, blc = mean_lat(bl, M, false) - 60;
    check(blc < frc, "8b BLISS: core reads finish earlier than under FR-FCFS (NIC stream blacklisted)", fmt("(core %.0f vs %.0f ticks)", blc, frc));
    check(never.blacklistings == 0, "8c threshold = 1e9: never blacklists");
    check(fast.blacklistings > bl.blacklistings, "8c faster clearing (50 cycles) -> more re-blacklisting",
          fmt("(%.0f vs %.0f)", fast.blacklistings, bl.blacklistings));

    // Workload D: a single source only (DMA). Blacklisting the only source cannot change the order.
    std::vector<Req> D;
    for (int i = 0; i < 40; i++) D.push_back(Req(0x60000000L + (i % 8) * 0x100000L + (i / 8) * 64L, true, 0));
    Result d1 = run(cBL, D), d2 = run(cBLnever, D);
    check(d1.done_at == d2.done_at && d1.blacklistings > 0, "8d single source: blacklisting does not change the schedule");

    // Workload C: core-only traffic from 4 cores. BLISS must still serve everything; FR-FCFS unaffected by BLISS code.
    std::vector<Req> C;
    for (int i = 0; i < 40; i++) C.push_back(Req(0x20000000L + (long)(i * 7919 % 64) * 0x40000L, false, i % 4));
    Result c1 = run(cBL, C), c2 = run(cFR, C), c3 = run(make_cfg(base, dir, {}), C);
    bool cDone = true; for (long t : c1.done_at) cDone = cDone && t >= 0;
    check(cDone, "8e BLISS core-only traffic completes");
    check(c2.done_at == c3.done_at, "8e no src_policy key == FRFCFS unchanged by the BLISS code");

    printf(fails ? "\n%d FAILED\n" : "\nALL BLISS TESTS PASSED\n", fails);
    return fails ? 1 : 0;
}
