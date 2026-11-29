#ifndef __CONTROLLER_H
#define __CONTROLLER_H

#include <cassert>
#include <cstdio>
#include <deque>
#include <fstream>
#include <list>
#include <string>
#include <vector>
#include <iostream>
#include "Config.h"
#include "DRAM.h"
#include "Refresh.h"
#include "Request.h"
#include "Scheduler.h"
#include "Statistics.h"
#include "HMC.h"
#include "ALDRAM.h"
#include "SALP.h"
#include "TLDRAM.h"
#include "WideIO2.h"
#include "DDR4.h"
#include "GDDR5.h"
#include "HBM.h"

using namespace std;

namespace ramulator
{

template <typename T>
class Controller
{
public:
    // For counting bandwidth

    ScalarStat* read_transaction_bytes;
    ScalarStat* write_transaction_bytes;
    ScalarStat* row_hits;
    ScalarStat* row_misses;
    ScalarStat* row_conflicts;
    VectorStat* read_row_hits;
    VectorStat* read_row_misses;
    VectorStat* read_row_conflicts;
    VectorStat* write_row_hits;
    VectorStat* write_row_misses;
    VectorStat* write_row_conflicts;

    ScalarStat* read_latency_sum;
    ScalarStat* queueing_latency_sum;

    ScalarStat* req_queue_length_sum;
    ScalarStat* read_req_queue_length_sum;
    ScalarStat* write_req_queue_length_sum;
    // DRAM power estimation statistics
    ScalarStat act_energy;
    ScalarStat pre_energy;
    ScalarStat read_energy;
    ScalarStat write_energy;

    ScalarStat act_stdby_energy;
    ScalarStat pre_stdby_energy;
    ScalarStat idle_energy_act;
    ScalarStat idle_energy_pre;

    ScalarStat f_act_pd_energy;
    ScalarStat f_pre_pd_energy;
    ScalarStat s_act_pd_energy;
    ScalarStat s_pre_pd_energy;
    ScalarStat sref_energy;
    ScalarStat sref_ref_energy;
    ScalarStat sref_ref_act_energy;
    ScalarStat sref_ref_pre_energy;

    ScalarStat spup_energy;
    ScalarStat spup_ref_energy;
    ScalarStat spup_ref_act_energy;
    ScalarStat spup_ref_pre_energy;
    ScalarStat pup_act_energy;
    ScalarStat pup_pre_energy;

    ScalarStat IO_power;
    ScalarStat WR_ODT_power;
    ScalarStat TermRD_power;
    ScalarStat TermWR_power;

    ScalarStat read_io_energy;
    ScalarStat write_term_energy;
    ScalarStat read_oterm_energy;
    ScalarStat write_oterm_energy;
    ScalarStat io_term_energy;

    ScalarStat ref_energy;

    ScalarStat total_energy;
    ScalarStat average_power;

    // drampower counter

    // Number of activate commands
    ScalarStat numberofacts_s;
    // Number of precharge commands
    ScalarStat numberofpres_s;
    // Number of reads commands
    ScalarStat numberofreads_s;
    // Number of writes commands
    ScalarStat numberofwrites_s;
    // Number of refresh commands
    ScalarStat numberofrefs_s;
    // Number of precharge cycles
    ScalarStat precycles_s;
    // Number of active cycles
    ScalarStat actcycles_s;
    // Number of Idle cycles in the active state
    ScalarStat idlecycles_act_s;
    // Number of Idle cycles in the precharge state
    ScalarStat idlecycles_pre_s;
    // Number of fast-exit activate power-downs
    ScalarStat f_act_pdns_s;
    // Number of slow-exit activate power-downs
    ScalarStat s_act_pdns_s;
    // Number of fast-exit precharged power-downs
    ScalarStat f_pre_pdns_s;
    // Number of slow-exit activate power-downs
    ScalarStat s_pre_pdns_s;
    // Number of self-refresh commands
    ScalarStat numberofsrefs_s;
    // Number of clock cycles in fast-exit activate power-down mode
    ScalarStat f_act_pdcycles_s;
    // Number of clock cycles in slow-exit activate power-down mode
    ScalarStat s_act_pdcycles_s;
    // Number of clock cycles in fast-exit precharged power-down mode
    ScalarStat f_pre_pdcycles_s;
    // Number of clock cycles in slow-exit precharged power-down mode
    ScalarStat s_pre_pdcycles_s;
    // Number of clock cycles in self-refresh mode
    ScalarStat sref_cycles_s;
    // Number of clock cycles in activate power-up mode
    ScalarStat pup_act_cycles_s;
    // Number of clock cycles in precharged power-up mode
    ScalarStat pup_pre_cycles_s;
    // Number of clock cycles in self-refresh power-up mode
    ScalarStat spup_cycles_s;

    // Number of active auto-refresh cycles in self-refresh mode
    ScalarStat sref_ref_act_cycles_s;
    // Number of precharged auto-refresh cycles in self-refresh mode
    ScalarStat sref_ref_pre_cycles_s;
    // Number of active auto-refresh cycles during self-refresh exit
    ScalarStat spup_ref_act_cycles_s;
    // Number of precharged auto-refresh cycles during self-refresh exit
    ScalarStat spup_ref_pre_cycles_s;

    //libDRAMPower* drampower;
    long update_counter = 0;

public:
    /* Member Variables */
    long clk = 0;
    DRAM<T>* channel;

    Scheduler<T>* scheduler;  // determines the highest priority request whose commands will be issued
    RowPolicy<T>* rowpolicy;  // determines the row-policy (e.g., closed-row vs. open-row)
    RowTable<T>* rowtable;  // tracks metadata about rows (e.g., which are open and for how long)
    Refresh<T>* refresh;

    struct Queue {
        list<Request> q;
        unsigned int max = 32;
        unsigned int size() {return q.size();}
    };

    Queue readq;  // queue for read requests
    Queue writeq;  // queue for write requests
    Queue otherq;  // queue for all "other" requests (e.g., refresh)
    Queue dmaq;    // OCCARB: separate logical queue for NIC DMA requests (reads and writes)

    // OCCARB: how the controller arbitrates between the core queue and the DMA queue.
    //   FRFCFS    : FR-FCFS over both queues (row hit, then ready, then oldest)  [paper: NEUTRAL]
    //   CoreFirst : core request if one can issue; DMA only in slots no core request can use [RELAXED]
    //   DMAFirst  : DMA request if one can issue (row hits first); else core       [URGENT]
    //   OCCARB    : switches between the three above from the I/O buffer occupancy (Step 7)
    enum class SrcPolicy { FRFCFS, CoreFirst, DMAFirst, OCCARB, BLISS } src_policy = SrcPolicy::FRFCFS;
    long dma_cmds = 0, core_cmds = 0;  // requests started, per source (for checks)

    // OCCARB (paper Sec. II-B, Table I): RELAXED (o < lo) -> CoreFirst, NEUTRAL (lo <= o < hi) -> FRFCFS,
    // URGENT (o >= hi, held until o < lo) -> DMAFirst.
    enum class OccMode { RELAXED = 0, NEUTRAL = 1, URGENT = 2 } occ_mode = OccMode::RELAXED;
    double occ_theta_lo = 0.25, occ_theta_hi = 0.75;
    bool occ_from_dmaq = false;        // fallback signal: own DMA queue fill instead of the NIC sideband
    int occ_bits = 2;                  // quantisation of the DMA-queue signal
    int io_level = 0, io_levels = 4;   // last level received over the NIC sideband
    bool relaxed_strict = false;       // option: in RELAXED/CoreFirst, no DMA to a bank with any queued core request
    long occ_transitions = 0, occ_mode_cycles[3] = {0, 0, 0}, strict_blocked = 0;
    ScalarStat occ_relaxed_cycles, occ_neutral_cycles, occ_urgent_cycles, occ_transitions_stat;

    // ---- BLISS baseline (Subramanian et al., ICCD 2014), used as src_policy = BLISS ----
    // A source (core id, or the NIC = 64) served more than bliss_threshold times in a row is blacklisted;
    // non-blacklisted requests go first, then ready row hits, then ready, then oldest. Cleared every bliss_clear_cycles.
    int bliss_threshold = 4;
    long bliss_clear_cycles = 10000;
    int bliss_last_src = -1, bliss_streak = 0;
    vector<bool> bliss_black = vector<bool>(65, false);
    long bliss_blacklistings = 0;
    ScalarStat bliss_blacklist_stat;
    int bliss_src(const Request& r) { return r.is_dma ? 64 : min(max(r.coreid, 0), 63); }
    bool bliss_bl(const Request& r) { return bliss_black[bliss_src(r)]; }
    void bliss_config(const Config& c)
    {
        if (c["bliss_threshold"] != "") bliss_threshold = stoi(c["bliss_threshold"]);
        if (c["bliss_clear_cycles"] != "") bliss_clear_cycles = stol(c["bliss_clear_cycles"]);
        bliss_blacklist_stat.name("bliss_blacklistings_" + to_string(channel->id)).desc("BLISS blacklist events").precision(0);
        if (channel->id == 0) printf("[RAMULATOR] BLISS: threshold=%d clear_cycles=%ld\n", bliss_threshold, bliss_clear_cycles);
    }
    void bliss_tick() { if (clk % bliss_clear_cycles == 0) bliss_black.assign(bliss_black.size(), false); }
    void bliss_served(const Request& r)
    {
        int s = bliss_src(r);
        if (s == bliss_last_src) bliss_streak++; else { bliss_last_src = s; bliss_streak = 1; }
        if (bliss_streak > bliss_threshold && !bliss_black[s]) { bliss_black[s] = true; bliss_blacklistings++; ++bliss_blacklist_stat; }
    }
    bool bliss_better(list<Request>::iterator a, list<Request>::iterator b)  // true if a should go before b
    {
        bool ba = bliss_bl(*a), bb = bliss_bl(*b);
        if (ba != bb) return !ba;
        bool ra = is_ready(a), rb = is_ready(b);
        bool ha = ra && is_row_hit(a), hb = rb && is_row_hit(b);
        if (ha != hb) return ha;
        if (ra != rb) return ra;
        return a->arrive < b->arrive;
    }
    list<Request>::iterator bliss_head(list<Request>& q)
    {
        auto head = q.begin();
        for (auto it = q.begin(); it != q.end(); ++it) if (it != head && bliss_better(it, head)) head = it;
        return head;
    }

    deque<Request> pending;  // read requests that are about to receive data from DRAM
    deque<Request> pending_write;  // read requests that are about to receive data from DRAM
    bool write_mode = false;  // whether write requests should be prioritized over reads
    //long refreshed = 0;  // last time refresh requests were generated

    /* Command trace for DRAMPower 3.1 */
    string cmd_trace_prefix = "cmd-trace-";
    vector<ofstream> cmd_trace_files;
    bool record_cmd_trace = false;
    /* Commands to stdout */
    bool print_cmd_trace = false;
    bool with_drampower = false;

    // ideal DRAM
    bool no_DRAM_latency = false;
    bool unlimit_bandwidth = false;

    void fake_ideal_DRAM(const Config& configs) {
        if (configs["no_DRAM_latency"] == "true") {
          no_DRAM_latency = true;
          scheduler->type = Scheduler<T>::Type::FRFCFS;
        }
        if (configs["unlimit_bandwidth"] == "true") {
          unlimit_bandwidth = true;
          printf("nBL: %d\n", channel->spec->speed_entry.nBL);
          assert(channel->spec->speed_entry.nBL == 0);
          assert(channel->spec->read_latency == channel->spec->speed_entry.nCL);
          assert(channel->spec->speed_entry.nCCD == 1);
        }
    }

    /* Constructor */
    Controller(const Config& configs, DRAM<T>* channel) :
        channel(channel),
        scheduler(new Scheduler<T>(this)),
        rowpolicy(new RowPolicy<T>(this)),
        rowtable(new RowTable<T>(this)),
        refresh(new Refresh<T>(this)),
        cmd_trace_files(channel->children.size())
    {
        record_cmd_trace = configs.record_cmd_trace();
        print_cmd_trace = configs.print_cmd_trace();
        if (record_cmd_trace){
            if (configs["cmd_trace_prefix"] != "") {
              cmd_trace_prefix = configs["cmd_trace_prefix"];
            }
            string prefix = cmd_trace_prefix + "chan-" + to_string(channel->id) + "-rank-";
            string suffix = ".cmdtrace";
            for (unsigned int i = 0; i < channel->children.size(); i++)
                cmd_trace_files[i].open(prefix + to_string(i) + suffix);
        }
        with_drampower = false;
        fake_ideal_DRAM(configs);
        // OCCARB: configurable read/write queue depth (default 32 when absent)
        if (configs["queue_size"] != "") {
            readq.max = writeq.max = stoul(configs["queue_size"]);
        }
        dmaq.max = readq.max;
        // OCCARB: source arbitration policy (default FRFCFS)
        if (configs["src_policy"] == "" || configs["src_policy"] == "FRFCFS") src_policy = SrcPolicy::FRFCFS;
        else if (configs["src_policy"] == "CoreFirst") src_policy = SrcPolicy::CoreFirst;
        else if (configs["src_policy"] == "DMAFirst")  src_policy = SrcPolicy::DMAFirst;
        else if (configs["src_policy"] == "OCCARB")    src_policy = SrcPolicy::OCCARB;
        else if (configs["src_policy"] == "BLISS")     { src_policy = SrcPolicy::BLISS; bliss_config(configs); }
        else { printf("[RAMULATOR] unknown src_policy '%s'\n", configs["src_policy"].c_str()); assert(false); exit(1); }
        if (channel->id == 0)
            printf("[RAMULATOR] Controller queue depth: readq=%u writeq=%u dmaq=%u, src_policy=%s\n",
                   readq.max, writeq.max, dmaq.max, configs["src_policy"] == "" ? "FRFCFS" : configs["src_policy"].c_str());
        // OCCARB parameters
        if (configs["occarb_theta_lo"] != "") occ_theta_lo = stod(configs["occarb_theta_lo"]);
        if (configs["occarb_theta_hi"] != "") occ_theta_hi = stod(configs["occarb_theta_hi"]);
        if (configs["occarb_occ_bits"] != "") occ_bits = stoi(configs["occarb_occ_bits"]);
        occ_from_dmaq = (configs["occarb_source"] == "dmaq");
        relaxed_strict = (configs["relaxed_strict"] == "on" || configs["relaxed_strict"] == "true");
        if (occ_theta_lo > occ_theta_hi) { printf("[RAMULATOR] occarb_theta_lo > occarb_theta_hi\n"); assert(false); exit(1); }
        if (src_policy == SrcPolicy::OCCARB) {
            string ch = to_string(channel->id);
            occ_relaxed_cycles.name("occarb_relaxed_cycles_" + ch).desc("Controller cycles in RELAXED mode").precision(0);
            occ_neutral_cycles.name("occarb_neutral_cycles_" + ch).desc("Controller cycles in NEUTRAL mode").precision(0);
            occ_urgent_cycles.name("occarb_urgent_cycles_" + ch).desc("Controller cycles in URGENT mode").precision(0);
            occ_transitions_stat.name("occarb_transitions_" + ch).desc("OCCARB mode changes").precision(0);
            if (channel->id == 0)
                printf("[RAMULATOR] OCCARB: theta_lo=%.4f theta_hi=%.4f source=%s occ_bits(dmaq)=%d\n",
                       occ_theta_lo, occ_theta_hi, occ_from_dmaq ? "dmaq" : "nic", occ_bits);
        }
        if (relaxed_strict && channel->id == 0) printf("[RAMULATOR] relaxed_strict=on\n");
        if (with_drampower) {
          act_energy
              .name("act_energy_" + to_string(channel->id))
              .desc("act_energy_" + to_string(channel->id))
              .precision(6)
              ;
          pre_energy
              .name("pre_energy_" + to_string(channel->id))
              .desc("pre_energy_" + to_string(channel->id))
              .precision(6)
              ;
          read_energy
              .name("read_energy_" + to_string(channel->id))
              .desc("read_energy_" + to_string(channel->id))
              .precision(6)
              ;
          write_energy
              .name("write_energy_" + to_string(channel->id))
              .desc("write_energy_" + to_string(channel->id))
              .precision(6)
              ;

          act_stdby_energy
              .name("act_stdby_energy_" + to_string(channel->id))
              .desc("act_stdby_energy_" + to_string(channel->id))
              .precision(6)
              ;

          pre_stdby_energy
              .name("pre_stdby_energy_" + to_string(channel->id))
              .desc("pre_stdby_energy_" + to_string(channel->id))
              .precision(6)
              ;

          idle_energy_act
              .name("idle_energy_act_" + to_string(channel->id))
              .desc("idle_energy_act_" + to_string(channel->id))
              .precision(6)
              ;

          idle_energy_pre
              .name("idle_energy_pre_" + to_string(channel->id))
              .desc("idle_energy_pre_" + to_string(channel->id))
              .precision(6)
              ;

          f_act_pd_energy
              .name("f_act_pd_energy_" + to_string(channel->id))
              .desc("f_act_pd_energy_" + to_string(channel->id))
              .precision(6)
              ;
          f_pre_pd_energy
              .name("f_pre_pd_energy_" + to_string(channel->id))
              .desc("f_pre_pd_energy_" + to_string(channel->id))
              .precision(6)
              ;
          s_act_pd_energy
              .name("s_act_pd_energy_" + to_string(channel->id))
              .desc("s_act_pd_energy_" + to_string(channel->id))
              .precision(6)
              ;
          s_pre_pd_energy
              .name("s_pre_pd_energy_" + to_string(channel->id))
              .desc("s_pre_pd_energy_" + to_string(channel->id))
              .precision(6)
              ;
          sref_energy
              .name("sref_energy_" + to_string(channel->id))
              .desc("sref_energy_" + to_string(channel->id))
              .precision(6)
              ;
          sref_ref_energy
              .name("sref_ref_energy_" + to_string(channel->id))
              .desc("sref_ref_energy_" + to_string(channel->id))
              .precision(6)
              ;
          sref_ref_act_energy
              .name("sref_ref_act_energy_" + to_string(channel->id))
              .desc("sref_ref_act_energy_" + to_string(channel->id))
              .precision(6)
              ;
          sref_ref_pre_energy
              .name("sref_ref_pre_energy_" + to_string(channel->id))
              .desc("sref_ref_pre_energy_" + to_string(channel->id))
              .precision(6)
              ;

          spup_energy
              .name("spup_energy_" + to_string(channel->id))
              .desc("spup_energy_" + to_string(channel->id))
              .precision(6)
              ;
          spup_ref_energy
              .name("spup_ref_energy_" + to_string(channel->id))
              .desc("spup_ref_energy_" + to_string(channel->id))
              .precision(6)
              ;
          spup_ref_act_energy
              .name("spup_ref_act_energy_" + to_string(channel->id))
              .desc("spup_ref_act_energy_" + to_string(channel->id))
              .precision(6)
              ;
          spup_ref_pre_energy
              .name("spup_ref_pre_energy_" + to_string(channel->id))
              .desc("spup_ref_pre_energy_" + to_string(channel->id))
              .precision(6)
              ;
          pup_act_energy
              .name("pup_act_energy_" + to_string(channel->id))
              .desc("pup_act_energy_" + to_string(channel->id))
              .precision(6)
              ;
          pup_pre_energy
              .name("pup_pre_energy_" + to_string(channel->id))
              .desc("pup_pre_energy_" + to_string(channel->id))
              .precision(6)
              ;

          IO_power
              .name("IO_power_" + to_string(channel->id))
              .desc("IO_power_" + to_string(channel->id))
              .precision(6)
              ;
          WR_ODT_power
              .name("WR_ODT_power_" + to_string(channel->id))
              .desc("WR_ODT_power_" + to_string(channel->id))
              .precision(6)
              ;
          TermRD_power
              .name("TermRD_power_" + to_string(channel->id))
              .desc("TermRD_power_" + to_string(channel->id))
              .precision(6)
              ;
          TermWR_power
              .name("TermWR_power_" + to_string(channel->id))
              .desc("TermWR_power_" + to_string(channel->id))
              .precision(6)
              ;

          read_io_energy
              .name("read_io_energy_" + to_string(channel->id))
              .desc("read_io_energy_" + to_string(channel->id))
              .precision(6)
              ;
          write_term_energy
              .name("write_term_energy_" + to_string(channel->id))
              .desc("write_term_energy_" + to_string(channel->id))
              .precision(6)
              ;
          read_oterm_energy
              .name("read_oterm_energy_" + to_string(channel->id))
              .desc("read_oterm_energy_" + to_string(channel->id))
              .precision(6)
              ;
          write_oterm_energy
              .name("write_oterm_energy_" + to_string(channel->id))
              .desc("write_oterm_energy_" + to_string(channel->id))
              .precision(6)
              ;
          io_term_energy
              .name("io_term_energy_" + to_string(channel->id))
              .desc("io_term_energy_" + to_string(channel->id))
              .precision(6)
              ;

          ref_energy
              .name("ref_energy_" + to_string(channel->id))
              .desc("ref_energy_" + to_string(channel->id))
              .precision(6)
              ;

          total_energy
              .name("total_energy_" + to_string(channel->id))
              .desc("total_energy_" + to_string(channel->id))
              .precision(6)
              ;
          average_power
              .name("average_power_" + to_string(channel->id))
              .desc("average_power_" + to_string(channel->id))
              .precision(6)
              ;

          numberofacts_s
              .name("numberofacts_s_" + to_string(channel->id))
              .desc("Number of activate commands_" + to_string(channel->id))
              .precision(0)
              ;
          numberofpres_s
              .name("numberofpres_s_" + to_string(channel->id))
              .desc("Number of precharge commands_" + to_string(channel->id))
              .precision(0)
              ;
          numberofreads_s
              .name("numberofreads_s_" + to_string(channel->id))
              .desc("Number of reads commands_" + to_string(channel->id))
              .precision(0)
              ;
          numberofwrites_s
              .name("numberofwrites_s_" + to_string(channel->id))
              .desc("Number of writes commands_" + to_string(channel->id))
              .precision(0)
              ;
          numberofrefs_s
              .name("numberofrefs_s_" + to_string(channel->id))
              .desc("Number of refresh commands_" + to_string(channel->id))
              .precision(0)
              ;
          precycles_s
              .name("precycles_s_" + to_string(channel->id))
              .desc("Number of precharge cycles_" + to_string(channel->id))
              .precision(0)
              ;
          actcycles_s
              .name("actcycles_s_" + to_string(channel->id))
              .desc("Number of active cycles_" + to_string(channel->id))
              .precision(0)
              ;
          idlecycles_act_s
              .name("idlecycles_act_s_" + to_string(channel->id))
              .desc("Number of Idle cycles in the active state_" + to_string(channel->id))
              .precision(0)
              ;
          idlecycles_pre_s
              .name("idlecycles_pre_s_" + to_string(channel->id))
              .desc("Number of Idle cycles in the precharge state_" + to_string(channel->id))
              .precision(0)
              ;
          f_act_pdns_s
              .name("f_act_pdns_s_" + to_string(channel->id))
              .desc("Number of fast-exit activate power-downs_" + to_string(channel->id))
              .precision(0)
              ;
          s_act_pdns_s
              .name("s_act_pdns_s_" + to_string(channel->id))
              .desc("Number of slow-exit activate power-downs_" + to_string(channel->id))
              .precision(0)
              ;
          f_pre_pdns_s
              .name("f_pre_pdns_s_" + to_string(channel->id))
              .desc("Number of fast-exit precharged power-downs_" + to_string(channel->id))
              .precision(0)
              ;
          s_pre_pdns_s
              .name("s_pre_pdns_s_" + to_string(channel->id))
              .desc("Number of slow-exit activate power-downs_" + to_string(channel->id))
              .precision(0)
              ;
          numberofsrefs_s
              .name("numberofsrefs_s_" + to_string(channel->id))
              .desc("Number of self-refresh commands_" + to_string(channel->id))
              .precision(0)
              ;
          f_act_pdcycles_s
              .name("f_act_pdcycles_s_" + to_string(channel->id))
              .desc("Number of clock cycles in fast-exit activate power-down mode_" + to_string(channel->id))
              .precision(0)
              ;
          s_act_pdcycles_s
              .name("s_act_pdcycles_s_" + to_string(channel->id))
              .desc("Number of clock cycles in slow-exit activate power-down mode_" + to_string(channel->id))
              .precision(0)
              ;
          f_pre_pdcycles_s
              .name("f_pre_pdcycles_s_" + to_string(channel->id))
              .desc("Number of clock cycles in fast-exit precharged power-down mode_" + to_string(channel->id))
              .precision(0)
              ;
          s_pre_pdcycles_s
              .name("s_pre_pdcycles_s_" + to_string(channel->id))
              .desc("Number of clock cycles in slow-exit precharged power-down mode_" + to_string(channel->id))
              .precision(0)
              ;
          sref_cycles_s
              .name("sref_cycles_s_" + to_string(channel->id))
              .desc("Number of clock cycles in self-refresh mode_" + to_string(channel->id))
              .precision(0)
              ;
          pup_act_cycles_s
              .name("pup_act_cycles_s_" + to_string(channel->id))
              .desc("Number of clock cycles in activate power-up mode_" + to_string(channel->id))
              .precision(0)
              ;
          pup_pre_cycles_s
              .name("pup_pre_cycles_s_" + to_string(channel->id))
              .desc("Number of clock cycles in precharged power-up mode_" + to_string(channel->id))
              .precision(0)
              ;
          spup_cycles_s
              .name("spup_cycles_s_" + to_string(channel->id))
              .desc("Number of clock cycles in self-refresh power-up mode_" + to_string(channel->id))
              .precision(0)
              ;
          sref_ref_act_cycles_s
              .name("sref_ref_act_cycles_s_" + to_string(channel->id))
              .desc("Number of active auto-refresh cycles in self-refresh mode_" + to_string(channel->id))
              .precision(0)
              ;
          sref_ref_pre_cycles_s
              .name("sref_ref_pre_cycles_s_" + to_string(channel->id))
              .desc("Number of precharged auto-refresh cycles in self-refresh mode_" + to_string(channel->id))
              .precision(0)
              ;
          spup_ref_act_cycles_s
              .name("spup_ref_act_cycles_s_" + to_string(channel->id))
              .desc("Number of active auto-refresh cycles during self-refresh exit_" + to_string(channel->id))
              .precision(0)
              ;
          spup_ref_pre_cycles_s
              .name("spup_ref_pre_cycles_s_" + to_string(channel->id))
              .desc("Number of precharged auto-refresh cycles during self-refresh exit_" + to_string(channel->id))
              .precision(0)
              ;
        }
    }

    ~Controller(){
        delete scheduler;
        delete rowpolicy;
        delete rowtable;
        delete channel;
        delete refresh;
        for (auto& file : cmd_trace_files)
            file.close();
        cmd_trace_files.clear();
    }

    void finish(long dram_cycles) {
      channel->finish(dram_cycles);
    }

    /* Member Functions */
    Queue& get_queue(Request::Type type)
    {
        switch (int(type)) {
            case int(Request::Type::READ): return readq;
            case int(Request::Type::WRITE): return writeq;
            default: return otherq;
        }
    }

    bool enqueue(Request& req)
    {
        Queue& queue = req.is_dma ? dmaq : get_queue(req.type);  // OCCARB: DMA -> its own queue
        if (queue.max == queue.size())
            return false;

        req.arrive = clk;
        queue.q.push_back(req);
        // shortcut for read requests, if a write to same addr exists
        // necessary for coherence
        if (!req.is_dma && req.type == Request::Type::READ && find_if(writeq.q.begin(), writeq.q.end(),
                [req](Request& wreq){ return req.addr == wreq.addr;}) != writeq.q.end()){
            req.depart = clk + 1;
            pending.push_back(req);
            readq.q.pop_back();
        }

        return true;
    }

    void tick()
    {
        clk++;
        (*req_queue_length_sum) += readq.size() + writeq.size() + dmaq.size() + pending.size();
        if (src_policy == SrcPolicy::OCCARB) occ_update();  // OCCARB: mode for this cycle
        if (src_policy == SrcPolicy::BLISS) bliss_tick();   // BLISS: periodic blacklist clear
        (*read_req_queue_length_sum) += readq.size() + pending.size();
        (*write_req_queue_length_sum) += writeq.size();

        /*** 1. Serve completed reads ***/
        if (pending.size()) {
            Request& req = pending[0];
            if (req.depart <= clk) {
                if (req.depart - req.arrive > 1) { // this request really accessed a row (when a read accesses the same address of a previous write, it directly returns. See how this is handled in enqueue function)
                  (*read_latency_sum) += req.depart - req.arrive;
                    channel->update_serving_requests(
                      req.addr_vec.data(), -1, clk);
                }

                req.callback(req);
                pending.pop_front();
            }
        }

        /*** 1.1. Serve completed writes ***/
        if (pending_write.size()) {
            Request& req = pending_write[0];
            if (req.depart <= clk) {
                req.callback(req);
                pending_write.pop_front();
            }
        }

        /*** 2. Refresh scheduler ***/
        refresh->tick_ref();

        /*** 3. Should we schedule writes? ***/
        if (!write_mode) {
            // yes -- write queue is almost full or read queue is empty
            if (writeq.size() >= int(0.8 * writeq.max) || readq.size() == 0)
                write_mode = true;
        }
        else {
            // no -- write queue is almost empty and read queue is not empty
            if (writeq.size() <= int(0.2 * writeq.max) && readq.size() != 0)
                write_mode = false;
        }

        /*** 4. Find the best command to schedule, if any ***/
        Queue* queue = !write_mode ? &readq : &writeq;
        if (otherq.size())
            queue = &otherq;  // "other" requests are rare, so we give them precedence over reads/writes

        auto req = (src_policy == SrcPolicy::BLISS && queue != &otherq) ? bliss_head(queue->q) : scheduler->get_head(queue->q);
        // OCCARB: arbitrate between the core queue's best request and the DMA queue's best request
        // (refresh/"other" requests keep absolute precedence).
        if (dmaq.size() && queue != &otherq) {
            auto dreq = (src_policy == SrcPolicy::BLISS) ? bliss_head(dmaq.q) : scheduler->get_head(dmaq.q);
            if (pick_dma(req, queue->q.end(), dreq)) { queue = &dmaq; req = dreq; }
        }
        if (req == queue->q.end() || !is_ready(req)) {
          if (!no_DRAM_latency) {
            // we couldn't find a command to schedule -- let's try to be speculative
            auto cmd = T::Command::PRE;
            vector<int> victim = rowpolicy->get_victim(cmd);
            if (!victim.empty()){
                issue_cmd(cmd, victim);
            }
            return;  // nothing more to be done this cycle
          } else {
            return;
          }
        }

        if (req->is_first_command) {
            req->is_first_command = false;
            if (req->is_dma) dma_cmds++; else core_cmds++;  // OCCARB
            if (src_policy == SrcPolicy::BLISS) bliss_served(*req);  // BLISS
            int coreid = req->coreid;
            if (req->type == Request::Type::READ || req->type == Request::Type::WRITE) {
              channel->update_serving_requests(req->addr_vec.data(), 1, clk);
            }
            // FIXME: easy to make mistakes when calculating tx. TODO move tx calculation during initialization
            int tx = (channel->spec->prefetch_size * channel->spec->channel_width / 8) * req->burst_count; // req->burst_count is the initial value because req->is_first_command is true
            if (req->type == Request::Type::READ) {
                (*queueing_latency_sum) += clk - req->arrive;
                if (is_row_hit(req)) {
                    ++(*read_row_hits)[coreid];
                    ++(*row_hits);
                } else if (is_row_open(req)) {
                    ++(*read_row_conflicts)[coreid];
                    ++(*row_conflicts);
                } else {
                    ++(*read_row_misses)[coreid];
                    ++(*row_misses);
                }
              (*read_transaction_bytes) += tx;
            } else if (req->type == Request::Type::WRITE) {
              if (is_row_hit(req)) {
                  ++(*write_row_hits)[coreid];
                  ++(*row_hits);
              } else if (is_row_open(req)) {
                  ++(*write_row_conflicts)[coreid];
                  ++(*row_conflicts);
              } else {
                  ++(*write_row_misses)[coreid];
                  ++(*row_misses);
              }
              (*write_transaction_bytes) += tx;
            }
        }

        // issue command on behalf of request
        auto cmd = get_first_cmd(req);
        issue_cmd(cmd, get_addr_vec(cmd, req));

        // check whether this is the last command (which finishes the request)
        if (cmd != channel->spec->translate[int(req->type)])
            return;

        // set a future completion time for read requests
        if (req->type == Request::Type::READ) {
            req->depart = clk + channel->spec->read_latency;
            pending.push_back(*req);
        }

        if (req->type == Request::Type::WRITE) {
            channel->update_serving_requests(req->addr_vec.data(), -1, clk);
            req->depart = clk + channel->spec->write_latency;
            pending_write.push_back(*req);

        }

        // remove request from queue
        queue->q.erase(req);
    }

    // OCCARB: occupancy signal o in [0,1), already quantised (the paper's 2-bit level / levels).
    void set_io_level(int level, int levels) { io_level = level; io_levels = levels; }
    double occupancy()
    {
        if (!occ_from_dmaq) return (double)io_level / io_levels;
        int levels = 1 << occ_bits;
        int l = (int)((double)dmaq.size() * levels / dmaq.max);
        return (double)min(max(l, 0), levels - 1) / levels;
    }
    // OCCARB: two threshold comparisons + hysteresis (Fig. 1b). Called once per controller cycle.
    void occ_update()
    {
        double o = occupancy();
        OccMode m = occ_mode;
        if (m == OccMode::URGENT) { if (o < occ_theta_lo) m = OccMode::RELAXED; }
        else if (o >= occ_theta_hi) m = OccMode::URGENT;
        else if (o >= occ_theta_lo) m = OccMode::NEUTRAL;
        else m = OccMode::RELAXED;
        if (m != occ_mode) { occ_transitions++; ++occ_transitions_stat; occ_mode = m; }
        occ_mode_cycles[int(m)]++;
        if (m == OccMode::RELAXED) ++occ_relaxed_cycles;
        else if (m == OccMode::NEUTRAL) ++occ_neutral_cycles;
        else ++occ_urgent_cycles;
    }
    // OCCARB option relaxed_strict: is any core request (read or write queue) waiting for this bank?
    bool bank_has_core_req(list<Request>::iterator dma)
    {
        int lb = int(T::Level::Bank);
        auto same_bank = [&](const Request& r) {
            for (int l = 0; l <= lb; l++) if (r.addr_vec[l] != dma->addr_vec[l]) return false;
            return true; };
        for (auto& r : readq.q)  if (same_bank(r)) return true;
        for (auto& r : writeq.q) if (same_bank(r)) return true;
        return false;
    }

    // OCCARB: true if the DMA candidate should be served instead of the core candidate.
    bool pick_dma(list<Request>::iterator core, list<Request>::iterator core_end, list<Request>::iterator dma)
    {
        if (dma == dmaq.q.end()) return false;
        if (core == core_end) return true;
        bool cr = is_ready(core), dr = is_ready(dma);
        SrcPolicy p = src_policy;
        if (p == SrcPolicy::OCCARB)
            p = occ_mode == OccMode::RELAXED ? SrcPolicy::CoreFirst :
                occ_mode == OccMode::NEUTRAL ? SrcPolicy::FRFCFS : SrcPolicy::DMAFirst;
        switch (p) {
            case SrcPolicy::CoreFirst:
                if (!(!cr && dr)) return false;
                if (relaxed_strict && bank_has_core_req(dma)) { strict_blocked++; return false; }
                return true;
            case SrcPolicy::BLISS:     return bliss_better(dma, core);
            case SrcPolicy::DMAFirst:  return dr || !cr;
            case SrcPolicy::FRFCFS:
            default: {
                bool ch = cr && is_row_hit(core), dh = dr && is_row_hit(dma);
                if (ch != dh) return dh;
                if (cr != dr) return dr;
                return dma->arrive < core->arrive;
            }
        }
    }

    bool is_ready(list<Request>::iterator req)
    {
        typename T::Command cmd = get_first_cmd(req);
        return channel->check(cmd, req->addr_vec.data(), clk);
    }

    bool is_ready(typename T::Command cmd, const vector<int>& addr_vec)
    {
        return channel->check(cmd, addr_vec.data(), clk);
    }

    bool is_row_hit(list<Request>::iterator req)
    {
        // cmd must be decided by the request type, not the first cmd
        typename T::Command cmd = channel->spec->translate[int(req->type)];
        return channel->check_row_hit(cmd, req->addr_vec.data());
    }

    bool is_row_hit(typename T::Command cmd, const vector<int>& addr_vec)
    {
        return channel->check_row_hit(cmd, addr_vec.data());
    }

    bool is_row_open(list<Request>::iterator req)
    {
        // cmd must be decided by the request type, not the first cmd
        typename T::Command cmd = channel->spec->translate[int(req->type)];
        return channel->check_row_open(cmd, req->addr_vec.data());
    }

    bool is_row_open(typename T::Command cmd, const vector<int>& addr_vec)
    {
        return channel->check_row_open(cmd, addr_vec.data());
    }

    void update_temp(ALDRAM::Temp current_temperature)
    {
    }

    // For telling whether this channel is busying in processing read or write
    bool is_active() {
      return (channel->cur_serving_requests > 0);
    }

    // For telling whether this channel is under refresh
    bool is_refresh() {
      return clk <= channel->end_of_refreshing;
    }

    void record_core(int coreid) {
    }

private:
    typename T::Command get_first_cmd(list<Request>::iterator req)
    {
        typename T::Command cmd = channel->spec->translate[int(req->type)];
        if (!no_DRAM_latency) {
          return channel->decode(cmd, req->addr_vec.data());
        } else {
          return cmd;
        }
    }

    void issue_cmd(typename T::Command cmd, const vector<int>& addr_vec)
    {
        assert(is_ready(cmd, addr_vec));

        if (with_drampower) {
          int bank_id = addr_vec[int(T::Level::Bank)];
          if (channel->spec->standard_name == "DDR4" || channel->spec->standard_name == "GDDR5" || channel->spec->standard_name == "HBM") {
              // if has bankgroup
              bank_id += addr_vec[int(T::Level::Bank) - 1] * channel->spec->org_entry.count[int(T::Level::Bank)];
          }

          update_counter++;
          if (update_counter == 1000000) {
              update_counter = 0;
          }
        }

        if (!no_DRAM_latency) {
          channel->update(cmd, addr_vec.data(), clk);
          rowtable->update(cmd, addr_vec, clk);
        } else {
          // still have bandwidth restriction (update timing for RD/WR requets)
          channel->update_timing(cmd, addr_vec.data(), clk);
        }
        if (record_cmd_trace){
            // select rank
            auto& file = cmd_trace_files[addr_vec[1]];
            string& cmd_name = channel->spec->command_name[int(cmd)];
            file<<clk<<','<<cmd_name;
            // TODO bad coding here
            if (cmd_name == "PREA" || cmd_name == "REF")
                file<<endl;
            else{
                int bank_id = addr_vec[int(T::Level::Bank)];
                if (channel->spec->standard_name == "DDR4" || channel->spec->standard_name == "GDDR5" || channel->spec->standard_name == "HBM") {
                    bank_id += addr_vec[int(T::Level::Bank) - 1] * channel->spec->org_entry.count[int(T::Level::Bank)];
                }
                file<<','<<bank_id<<endl;
            }
        }
        if (print_cmd_trace){
            printf("%5s %10ld:", channel->spec->command_name[int(cmd)].c_str(), clk);
            for (int lev = 0; lev < int(T::Level::MAX); lev++)
                printf(" %5d", addr_vec[lev]);
            printf("\n");
        }
    }
    vector<int> get_addr_vec(typename T::Command cmd, list<Request>::iterator req){
        return req->addr_vec;
    }
};

template <>
vector<int> Controller<SALP>::get_addr_vec(
    SALP::Command cmd, list<Request>::iterator req);

template <>
bool Controller<SALP>::is_ready(list<Request>::iterator req);

template <>
void Controller<ALDRAM>::update_temp(ALDRAM::Temp current_temperature);

template <>
void Controller<TLDRAM>::tick();

template <>
void Controller<WideIO2>::tick();

template <>
void Controller<DDR4>::fake_ideal_DRAM(const Config& configs);

template <>
void Controller<GDDR5>::fake_ideal_DRAM(const Config& configs);

template <>
void Controller<HBM>::fake_ideal_DRAM(const Config& configs);

} /*namespace ramulator*/

#endif /*__CONTROLLER_H*/
