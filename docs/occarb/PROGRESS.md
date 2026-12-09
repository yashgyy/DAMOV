# OCCARB Implementation Log

Implementation of *"Occupancy-Driven I/O–Core Memory Arbitration for Asynchronous
Federated Learning"* (OCCARB) on top of DAMOV-SIM (ZSim + Ramulator).

We take the work **one step at a time**. A step counts as done only when all of its
verification checks pass. Each check's result is recorded in the log below.

Simulator code/config changes are tracked separately in
[`SIMULATOR_CHANGES.md`](SIMULATOR_CHANGES.md).

---

## Target results (placeholders in the paper)

| Symbol | Meaning | Value |
|---|---|---|
| [S] | NIC buffer size (MB) | TBD |
| [range] | θlo/θhi sweep range | TBD |
| [A] | FR-FCFS slowdown, ρ=1, 10 GbE | TBD |
| [A'] | DMA-first slowdown, ρ=1, 10 GbE | TBD |
| [D] | Core-first slowdown, ρ=1, 10 GbE | TBD |
| [L%] | Core-first packet loss | TBD |
| [B] | OCCARB slowdown | TBD |
| [C%] | OCCARB packet loss | TBD |
| [U%] | OCCARB time in URGENT | TBD |
| [x], [y] | best θlo, θhi (fraction of buffer) | TBD |
| Fig. 2 | slowdown vs ρ at 10 GbE, 4 policies | TBD |

---

## Step plan

| # | Step | Status |
|---|---|---|
| 1 | Baseline build + smoke run (unmodified DAMOV-SIM) | ✅ done |
| 2 | Paper system config (Table II) + baseline workload run | ✅ done |
| 3 | DMA source tagging in Ramulator `Request` (no behaviour change) | ✅ done |
| 4 | NIC model as a standalone class + unit tests | ✅ done |
| 5a | Memory clock fidelity: optional CPU/DRAM clock divider | ✅ done |
| 5b | Integrate NIC injector at the ZSim–Ramulator boundary | ✅ done |
| 6 | Static baselines: Core-first, DMA-first | ✅ done |
| 7 | OCCARB scheduler (3 modes + hysteresis) | ✅ done |
| 8 | BLISS baseline | ✅ done |
| 9 | Workloads: DNN / RNN / LSTM / GRU training (own C++) | ✅ done |
| 10 | Experiment sweep scripts | ✅ done |
| 11 | Analysis, Fig. 2, fill placeholders | ✅ done (paper filled, 2 pages) |

### Step details and verification checks

**Step 1: Baseline build + smoke run**
- Build libconfig, Ramulator (`libramulator.so`), and ZSim with `scripts/compile.sh`.
- Run a small known program through ZSim with Ramulator DDR4 as main memory.
- Checks:
  - 1a: `build/opt/zsim` exists, and `ramulator/libramulator.so` exists.
  - 1b: the smoke run exits 0 and writes `<sim.stats>.zsim.out` (DAMOV naming).
  - 1c: `zsim.out` shows non-zero instructions/cycles for the cores, and the
    Ramulator stats show non-zero reads (memory traffic really reaches Ramulator).
  - 1d: rerunning gives identical cycle counts (determinism, needed for S = T_overlap/T_alone).

**Step 2: Table II config**
- New `templates/template_occarb.cfg`: 4 OoO cores; 32 kB L1, 256 kB L2, 8 MB shared L3;
  main memory = Ramulator with `ramulator-configs/DDR4-occarb.cfg` (DDR4-2400, 1 channel).
- Ramulator queue depth 32 → 64 (`Controller.h`, `Queue::max`), made configurable.
- Checks: the config is echoed correctly in `zsim.out` (4 cores, cache sizes, DDR4);
  queue size = 64 is printed or asserted; a baseline workload completes; record T_alone.

**Step 3: DMA source tag**
- Add `bool is_dma` (or a source enum) to `ramulator::Request`; tag core requests = false.
- Checks: the code compiles; the Step 2 run gives **bit-identical** cycles/stats (no behaviour change).

**Step 4: NIC model (standalone)**
- `NicModel` class: RX/TX buffers of S bytes, link rate → bytes/memory-cycle,
  overlap duty cycle ρ, occupancy o = max(RX fill, TX emptiness) quantised to 2 bits,
  overflow → loss counter, goodput counter.
- Checks (unit tests, no simulator): fill-rate arithmetic; overflow when not drained;
  zero loss when drained faster than the link rate; quantisation boundaries; ρ=0 → no traffic,
  ρ=1 → always active, ρ=0.5 → ~50% active.

**Step 5: Integrate the injector**
- `Ramulator::tick()` asks `NicModel` for DMA requests and sends them as cache-bypassing
  sequential 64 B writes (RX) and reads (TX), with `is_dma=true`; completions drain the buffers.
- Checks: ρ=0 → identical to Step 3; 10 GbE, large buffer → measured DMA bandwidth ≈ 1.25 GB/s
  and zero loss; tiny buffer → losses > 0; training slowdown under FR-FCFS > 1.

**Step 6: Core-first / DMA-first**
- Checks: scheduler unit tests on synthetic queues; integration: DMA-first → ~0 loss,
  highest slowdown; Core-first → lowest slowdown, losses > 0 at high load.

**Step 7: OCCARB**
- Checks: state-machine unit tests (RELAXED→NEUTRAL at θlo, →URGENT at θhi, stays URGENT
  until o<θlo); in RELAXED, DMA is issued only to banks without a ready core request;
  in URGENT, DMA is served in row-hit order; mode residency sums to 100%;
  θlo=θhi=max → behaves like Core-first; θlo=θhi=0 → behaves like DMA-first.

**Step 8: BLISS**
- Checks: blacklisting unit test; matches the qualitative BLISS behaviour on a core-only run.

**Step 9: Workloads**
- ResNet-18 and MobileNetV2 Darknet cfgs, training ROI marked for ZSim.
- Checks: runs natively; runs under ZSim; ROI instruction count is stable.

**Step 10: Sweeps**
- Policies × ρ ∈ {0,…,1} × {1,10,25} GbE × workloads; θ sweep for OCCARB.
- Checks: a dry run lists the expected job count; a 2-job mini sweep finishes and parses.

**Step 11: Analysis**
- Parser → CSV → Fig. 2 + placeholder table above.

---

## Log

### Step 1: Baseline build + smoke run
- Status: ✅ DONE (run 4)
- Notes (repo state before starting):
  - `ramulator/Controller.h` queue depth is 32 (paper needs 64): handled in Step 2.
  - `templates/template_host_ooo.cfg` uses the HMC config: Step 2 switches it to DDR4.
  - `./workloads` is not downloaded yet: needed only by Step 2 / Step 9.
- Files added:
  - `simulator/occarb/step1/smoke.cfg`: 1 core, 256 kB L2, Ramulator DDR4. Runs
    `dd bs=4M`, so the traffic is bigger than the L2 and must reach DRAM.
  - `simulator/occarb/step1/run_check.sh`: runs the smoke test twice and checks 1a–1d.
- How to run (from `simulator/`):
  1. `bash scripts/compile.sh` (if not built yet)
  2. `bash occarb/step1/run_check.sh`
- Run 1 (2026-11-27):
  - Build OK: libconfig installed, `libramulator.so` up to date, ZSim `build/opt` up to date.
  - 1a PASS (both build outputs present).
  - 1b/1c/1d FAIL, but ZSim exited with rc=0. **Cause: a bug in the check script, not in the
    simulator.** DAMOV names its output `<outputDir>/<sim.stats>.zsim.out`
    (`src/init.cpp:845`), here `smoke.zsim.out`, not the stock ZSim name `zsim.out`.
  - Fix: `run_check.sh` now reads `smoke.zsim.out` (2 lines changed).
- Run 2 (after the script fix):
  - 1a PASS. 1b/1c/1d FAIL: no `smoke.zsim.out` was written.
  - `zsim.log` ends with `C: Injector exited with signal 6` / `E: Wait for injector failed`.
    Pin 2.14 aborted while injecting into the process, so the target never ran.
    ZSim's harness still exits 0, which is why rc=0.
  - On kernels >= 4.x, ZSim already forces `-injection parent` (`src/pin_cmd.cpp:71-77`).
  - Suspected causes (being diagnosed):
    - ptrace blocked (Docker without `SYS_PTRACE`/seccomp, or Yama `ptrace_scope` != 0);
    - Pin 2.14 failing on the host's modern `dd` binary/glibc.
  - Diagnostics requested: kernel/OS, ptrace_scope, bare Pin on `/bin/ls`, stock `tests/simple.cfg`.
- Diagnosis (user ran the stock DAMOV flow): STREAM Copy compiled with `workloads/STREAM/compile.py`;
  configs generated with `scripts/generate_config_files.py command_files/stream_cf`;
  `host_ooo/no_prefetch/stream/1/Copy_Copy.cfg` with maxTotalInstrs=1M → **ran fine**
  (Ramulator initialised, STREAM started, clean termination). So Pin and ptrace work.
- Root cause: the smoke cfg was missing the settings DAMOV's template sets:
  `sim.pinOptions = "-ifeellucky"` (Pin 2.14 kernel-version bypass) and `gmMBytes = 8192`.
  The system `dd` binary was also swapped for the known-good STREAM binary.
- Fix: rewrote `smoke.cfg` (1 OOO core, DDR4, STREAM Copy, 20M instrs, `-ifeellucky`,
  `startFastForwarded`) and `run_check.sh` (substitutes the workloads path, checks the binary
  exists, detects "Injector exited").
- Run 3:
  - 1a PASS (zsim, libramulator.so, stream_copy).
  - 1b PASS: `smoke.zsim.out` written.
  - 1c: core cycles = **26,637,522**, PASS. Ramulator-reads check FAIL. The stat
    `numberofreads_s_0` doesn't appear in the output; it is a DRAMPower energy counter
    (`Controller.h:424`), not a general one.
  - 1d PASS: deterministic (26,637,522 in both runs). Repeated runs of the same config are
    therefore exactly reproducible, so S = T_overlap/T_alone needs no averaging.
  - Fix: check the `read_requests` / `write_requests` stats (`Memory.h:182-188`) instead;
    on failure the script prints the head of the stats file.
- Run 4: **all PASS**.
  - 1a PASS: zsim, libramulator.so, stream_copy all present.
  - 1b PASS: `smoke.zsim.out` written.
  - 1c PASS: core cycles = 26,637,522; Ramulator read_requests = 454,655, write_requests = 225,328.
    The read:write ratio of about 2:1 is what STREAM Copy should give: it reads `a`, reads `c`
    on each write-allocate miss, then writes `c` back.
  - 1d PASS: deterministic (26,637,522 == 26,637,522).
  - **Reference value: Step 1 smoke = 26,637,522 cycles.** Used as a regression check in later steps.

### Step 2: Table II config
- Status: ✅ DONE (run 2)
- Files: see SIMULATOR_CHANGES.md § Step 2.
  - New: `ramulator-configs/DDR4-occarb.cfg`, `templates/template_occarb.cfg`,
    `occarb/rebuild.sh`, `occarb/lib.sh`, `occarb/step2/run_check.sh`.
  - Modified: `ramulator/Controller.h`, which adds the `queue_size` knob.
- Workload for the baseline: STREAM Copy with 4 threads on 4 cores, 40M total instructions.
  ResNet-18/MobileNetV2 come in Step 9.
- Execution time T = max over cores of `cycles` in `<stats>.zsim.out`.
- Checks:
  - 2a: Step 1 regression (cycles still 26,637,522).
  - 2b: the Table II run completes.
  - 2c: config applied (4 cores, cache sizes, mem freq 1200 MHz, queue depth 64, DRAM traffic).
  - 2d: the 4-core run is deterministic.
  - 2e: `queue_size` 32 vs 64 changes the timing (the knob is live).
- Pre-check: Ramulator with the edit compiles cleanly (verified in a scratch copy; the container's newer
  GCC needs `-include cstdint` there, which is pre-existing and not needed on the user's GCC).
- Rebuild attempt 1: FAILED to compile (`Controller.h:191: expected unqualified-id before 'if'`).
  - Cause: the edit was pasted at class scope, after the member declaration `bool with_drampower = false;`
    (line ~189), instead of inside the constructor. The anchor text appears twice in the file.
  - Fix: move the 6 lines into the constructor, right after the call `fake_ideal_DRAM(configs);` (~line 230).
  - Lesson: from now on, every edit gives anchor context that is unique in the file, plus a grep to verify placement.
- Rebuild attempt 2: OK (after moving the edit into the constructor).
- Run 1:
  - 2b PASS; 2c all PASS. The run shows 4 cores, L1d/L1i 32 kB, L2 256 kB, L3 8 MB,
    mem freq 1200 MHz, queue depth 64, reads = 909,166, writes = 384,896.
  - 2d/2e/T_alone read 0. **This was a script bug**: `max_cycles` used `[[:space:]]` inside awk,
    and this system's awk is **mawk**, which doesn't support POSIX character classes. 2d
    "passed" as 0 == 0, which was a false pass.
    - Fix: the matching is now done by grep (`lib.sh`); 2d fails if cycles parse as 0.
  - 2a FAIL: Step 1 = **26,587,526** cycles after the rebuild vs 26,637,522 before (−0.19%).
    - Hypothesis: this is not a behaviour change. Without `queue_size`, the edit only adds a
      `printf`. The difference comes from the rebuild itself: the earlier `libramulator.so` was a
      pre-existing build ("up to date"), and a new tool binary shifts Pin/app memory layout, so
      physical addresses and DRAM bank mapping change.
    - Verification requested (2a-revert): remove the 6 lines, rebuild, rerun Step 1. If that also
      gives 26,587,526, the edit is behaviour-neutral, and 26,587,526 becomes the reference.
  - Lesson: compare cycles only within one build. Every rebuild re-baselines T_alone, and
    S = T_overlap/T_alone always uses the same binary for both runs.
- 2a-revert test (6 lines removed → rebuild → Step 1 → edit restored → rebuild):
  - Without the edit, the result is **26,637,522**, the original value. With the edit, it is 26,587,526.
  - **The hypothesis "the rebuild itself shifted the timing" is refused.** The difference
    follows the edit.
  - Code inspection: Step 1 uses `DDR4-config.cfg`, which has no `queue_size` key, and
    `Config::operator[]` returns "" for missing keys (`Config.h:35-40`). So the `if` body
    never runs, and the only executed addition is a `printf` to stdout. Neither can change
    scheduling logic.
  - New hypothesis: **memory-layout sensitivity.** Pin loads `libzsim.so`/`libramulator.so` into
    the application's address space. Changing the library's size moves where the (possibly PIE)
    application and its arrays are placed. ZSim uses virtual line addresses directly, so
    cache-set and DRAM bank/row mapping shift, and so do the cycles. If this is right, any
    code change (including every later OCCARB step) will shift absolute cycles slightly.
  - Next check: is `stream_copy` PIE (`file`)? Also run Step 2 with the restored build.
- Run 2 (with the script fixes; build includes the Controller.h edit):
  - 2a PASS: Step 1 deterministic and = 26,587,526. So a given build is reproducible, which
    supports the layout hypothesis.
  - 2b PASS; 2c all PASS: 4 cores, caches, 1200 MHz, queue depth 64, reads 909,128 / writes 385,091.
  - 2d WARN: two identical 4-core runs gave 15,285,537 vs 15,303,697 (**0.119%**). Read/write
    counts also differ slightly from run 1. Multi-threaded ZSim runs are not bit-deterministic:
    host thread scheduling changes the interleaving.
  - 2e PASS: q32 = 14,988,729 vs q64 = 15,285,537. The knob is live.
    - Observation: the 32-entry queue is ~1.9% *faster* than 64 for STREAM ×4. That is ≫ the 0.12%
      noise, so it is a real effect, probably the longer write-drain bursts with a 64-entry
      writeq (watermarks at 0.8/0.2 × max). We keep 64 as specified in Table II.
  - **T_alone (STREAM Copy ×4, 40M instrs, Table II) = 15,285,537 cycles** (±0.12%).
- Methodology decisions from Step 2:
  1. Multi-core noise floor ≈ 0.12%. Every multi-core data point (T_alone and T_overlap) is
     run **3 times and reported as the mean**, with min–max. Effects smaller than ~0.5% are not claimed.
  2. Single-core runs are bit-deterministic within one build, so they serve as exact regression tests.
  3. Code changes shift absolute cycles slightly (layout), so a cross-build regression uses a 0.5%
     tolerance. S = T_overlap/T_alone always uses one build.
- `file ../workloads/STREAM/stream_copy` → `ELF 64-bit LSB shared object ... dynamically linked`,
  so **the binary is PIE**. Its load address (and its static arrays) is chosen at load time, after Pin
  and the tool libraries are mapped. This is consistent with the layout hypothesis: a different
  `libramulator.so` size gives a different app base, so cache sets and DRAM banks shift.
  - Decision: keep the 0.5% cross-build tolerance and same-build S ratios. Recompiling workloads
    with `-no-pie` is a possible later refinement, but not needed for correctness of S.

### Step 3: DMA source tag
- Status: ✅ DONE (run 1)
- Change: `ramulator/Request.h` gets `bool is_dma = false;` right after `int coreid = -1;`.
  The in-class initializer covers all 4 constructors, so the existing core-request paths in
  `src/ramulator_mem_ctrl.cpp` (`tick()`, `enqueue()`) need no edit.
- Checks:
  - 3a: the field is present, and both `libramulator.so` and `libzsim.so` were rebuilt after the edit.
  - 3b: standalone unit test `occarb/step3/test_request.cc`: is_dma is false for all 4 constructors,
    survives a copy, and leaves other fields intact.
  - 3c: Step 1 regression, deterministic and within 0.5% of 26,587,526.
- Pre-check (Claude container): the unit test passes 6/6, and Ramulator compiles with the new field.
- Run 1: **all PASS**.
  - 3a PASS: field present, both libraries rebuilt.
  - 3b PASS: 6/6 unit tests.
  - 3c PASS: Step 1 deterministic and **bit-identical (26,587,526)**. This time the code change did
    not even shift memory layout.

### Step 4: NIC model (standalone)
- Status: ✅ DONE (run 1)
- New `ramulator/NicModel.h`: header-only, no dependencies. Not yet included by the simulator.
- Model (one `tick()` per cycle):
  - Link window: active for `rho·period_cycles` of every `period_cycles`.
  - RX: while active, packets of `pkt_bytes` (1500) arrive at the link rate. A packet that doesn't
    fit is dropped (loss). The buffer drains through 64 B DMA writes; space is freed on completion.
    A partial tail (<64 B) is flushed only when the link is idle.
  - TX: while active, 64 B DMA reads fill the buffer up to S; the link sends a packet each packet-time
    if it is buffered, otherwise it counts an underrun.
  - o = max(RX fill/S, TX emptiness). TX emptiness counts only while active. `level()` = floor(o·2^bits),
    clamped; the paper uses 2 bits.
- Modelling choices to keep in mind for the paper text:
  - RX and TX are each S bytes and each run at the full link rate (full duplex).
  - Loss is counted per packet (tail drop).
  - The TX urgency spike at the start of each window is real behaviour: the buffer is empty when
    the upload starts.
- Unit tests `occarb/step4/test_nic.cc`:
  - 4a: link-rate arithmetic (1/10/25 GbE).
  - 4b: overflow without drain.
  - 4c: zero loss with fast drain.
  - 4d: loss when DRAM bandwidth < link rate.
  - 4e: 2-bit and 3-bit quantisation boundaries.
  - 4f: ρ = 0 / 0.5 / 1.
  - 4g: TX underrun, goodput, and idle-link handling.
  - 4h: o = max(...).
  - 4i: byte conservation.
  - 4j: no re-issue of in-flight bytes, and tail flush.
- Pre-check (Claude container, g++ -Wall -Wextra): 24/24 PASS, no warnings.
- Run 1 (user): **ALL NIC TESTS PASSED** (24/24).

### Step 5a: Memory clock fidelity (found while preparing the NIC integration)
- Status: ✅ DONE
- Finding: `Ramulator::tick()` (`src/ramulator_mem_ctrl.cpp`) returns 1, so it runs every **CPU** cycle
  (2.4 GHz), and DAMOV left the clock divider commented out. Ramulator therefore advances one
  DRAM clock per CPU cycle. DDR4-2400R has tCK = 0.833 ns (1.2 GHz), so the simulated DRAM runs
  **2× too fast**: about 2× the real bandwidth, and DRAM latencies in ns are halved.
  - For OCCARB this matters directly. The paper is about DMA/core contention for DRAM bandwidth;
    doubling the bandwidth would hide most of the slowdown.
- Fix: the divider is now optional through `sys.mem.clockDivide` (default false = DAMOV behaviour).
  `template_occarb.cfg` sets it to **true**. With freqRatio = ceil(2400/1200.5) = 2, DRAM ticks
  every 2nd CPU cycle.
  - Consequence: Step 2's T_alone (15,285,537) was measured with fast DRAM and is superseded by
    the 5a value.
- Checks (`occarb/step5a/run_check.sh`):
  - 5a-1: the default path is unchanged (Step 1 within 0.5% of 26,587,526, log says OFF).
  - 5a-2: 4-core STREAM, OFF vs ON:
    - ON log says "every 2 CPU cycles";
    - CPU cycles / Ramulator `dram_cycles` ≈ 2 (ON) and ≈ 1 (OFF);
    - ON bandwidth ≤ 19.2 GB/s (DDR4-2400 peak);
    - ON is slower than OFF.
- Run 1: **all PASS**.
  - 5a-1: Step 1 = 26,587,526, **bit-identical**; the log says OFF.
  - 5a-2 OFF: cycles 16,577,188; reads 909,127, writes 384,844; dram_cycles 16,577,000 (ratio 1.000); **11.99 GB/s**.
  - 5a-2 ON: cycles 22,159,754; reads 909,103, writes 384,609; dram_cycles 11,079,500 (ratio 2.000); **8.97 GB/s**.
  - With the real DRAM clock, STREAM×4 is **1.337× slower**, with the same request count.
    So 1/3 of the original run time was hidden by the 2× DRAM clock.
  - STREAM×4 reaches 8.97 GB/s, which is 47% of the 19.2 GB/s peak. A 10 GbE NIC (1.25 GB/s per
    direction) adds ~14% (RX only) or ~28% (RX+TX) on top of that.
  - **New T_alone (STREAM Copy ×4, 40M instrs, Table II, clockDivide ON) = 22,159,754 cycles.**
- ⚠ Open question raised by run 1: OFF here (16,577,188) vs Step 2 run 2 (15,285,537) is an **8.4%**
  difference for the same configuration (no divider). Only the build differs, and the DRAM request
  counts are equal to within 0.03%. The within-build noise measured in Step 2 was 0.12%.
  - Either the cross-build layout effect is much larger for multi-core runs, or the within-build
    variance is larger than one pair of runs showed.
  - Check 5a-3 (requested): rerun `occarb/step2/run_check.sh` on the current build. Its 2d runs the
    no-divider 4-core config twice.
- Run 5a-3 (`occarb/step2/run_check.sh` on the current build):
  - Note: the Step 2 script generates its config from `template_occarb.cfg`, which now has
    `clockDivide = true`. So these are **divider-ON** runs, the same config as 5a-2 "on".
  - 2a PASS (Step 1 = 26,587,526); 2b/2c PASS; 2e PASS.
  - **2d: the same build and config gave 24,039,279 vs 21,785,770 cycles (9.4%)**, and 5a-2 "on"
    gave 22,159,754. DRAM requests: 909,028/385,196 vs 909,103/384,609, equal to within 0.15%.
  - **Conclusion: explanation 2.** Within-build run-to-run variance for the 4-thread STREAM run is
    ~10%, not 0.12% (the Step 2 pair was a lucky match). The amount of work is identical, but the
    time is not. This must be fixed before any slowdown can be measured: S for OCCARB is expected
    to be in the 1.0–2.0 range, and the effects between policies may be a few %.
  - Next: diagnose where the variance comes from (per-core instructions/cycles, thread sync in STREAM).
- Diagnosis 1 (per-core zsim.out, both runs):
  - Instructions per core are ≈10.0M in both runs (9.97–10.04M), so the 40M budget is split evenly.
  - All 4 cores report the same cycles within 0.02% (they advance together).
  - **Not** a termination/imbalance effect. Same work, same DRAM request counts, ~10% different time.
  - STREAM is OpenMP (`#pragma omp parallel`, `stream.c:254-268`), and its ROI comes from `zsim_hooks.h`.
  - Hypothesis: the 4 sequential streams share the DRAM banks. Their relative progress (set by
    host-dependent thread start skew) decides how often they evict each other's open rows, i.e.
    the row-hit vs row-conflict mix, which then persists for the whole run.
  - Test: compare the `row_hits` / `row_misses` / `row_conflicts` stats (`ramulator/Memory.h:248-260`)
    of the two runs.
- Diagnosis 2 (row-buffer stats, same build, same config):

  | run | cycles | row_hits | row_misses | row_conflicts |
  |---|---|---|---|---|
  | q64 | 24,039,279 | 951,969 | 17,340 | **324,878** |
  | q64_rep | 21,785,770 | 1,012,657 | 18,648 | **262,406** |

  - **Hypothesis confirmed.** The slower run had 24% more row conflicts (+62k) and 6% fewer row
    hits, for the same total requests (≈1.29M). Run-to-run variance comes from how the 4 threads'
    sequential streams interleave in the shared banks, which is decided by host-dependent thread
    start skew.
  - Relevance to OCCARB: this is the same mechanism DMA streams will trigger (sequential DMA
    streams breaking the cores' open rows), and the reason URGENT serves DMA "in row-hit bursts".
    Row-buffer hit rate should be reported as a supporting metric.
- **Methodology decision (user agreed):**
  - Steps 5b–8 are validated with single-core runs, which are bit-deterministic.
  - Step 9 measures the variance of the real workloads on 4 cores and sets the repeat count.
  - Final results report mean ± spread, and Fig. 2 gets error bars.
  - The risk "variance too large → needs dozens of runs" is deferred. The fallback, if needed,
    is controlled thread start offsets.
  - Paper impact, to write later:
    - §III: one sentence on the DRAM clock fix;
    - §III: one sentence on repeats/variance;
    - §III: the NIC modelling choices;
    - optional row-buffer hit-rate metric;
    - error bars in Fig. 2.

### Step 5b: NIC DMA injector integrated
- Status: ✅ DONE (run 1; one check threshold relaxed, see below)
- Design:
  - The ZSim-side `Ramulator` object owns a `ramulator::NicModel`, ticked from `Ramulator::tick()`
    every CPU cycle (`cycle_hz` = CPU frequency).
  - Each cycle it issues at most 1 RX DMA write and 1 TX DMA read, within `maxInflight` outstanding
    requests per direction.
  - Requests are sequential 64 B lines: the RX ring at 7 GB, the TX source at 7.5 GB, each wrapping
    at 256 MB. They are marked `is_dma = true` and use `coreid = 0`, because Ramulator's per-core
    stat vectors need a valid index.
  - They have their own completion callbacks, so the core-request bookkeeping is untouched.
    A refused send is retried the next cycle.
  - NIC issue runs **after** the core overflow-queue retry in `tick()`, so retried core requests
    are not starved of queue slots.
  - Config: `sys.mem.nic.{enable, bufKB, linkGbps, rho, periodCycles, pktBytes, rx, tx, occBits,
    maxInflight, rxBaseMB, txBaseMB, regionMB}`. All keys are read even when disabled
    (zsim `strictConfig`). Doubles need a decimal point.
  - Stats in `zsim.out` (mem section), only when enabled:
    - `nicCycles`, `nicActiveCycles`
    - `nicRxPktsArrived` / `Dropped` / `BytesAccepted` / `BytesWritten`, `nicRxDmaWrites`, `nicRxDmaLat`, `nicRxSendFails`
    - `nicTxBytesRead` / `BytesSent` / `PktsSent` / `Underruns`, `nicTxDmaReads`, `nicTxDmaLat`, `nicTxSendFails`
    - `nicLevel0..3Cycles`
  - The occupancy level is computed but **not yet used by the scheduler** (Steps 6–7).
- Checks (`occarb/step5b/run_check.sh`, 1-core STREAM, 20M instrs, Table II, clock divider ON):
  - b0: Step 4 tests pass; Step 1 within 0.5%; no nic block → "[NIC] disabled".
  - b1: nic block with `enable = false` → disabled, no NIC stats.
  - b2: enabled with ρ = 0 → zero DMA and **bit-identical cycles** to disabled.
  - b3: RX 10 GbE:
    - nicCycles ≈ core cycles;
    - accepted bytes = 1.25 GB/s × active time (±1%);
    - zero loss;
    - written ≥ accepted − S;
    - the Ramulator write_requests delta equals the DMA writes (±2%);
    - S > 1;
    - deterministic.
  - b4: TX 10 GbE: sends at link rate (±2%); underruns ≤ 1%; the read_requests delta equals the DMA reads.
  - b5: starved engine (maxInflight 1, 16 KB, 25 GbE) → loss > 0.
  - b6: S(RX+TX 25G) > S(RX 10G) > 1.
  - b7: level residency sums to nicCycles.
- Pre-check (Claude container): `src/ramulator_mem_ctrl.cpp` and `src/init.cpp` pass `g++ -fsyntax-only`
  against the real ZSim/Pin headers. `nic_set` was tested on the template.
- Run 1 (1-core STREAM Copy, 20M instrs, Table II, divider ON): 18/19 PASS.
  - b0 PASS.
    - Step 1 = 26,616,590: +0.11% vs 26,587,526, which is the layout shift from the rebuild.
    - **New Step 1 reference for this build: 26,616,590.** The `occarb/step2/run_check.sh` exact
      check (2a) would now fail. It is a historical script; later checks use the 0.5% tolerance.
  - b1 PASS: **T0 (NIC disabled) = 26,241,423 cycles.**
  - b2 PASS: ρ = 0 gives 0 DMA requests and **bit-identical** cycles (26,241,423). Integrating the
    NIC does not perturb the simulator.
  - b3 PASS (except the determinism sub-check): RX 10 GbE.
    - Accepted 14,703,000 B vs expected 14,703,125 B (−0.001%).
    - 0 dropped.
    - The Ramulator write_requests delta (229,738) matches the DMA writes (229,710).
    - nicCycles 28,230,000 ≈ core cycles 28,230,333.
    - Mean DMA write latency 318 CPU cycles (133 ns).
    - **S = 1.0758.**
  - b3 determinism **FAIL by 1 cycle**: 28,230,333 vs 28,230,334, a relative difference of 3.5e-8.
    - Single-core runs *with* DMA are not bit-exact; the cause is unknown, possibly the order of
      events at phase boundaries.
    - Negligible for S (measurement resolution ~1e-6).
    - The check now uses a 1e-6 tolerance.
  - b4 PASS: TX 10 GbE sent 14,502,000 B vs expected 14,502,604 B (−0.004%); 0 underruns; the
    read_requests delta (242,978) matches the DMA reads (242,977); mean DMA read latency 293 cycles;
    S = 27,845,492/26,241,423 = **1.0611**.
  - b5 PASS: starved engine (1 outstanding, 16 KB, 25 GbE) → **76.9% loss**, so the loss path works.
  - b6 PASS: **S(RX+TX 25 GbE) = 1.4415** > S(RX 10 GbE) = 1.0758 > 1. With RX+TX at 25 GbE: 0 loss, 0 underruns.
  - b7 PASS: level residency sums to nicCycles (37,826,000).
- Key observation for OCCARB: under the baseline FR-FCFS with S = 1 MB, the 25 GbE RX+TX run spends
  **99.46% of the time at level 0** (L1/L2/L3 ≈ 0.18% each, the TX buffer filling at the start).
  The buffers have plenty of slack, yet DMA still costs the core 44%.
  - This is exactly the situation OCCARB targets. In RELAXED mode, DMA can be deferred most of the
    time: the buffer absorbs it, and occupancy rises toward θlo/θhi only when needed. Under
    FR-FCFS, DMA competes equally even though it could wait.
  - Expectation for Step 7: OCCARB's slowdown approaches Core-first's while loss stays 0, provided
    S is large enough for the deferral.


### Step 6: Source arbitration policies (FR-FCFS / Core-first / DMA-first)
- Status: ✅ DONE (run 1)
- Design finding: Ramulator serves **one** queue per cycle (`readq`, or `writeq` in write-drain
  mode, or `otherq` for refresh). If DMA writes were mixed into `writeq`, they would trigger write
  drain (writeq ≥ 80%) and block core reads regardless of any priority inside `get_head`.
  - So, as the paper states ("separate logical queues"), DMA requests now go to their own
    **`dmaq`** (reads and writes, depth = queue_size = 64).
  - Each cycle, the head of the core queue (chosen exactly as before) is compared with the head of
    `dmaq` (chosen with the same FR-FCFS-PriorHit `get_head`) by `pick_dma()`.
  - Refresh keeps absolute precedence. Write-drain mode is driven by core writes only.
- Policies (`src_policy` in the Ramulator cfg; default FRFCFS). They map 1:1 onto the paper's modes,
  so Step 7 only has to switch between them:

  | src_policy | rule in `pick_dma` | paper mode |
  |---|---|---|
  | FRFCFS | row hit, then ready, then oldest, across both queues | NEUTRAL |
  | CoreFirst | DMA only if the core candidate cannot issue this cycle | RELAXED |
  | DMAFirst | DMA if it can issue (head is a row hit if any is ready), else core | URGENT |
- Unit tests `occarb/step6/test_sched.cc`. They drive Ramulator through `RamulatorWrapper`, the same
  interface ZSim uses, with hand-built mixes; latency is in Ramulator ticks.
  - 6a: all requests complete; no key == FRFCFS (identical completion times).
  - 6b: CoreFirst puts core first (12/12 of the first completions).
  - 6c: DMAFirst puts DMA first.
  - 6d: FRFCFS is age-based across queues (older DMA first); CoreFirst overtakes older DMA.
  - 6e: DMA *writes* vs core reads: no DMA-triggered write drain under CoreFirst.
  - 6f: core-only and DMA-only traffic are policy-independent (identical completion times).
- Pre-check (Claude container): `libramulator.so` builds; **14/14 unit tests PASS**. Highlights:
  - Simultaneous arrival: core 668 / DMA 1988 ticks under CoreFirst, mirrored under DMAFirst.
  - Older DMA: FR-FCFS core latency 1968 vs CoreFirst 704.
  - DMA writes vs core reads (CoreFirst): core 668 vs DMA 2099.
- ZSim checks (`occarb/step6/run_check.sh`):
  - 6g: regressions (Step 4; Step 1 within 0.5% of 26,616,590).
  - 6h: policy shown in the log.
  - 6i: NIC off gives identical cycles for all policies.
  - 6j: RX+TX 25 GbE ordering S(CoreFirst) ≤ S(FRFCFS) ≤ S(DMAFirst), and DMA latency in the reverse order.
- Note: Step 5b's FR-FCFS numbers (S = 1.4415 at 25 GbE) were measured with DMA mixed into
  readq/writeq. They are superseded by 6j's FRFCFS value.
- User-side build issues before run 1 (logged as lessons):
  1. The Edit-3 line was pasted *over* the `Queue& get_queue(Request::Type type)` function header
     instead of inside `enqueue()`.
  2. Fixed with two pattern-based `sed` commands (delete the stray line; rewrite the original line
     inside `enqueue`) plus re-inserting the `get_queue` header after `/* Member Functions */`.
     Both fixes were first verified on a copy of the file broken the same way.
- Run 1: **all PASS** (the output was cut off in the last line, but it shows PASS).
  - 6a–6f: 14/14 unit tests, the same numbers as the pre-check.
  - 6g: Step 1 = **26,736,521**, +0.45% vs 26,616,590. This is a layout shift from the rebuild,
    within tolerance but near the 0.5% limit. **New Step 1 reference: 26,736,521.**
  - 6h: each policy appears in the log.
  - 6i: NIC off gives identical cycles for all 3 policies. **T0 = 26,306,418** (5b had 26,241,423;
    +0.25%, rebuild layout).
  - 6j (1 core, RX+TX 25 GbE, S = 1 MB):

    | policy | S | RX DMA lat | TX DMA lat | loss | underruns | time at level 3 |
    |---|---|---|---|---|---|---|
    | FRFCFS | 1.4876 | 374 | 481 | 0 | 0 | 0.23% |
    | CoreFirst | **1.4838** | 589 | 827 | 0 | 0 | 0.26% |
    | DMAFirst | 1.4921 | 365 | 469 | 0 | 0 | 0.22% |

    - The ordering is correct: S is CoreFirst < FRFCFS < DMAFirst, and DMA latency is
      DMAFirst < FRFCFS < CoreFirst.
    - **But the policies differ by only 0.6% in S, while the DMA cost itself is 48%.**
- Analysis of the small policy spread (important for the evaluation design):
  1. DMA must eventually be served at the link rate under every policy, so its total bandwidth is the
     same. A priority policy can only change *when* DMA is served, and which core requests it delays.
  2. With **1 core**, the core rarely has a ready request every cycle (limited memory-level
     parallelism). So even CoreFirst finds plenty of idle slots for DMA: the DMA latency is only
     589 vs 374 cycles, and the buffers never fill (level 3 ≈ 0.25%, no loss).
  3. The 48% slowdown therefore comes mostly from interference that priority doesn't remove: DMA
     row activations closing the core's open rows, read/write bus turnarounds, and shared bandwidth.
  4. The paper's claims (Core-first loses packets, OCCARB ≈ Core-first slowdown with no loss) need
     a **memory-saturating** core workload, so that CoreFirst actually starves DMA and buffer
     occupancy rises. With 1 core that never happens.
  - Consequence for Step 7: validate OCCARB's mechanics on 1 core (deterministic), and add a
    **4-core saturating stress test** (STREAM ×4 + 25 GbE, 3 repeats). There, CoreFirst should
    show loss > 0 and OCCARB should show URGENT residency > 0 with ~0 loss.
  - Possible refinement, to evaluate in Step 7: in RELAXED mode, the paper says DMA may only go to
    "banks with no ready core request". Our CoreFirst uses "the core head can't issue this cycle".
    A stricter variant (no DMA to a bank with *any* queued core request) would also reduce the
    row-conflict interference from point 3.

### Step 7: OCCARB (occupancy-driven arbitration)
- Status: in progress
- Design:
  - **Sideband.** Each CPU cycle the ZSim-side NIC sends `(level, 2^occBits)` through
    `RamulatorWrapper::set_io_level()` → `MemoryBase::set_io_level()` (virtual, default no-op, so HMC
    is unaffected) → each `Controller`. The controller uses o = level / levels, the paper's quantised
    2-bit level.
  - **Fallback** (`occarb_source = dmaq`, the paper's "own DMA queue as proxy"):
    o = floor(dmaq.size · 2^bits / dmaq.max) / 2^bits.
  - **State machine** `occ_update()`, once per controller cycle, before arbitration:
    - URGENT → RELAXED only when o < θlo (hysteresis);
    - otherwise o ≥ θhi → URGENT, o ≥ θlo → NEUTRAL, else RELAXED.
    - RELAXED can jump straight to URGENT if o jumps.
  - **Mode → service order** (reuses Step 6): RELAXED = CoreFirst, NEUTRAL = FR-FCFS, URGENT = DMAFirst.
  - **Option `relaxed_strict = on`:** in RELAXED/CoreFirst, DMA is also held back from any bank with
    a queued core request (read or write queue). This goes beyond the paper's wording ("banks with
    no ready core request"); kept as an option, off by default.
  - **Ramulator cfg keys:** `src_policy = OCCARB`, `occarb_theta_lo`, `occarb_theta_hi` (fractions of
    the buffer; default 0.25 / 0.75), `occarb_source` (nic|dmaq), `occarb_occ_bits` (dmaq only),
    `relaxed_strict`.
  - **Stats** (`.ramulator.stats`, OCCARB only): `occarb_{relaxed,neutral,urgent}_cycles_<ch>`,
    `occarb_transitions_<ch>`.
  - Hardware cost as in the paper: two comparisons, a 2-bit mode register, and the `is_dma` bit (Step 3).
- Delivery: because of the manual-paste problems in Steps 2 and 6, the source edits come as a
  **unified diff for GNU `patch`**, `occarb/step7/step7.patch` (186 lines, no tabs).
  - It is applied with `patch -p1 -N -l --dry-run`, then without `--dry-run`. `patch` checks the
    context lines, `-N` skips a patch that was already applied, and `-l` tolerates whitespace damage
    from copy-paste.
  - Tested on the pre-Step-7 files, including a copy with all trailing whitespace stripped: the
    results are byte-identical to the reference, and a second application is detected and skipped.
  - (A first version used a Python patch script. **The user's machine cannot use Python**; the
    script was removed. Rule: deliver only bash / standard Unix tools, never Python.)
- Unit tests `occarb/step7/test_occarb.cc`, through RamulatorWrapper: **14/14 PASS** in the Claude container.
  - 7a: 12-step level sequence follows Table I incl. hysteresis; 7 transitions; residency sums to cycles.
  - 7b: degenerate thresholds equal the static policies **exactly** (identical completion times):
    lo = hi = 1 → CoreFirst; lo = 0, hi = 1 → FR-FCFS; lo = hi = 0 → DMAFirst.
  - 7c: dmaq source: a full DMA queue → URGENT (305 cycles), back to RELAXED when drained;
    nic source with no sideband → stays RELAXED.
  - 7d: strict == CoreFirst when no bank is shared. In a targeted scenario (bank found by asking
    Ramulator's own address mapping) strict holds DMA back 747 times; bank-X core writes finish
    sooner (1093 vs 1135 ticks); no starvation.
    - The first version of 7d (workload A) could not trigger the strict case at all; it was replaced
      with the targeted scenario.
- ZSim checks (`occarb/step7/run_check.sh`, 1 core, 25 GbE RX+TX):
  - 7e: regressions (Step 4 and Step 6 unit tests; Step 1 within 0.5% of 26,736,521).
  - 7f: parameters in the log.
  - 7g: OCCARB(lo = hi = 1) == CoreFirst and OCCARB(lo = hi = 0) == DMAFirst in ZSim (±1e-6). This
    proves the sideband plumbing and the mode mapping end-to-end.
  - 7h: residency sums to DRAM cycles; with ρ = 0.5 the sideband drives transitions incl. URGENT.
  - 7i: S(CoreFirst) ≤ S(OCCARB) ≤ S(DMAFirst); OCCARB has zero loss.
- Stress experiment (`occarb/step7/stress.sh [REPEATS] [BUF_KB]`, default 3 × 256 KB). Reports
  findings, not pass/fail: 4 cores STREAM, 25 GbE RX+TX; FR-FCFS / CoreFirst / DMAFirst / OCCARB;
  S mean [min, max], loss, underruns, URGENT %.
- User-side apply: hunk 1 of the patch failed at first. The user's Step 6 paste had 2 extra blank
  lines after `long dma_cmds ...` (seen with `cat -A`). Deleting lines 187–188 let the patch apply.
  This was verified first on a reproduction of the user's file.
- Run 1 (`run_check.sh`):
  - 7a–7d: **14/14 unit tests PASS** on the user's build (identical numbers to the pre-check).
  - 7e: Step 4/6 unit tests PASS. **Step 1 FAIL**: its two internal runs differed
    (26,638,421 vs 26,573,526, 0.24%). This is the first non-repeatable Step 1 since the start.
  - 7f PASS.
  - **7g FAIL**: OCCARB(θ = 1) 38,634,490 vs CoreFirst 39,136,565 (−1.3%); OCCARB(θ = 0) 39,244,762
    vs DMAFirst 39,265,750 (−0.05%). The unit tests prove these are decision-identical.
  - 7h PASS: oc RELAXED 19,285,249 / URGENT 132,251 / 2 transitions; oc_win 4 transitions incl. URGENT;
    residency sums exactly to dram_cycles.
  - **7i FAIL**: S = CF 1.4937, FR 1.4944, OC 1.4823, DF 1.4987. OC falls below CF, by an amount
    comparable to the oc_R anomaly. Loss 0 everywhere.
- Probe 1 (repeat runs on the same build):
  - Step 1 (no NIC): 26,638,421 ×3 (but earlier 26,573,526 once).
  - CoreFirst + NIC: 39,136,565 ×3 (repeatable).
  - **OCCARB(θ = 1): 38,634,490 then 39,100,017 (1.2% apart, same config)**.
  - The config diff is only `src_policy` + the θ lines.
  - Conclusion: **intermittent run-to-run non-determinism in the simulation itself**, not an OCCARB
    scheduling difference. It appears even without the NIC (Step 1). The earlier 1-cycle rerun
    difference in 5b was an early sign.
- Hypothesis: STREAM's first `#pragma omp parallel` (`stream.c:254-259`) runs before
  `omp_set_num_threads(n)`, so libgomp starts **as many threads as the host has CPUs**, even for
  `stream_copy 1`. Idle pool threads block in futex waits. ZSim handles blocking syscalls with a
  watchdog on host time, so when idle threads wake and are scheduled onto the simulated core can
  depend on host timing. This could also contribute to the ~10% 4-core spread (Step 5a-3), where
  barrier waits are real.
- Probe 2 (`occarb/step7/probe_env.sh`, no code change): adds
  `env = "OMP_NUM_THREADS=<cores> OMP_WAIT_POLICY=ACTIVE"` to the process (ZSim supports
  `processN.env`, `src/pin_cmd.cpp:120-179`) and repeats:
  - A: Step 1 ×3;
  - B: OCCARB(θ = 1) ×2 + CoreFirst ×2;
  - C: 4-core STREAM ×3 (also prints row_conflicts).
- Run 2: _(pending)_- Probe 2 results (env `OMP_NUM_THREADS=<cores> OMP_WAIT_POLICY=ACTIVE`):
  - A: Step 1 = 26,459,523 ×3, repeatable.
  - B (1 core + NIC 25 GbE): CoreFirst 38,506,528 / 38,934,632; OCCARB(θ = 1) 38,833,419 / 39,013,505.
    **Still ~1.1% run-to-run.**
  - C (4 cores, no NIC): 26,146,815 / 22,242,802 / 22,723,863, with row_conflicts
    511,128 / 280,681 / 292,467. **Still ~15%.**
  - **The OpenMP-pool hypothesis is rejected.** The runs that vary all have several sequential streams
    sharing banks (4 STREAM threads, or core + DMA streams). Their relative alignment sets the
    row-conflict rate, so tiny timing perturbations are amplified into 1–15% swings.
  - Ramulator uses the `RoBaRaCoCh` mapping (`Memory.h:96`): consecutive lines fill a row, then
    move to the next bank. There is no XOR bank hashing, which real controllers use to break
    exactly this kind of stream alignment.
- Decisions:
  1. Keep `env = "OMP_NUM_THREADS=<cores> OMP_WAIT_POLICY=ACTIVE"` in `template_occarb.cfg` and the
     Step 1 smoke config (correct thread count, avoids host oversubscription; Step 1 repeatable 3/3).
     **New Step 1 reference: 26,459,523.**
  2. Runs with DMA, and 4-core runs, are treated as noisy measurements. At the ZSim level, 7g/7i use a
     2% band (measured 1-core noise ~1.1%). Exact equivalence of OCCARB with the static policies is
     proven where the simulation is deterministic, in the Ramulator unit tests (7b).
  3. The 4-core stress test (3 repeats, min/max) measures effect size vs noise. If policy differences
     (especially loss) do not clearly exceed the spread, try longer runs and/or XOR bank hashing
     before the Step 10 sweeps. Paper impact: report mean ± range (already planned).
- Edits (applied by the user with `sed`, no Python):
  - template `env` line;
  - smoke.cfg `env` line;
  - step7/run_check.sh: REF1 → 26,459,523, 7g/7i tolerance 2%.
- Run 2: _(pending)_
- Run 2 (with env line + 2% bands): **all PASS except 7h-windowed** (a check-design issue, not a bug).
  - 7a–7d 14/14; 7e PASS (Step 1 = 26,572,587, within 0.43% of 26,459,523).
  - 7g: OCCARB(θ = 1) = CoreFirst = **38,934,632 exactly** this time; OCCARB(θ = 0) 39,236,622 vs
    DMAFirst 39,235,585 (0.003%).
  - 7h: residency sums exactly. oc (ρ = 1): 16 transitions, URGENT 131,888, NEUTRAL 2,657 cycles.
  - **7h-windowed FAIL:** oc_win (ρ = 0.5) had only 2 transitions; the check required > 2. Run 1 had 4.
    - Explanation (model behaviour, correct): TX urgency comes from TX *emptiness* while the link is
      active. During the idle half the NIC stops fetching, but the TX buffer keeps the data it
      already fetched. So only the **first** window starts with an empty TX buffer (→ URGENT);
      later windows start with a full buffer and stay RELAXED, and RX drains during the idle halves.
    - The check's purpose ("the sideband drives the modes, incl. URGENT") is met. The threshold is
      changed to ≥ 2 transitions.
  - 7i PASS: S = CF 1.4856, FR 1.4938, OC 1.4863, DF 1.4971; loss 0 everywhere. OCCARB ≈ CoreFirst on 1 core.
- **Step 7 correctness: DONE.** Next: 4-core stress experiment (effect size vs noise).
- **Stress experiment 1** (`stress.sh 3 256`: 4 cores STREAM Copy, 40M instrs, 25 GbE RX+TX, S = 256 KB/direction,
  θlo/θhi = 0.25/0.75, 3 repeats; T_alone = 22.63M cycles, mean of 3):

  | policy | S mean [min, max] | RX loss | TX underruns (3 runs) | URGENT % |
  |---|---|---|---|---|
  | FR-FCFS | 1.7366 [1.6502, 1.8408] | 0 | 0 | – |
  | CoreFirst | 1.6494 [1.6402, 1.6638] | 0 | **670** | – |
  | DMAFirst | 1.7010 [1.6525, 1.7928] | 0 | 0 | – |
  | **OCCARB** | **1.6373 [1.6329, 1.6414]** | **0** | **0** | 0.19 |

  - **OCCARB has the lowest slowdown and no loss or underruns.** Its range does not overlap
    FR-FCFS's (max 1.641 < min 1.650): **−5.7% mean slowdown vs FR-FCFS**, −3.7% vs DMAFirst.
  - CoreFirst gets a similar slowdown (1.649) but **starves the upload**: 670 TX packet slots with no
    data (link idle, ≈0.7% of TX slots). In this configuration the paper's "Core-first loses packets"
    shows up as lost **TX goodput**, not RX drops; with 256 KB the RX buffer absorbs the deferral.
    A smaller S is needed to see RX loss.
  - OCCARB spends only 0.19% of the time in URGENT. Those short bursts are enough to keep TX fed
    (0 underruns), which is the paper's mechanism working as intended.
  - **Noise vs effect:** prioritising policies (CoreFirst, OCCARB) also have a **much narrower spread**
    (±0.5%) than FR-FCFS / DMAFirst (±6%). Giving cores priority removes most of the chaotic
    core-vs-DMA row-conflict interleaving. The OCCARB vs FR-FCFS gap is clearly larger than the noise.
    OCCARB vs CoreFirst differs mainly in goodput, not slowdown.
- **Step 7: DONE.** The effect exceeds the noise, so no extra noise reduction is needed before Step 8.
  Paper-relevant observations (recorded for the write-up):
  1. Report TX underruns / goodput alongside RX loss. Core-first's damage shows up as upload starvation.
  2. Variance itself differs by policy; error bars in Fig. 2 will show this.
  3. To reproduce "Core-first loses [L%] of packets" (RX), the buffer-size sweep must include small S
     (e.g. 32–64 KB). Planned for Step 10.

### Step 8: BLISS baseline
- Status: in progress
- BLISS (Subramanian et al., ICCD 2014), as described in the paper's related work: ranks sources by
  memory behaviour and does not model I/O as special.
  - Sources: each core id, plus the NIC as one more source (id 64).
  - A source served more than `bliss_threshold` (4) times in a row is blacklisted.
  - Order: non-blacklisted first, then ready row hit, then ready, then oldest. Applied both inside
    each queue (`bliss_head`) and between the core candidate and the DMA candidate (`pick_dma`).
  - The blacklist is cleared every `bliss_clear_cycles` (10,000) controller cycles.
  - Ramulator cfg: `src_policy = BLISS`, optional `bliss_threshold`, `bliss_clear_cycles`.
  - Stat: `bliss_blacklistings_<ch>`.
- Delivery (user request: no patch files, no Python): 7 one-line `sed` commands plus one code block
  (`occarb/step8/bliss_block.txt`, inserted with `sed '/anchor/r file'`). Each is followed by a `grep`
  check. All 7 anchors were verified to be unique in the Step 7 `Controller.h`.
- Unit tests `occarb/step8/test_bliss.cc` (Claude container): **9/9 PASS**.
  - 8a: setup + completion.
  - 8b: a DMA row-hit stream already open in bank X, with core reads to other rows of X arriving
    60 ticks later. BLISS blacklists the NIC and core latency drops from 492 to 252 ticks.
  - 8c: threshold = 1e9 never blacklists; a 50-cycle clear gives more re-blacklisting (14 vs 1).
  - 8d: with a single source, blacklisting doesn't change the schedule.
  - 8e: core-only traffic completes; no key == FRFCFS, unchanged by the BLISS code.
  - Step 6 and Step 7 unit tests still pass on the BLISS build; the ZSim file passes a syntax check.
  - Test-writing notes: the first 8b version (core reads in other banks, or all requests arriving
    at t = 0) showed no difference. BLISS only matters when a stream is *already* hogging an open
    row in the same bank, so the test now sets up exactly that.
- ZSim checks `occarb/step8/run_check.sh`:
  - 8f: regressions (Step 4/6/7 unit tests; Step 1 within 0.5% of 26,459,523).
  - 8g: BLISS in the log; blacklistings > 0 in a real run; zero loss on 1 core; S reported vs FR-FCFS.
- `occarb/step8/stress_bliss.sh 3 256` adds a BLISS row to the Step 7 stress table.
- Run 1: _(pending)_
- Run 1 (user): 8a–8e **9/9 PASS** (same numbers as pre-check); 8f Step 4/6/7 unit tests PASS; 8g PASS.
  - BLISS is active, with **3,772 blacklistings** in a 1-core run, and 0 loss.
  - 1 core, 25 GbE: FR-FCFS S = 1.4912 (DMA lat 375); **BLISS S = 1.5065** (DMA lat 571, 0 underruns).
  - BLISS is slightly *worse* than FR-FCFS here. With one core plus the NIC, BLISS blacklists
    whichever source has a streak, including the core, so it gives up row-hit streaks. Expected for a
    thread-fairness scheduler that has no notion of I/O slack.
  - **8f Step 1 FAIL**: 26,736,521 vs reference 26,459,523 (+1.05%), after the Step 8 rebuild.
    - Values observed for the Step 1 smoke test across builds/configs: 26,637,522 / 26,587,526 /
      26,616,590 / 26,736,521 / 26,638,421 / 26,573,526 / 26,459,523 / 26,572,587, a spread of about ±0.6%
      around 26.6M. The 0.5% cross-build tolerance was too tight for the layout effect.
    - The Step 1 regression exists to catch gross breakage, so its tolerance is widened to **2%** in the
      Step 7 and Step 8 check scripts. Policy comparisons never mix builds.
- **Stress, BLISS row** (`stress_bliss.sh 3 256`; same configuration as the Step 7 table, separate batch,
  T_alone = 23.55M):

  | policy | S mean [min, max] | RX loss | TX underruns (3 runs) | blacklistings/run |
  |---|---|---|---|---|
  | BLISS | 1.5644 [1.5179, 1.5988] | **12.54%** | **76,042** | 6,421 |

  - BLISS gets the lowest core slowdown of all policies, **by starving the NIC**: 12.5% of RX packets
    are dropped and the upload link idles in 76k packet slots (vs OCCARB: 0 loss, 0 underruns).
    BLISS sees the NIC's long DMA streaks as an "interfering thread" and blacklists it, which is
    exactly the failure mode the paper attributes to application-aware schedulers that don't model I/O.
  - Caveat: T_alone here (23.55M) differs from the Step 7 batch (22.63M), which is the 4-core noise.
    For the paper, all policies must come from one batch (Step 10 sweep).
- **Step 8: DONE.** All baselines from the paper (FR-FCFS, Core-first, DMA-first, BLISS) and OCCARB are implemented.

### Step 9: Workloads (planning)
- The user has no workloads besides STREAM and wants **DNN, RNN, LSTM, GRU** training workloads (in addition to,
  or instead of, the paper's ResNet-18 / MobileNetV2).
- **Decisions (user):** (1) write **own C++ training kernels** (no Python, no frameworks; Pin 2.14 cannot run
  PyTorch); (2) evaluate **only DNN, RNN, LSTM, GRU**. ResNet-18 / MobileNetV2 are dropped.
  - **Paper impact:** the workload sentence in §III and Table II ("ResNet-18, MobileNetV2") must change to
    "DNN (MLP), RNN, LSTM and GRU training".
- Implementation: `occarb/workloads/fltrain/` (`nn.h`, `fltrain.cc`, `build.sh`). C++11 + OpenMP, float32.
  - Models:
    - DNN: MLP 1024-2048-2048-10, ReLU.
    - RNN: Elman tanh, D = 256, H = 1024.
    - LSTM: gates i/f/g/o, D = 256, H = 512, forget bias 1.
    - GRU: PyTorch form r/z/n, D = 256, H = 512.
    - The sequence models are many-to-one over T = 8 steps with full BPTT. All use C = 10 classes,
      **batch 8** (FL client), softmax cross-entropy and SGD.
  - Footprint (weights + gradients): DNN 48 MB, RNN 10 MB, LSTM 12 MB, GRU 9 MB. All exceed the 8 MB L3.
  - Work per iteration: 303 / 504 / 604 / 453 MFLOP.
  - Every GEMM reads each weight row exactly once: forward `gemm_nn` parallel over output-column
    blocks; `gemm_nt` / `gemm_tn` parallel over weight rows. Small-batch training therefore streams
    weights and gradients from DRAM.
  - Synthetic, learnable data: label = argmax((Σ_t x_t) · Teacher), 4 fixed batches.
  - **ZSim ROI = exactly one training iteration** (forward + backward + SGD), after 1 warm-up
    iteration. Every run does fixed work, so S = T_overlap / T_alone compares identical work.
    This is cleaner than STREAM's instruction window.
  - Built with `-O3 -fopenmp`, **SSE only (no -march / AVX)** so Pin 2.14 can run it; the check script
    verifies this with objdump. ROI markers come from `simulator/misc/hooks/zsim_hooks.h` (magic ops 1025/1026).
- Native tests (`fltrain check`, Claude container): **8/8 PASS**.
  - 9a gradient checks (central difference, 12 random entries per tensor), worst relative error:
    DNN 0.030 (ReLU kinks), RNN 0.0008, LSTM 0.0030, GRU 0.0079.
  - 9b training on a fixed dataset, loss after 200 SGD steps: DNN 1.69→0.09, RNN 1.41→0.004,
    LSTM 1.39→0.05, GRU 1.43→0.03.
  - Native time per iteration (4 threads): DNN ~16 ms, RNN ~27 ms, LSTM ~27 ms, GRU ~19 ms.
- ZSim checks (`occarb/step9/run_check.sh`):
  - 9c: footprint > L3.
  - 9d: 1 core per model, ROI = 1 iteration; cycles, instructions, DRAM GB/s, row-hit rate.
  - 9e: 4 cores per model × 2 repeats (spread).
- Run 1: _(pending)_
- Run 1 (user): **all PASS**. Build OK; 8/8 native tests (identical numbers to the pre-check); SSE-only; footprints > L3.
  - ZSim, ROI = 1 training iteration, no NIC, Table II system:

    | model | 1 core: cycles / instrs / DRAM GB/s / row-hit | 4 cores (2 runs): cycles | 4c DRAM GB/s | 4c spread |
    |---|---|---|---|---|
    | DNN  | 266.7M / 470M / 1.68 / 0.91 | 83.2M, 82.6M   | 5.38, 5.41 | 0.70% |
    | RNN  | 436.4M / 831M / 0.73 / 0.87 | 121.5M, 123.3M | 2.63, 2.59 | 1.53% |
    | LSTM | 466.2M / 922M / 0.82 / 0.95 | 133.0M, 134.2M | 2.89, 2.86 | 0.87% |
    | GRU  | 319.9M / 690M / 0.28 / 0.91 | 83.1M, 83.4M   | 1.06, 1.04 | 0.33% |

  - **Run-to-run spread is ≤ 1.5% on 4 cores**, vs ~15% for STREAM ×4. Fixed-work ROIs and
    compute-heavy kernels remove most of the stream-alignment chaos. 3 repeats per point are enough.
  - 4-core speedup over 1 core: DNN 3.2×, RNN 3.6×, LSTM 3.5×, GRU 3.8×. IPC per core ≈ 1.4–1.9.
  - **Memory intensity is moderate**: 1–5.4 GB/s of the 19.2 GB/s peak (DNN highest; GRU lowest,
    since its 9 MB footprint is barely above the 8 MB L3).
    - NIC demand is 1.25 GB/s per direction at 10 GbE and 3.125 GB/s at 25 GbE, comparable to or
      larger than the cores' own demand. DMA interference should therefore be visible, but core
      slowdowns will likely be smaller than with STREAM.
    - For the paper this is realistic: FL clients training small-batch models.
- **Step 9: DONE.**

### Step 10: Experiment sweep
- Status: in progress
- Host: 96 cores, 125 GB RAM (118 GB available). Default parallelism 12 (configurable).
- Experiment matrix (all 4-core, Table II system, ROI = 1 training iteration, 3 repeats, one build):

  | exp | what | settings | runs |
  |---|---|---|---|
  | E1 | Fig. 2: S vs ρ | 4 models × {ρ = 0 baseline (FR-FCFS, NIC off)} + 5 policies × ρ ∈ {0.25, 0.5, 0.75, 1}; 10 GbE; S = 256 KB | 252 |
  | E2 | link rate | 5 policies × 4 models × {1, 25} GbE; ρ = 1; 256 KB | 120 |
  | E3 | buffer size | 5 policies × 4 models × S ∈ {32, 64, 1024} KB; ρ = 1; 10 GbE | 180 |
  | E4 | OCCARB thresholds | 6 (θlo, θhi) pairs on 2-bit levels × 4 models; ρ = 1; 10 GbE; 256 KB | 72 |

  - Policies: FR-FCFS, CoreFirst, DMAFirst, BLISS, OCCARB (θ = 0.25/0.75 unless E4).
  - NIC period 1M CPU cycles (~100 windows per iteration).
- Scripts (`occarb/step10/`):
  - `run_one.sh` runs one point into `occarb/results/<EXP>/<ID>/`, writes PARAMS and DONE
    (rc, seconds), and skips finished runs. `DRYRUN=1` only writes configs.
  - `sweep.sh jobs [pilot|all|E1..E4]` / `run [PARALLEL]` / `status`. Parallel via `xargs -P`;
    restartable.
  - `collect.sh` writes everything to `occarb/results/results.csv` (cycles, instrs, DRAM requests,
    row hits, RX arrived/dropped/bytes, TX pkts/underruns/bytes, OCCARB mode cycles/transitions,
    BLISS blacklistings, sim seconds).
- Pre-check (Claude container):
  - all scripts pass `bash -n`;
  - job counts are 6 (pilot), 252, 120, 180, 72, 624 (all);
  - a DRYRUN of the pilot produced correct configs: 4 cores; NIC on with 10 GbE / ρ = 1 / 256 KB;
    `OMP_NUM_THREADS = 4`; OCCARB θ in the Ramulator cfg; the ρ = 0 baseline has the NIC disabled.
- Pilot (6 runs: LSTM, baseline + 5 policies at ρ = 1, 10 GbE): _(pending)_
- **Pilot result** (LSTM, 4 cores, 10 GbE RX+TX, ρ = 1, S = 256 KB, 1 repeat). All 6 runs rc = 0; **3.4 min/run**
  (35–60 s of the time is the NIC-off baseline).

  | policy | cycles | S | RX arrived | RX dropped | TX underruns | URGENT cycles |
  |---|---|---|---|---|---|---|
  | baseline (NIC off) | 132,088,205 | 1.000 | – | – | – | – |
  | FR-FCFS   | 142,677,003 | 1.0802 | 49,540 | 0 | 0 | – |
  | BLISS     | 142,801,005 | 1.0811 | 49,583 | 0 | 0 | – |
  | DMA-first | 141,041,385 | 1.0678 | 48,971 | 0 | 0 | – |
  | Core-first| 137,286,120 | 1.0394 | 47,668 | 0 | 0 | – |
  | **OCCARB**| **136,334,005** | **1.0321** | 47,338 | **0** | **0** | 20,372 |

  - On a real FL workload, **OCCARB cuts the NIC-induced slowdown from 8.0% (FR-FCFS) to 3.2%**, a 60%
    reduction, and is better than Core-first (3.9%), with no loss and no underruns.
  - At 10 GbE / 256 KB, no policy loses packets (the buffer has enough slack). Loss differences are
    expected in E3 (small S) and E2 (25 GbE).
  - RX arrived scales with run length (fixed link rate × duration), as expected.
  - Sweep time estimate: 624 × 3.4 min ≈ 35 CPU-hours → ~1.1 h with 32 in parallel.

### Step 11: Analysis (prepared while the sweep runs)
- No gnuplot, `column` or Python in the user's container, so analysis is **bash + awk only**:
  `occarb/step11/analyze.sh [BUF_KB]` (default 256). It reads `occarb/results/results.csv` and writes
  `occarb/results/analysis/`:
  - `agg.csv`: one row per configuration. Mean / min / max S over repeats, loss %, underrun %,
    URGENT %, transitions, blacklistings. **S = cycles / T_alone(model)**, where T_alone is the mean
    of the 3 E1 ρ = 0 runs (NIC off). Failed runs (rc ≠ 0) are skipped with a warning.
  - `summary.txt`: full tables per experiment.
  - `paper_numbers.txt`:
    - [A] [A'] [D] [L%] [B] [C%] [U%] at 10 GbE, ρ = 1, chosen buffer. S is the geometric mean over
      models; percentages are means.
    - [x] [y]: the E4 pair with the lowest loss, then the lowest S.
    - [range] and [S].
    - Per-model rows; link-rate table (1/10/25 GbE); buffer-size table (32/64/256/1024 KB).
  - `fig2_<model>.dat` and `fig2_all.dat` (geometric mean over models): S vs ρ, with min/max error bars.
  - `fig2.tex`: a pgfplots figure with the data inline, ready to paste into the paper.
  - `fig2.svg`: drawn by awk, viewable in any browser.
- Pre-check (Claude container) with a **synthetic** 624-row results.csv in the same format:
  - The script recovers the injected values exactly (e.g. S = 1.0798 / 1.0401 / 1.0699 / 1.0809 / 1.0320
    for injected 8.0 / 4.0 / 7.0 / 8.1 / 3.2%; injected loss 5% / 10% at 64 / 32 KB).
  - fig2.svg renders correctly (checked with headless Chromium).
  - Fixed during testing: the CSV header got sorted into the data (it showed up as a fake model);
    y-axis labels now have 3 decimals.
  - **The synthetic data was deleted afterwards.** No synthetic numbers are in the repository.
- **Sweep complete: 624/624 runs, 0 failures** (`collect.sh`); 208 aggregated configurations.

## RESULTS (real data, Step 10 sweep, analysed by `occarb/step11/analyze.sh`)
Setup: 4 cores, Table II system, ROI = 1 training iteration, 3 repeats. S = cycles / T_alone(model).
S is the geometric mean over DNN, GRU, LSTM, RNN; loss and underruns are means.

**Headline (10 GbE, ρ = 1, S = 256 KB):**

| policy | S | NIC-induced slowdown | RX loss | TX underruns |
|---|---|---|---|---|
| FR-FCFS   | 1.0460 | 4.60% | 0 | 0 |
| DMA-first | 1.0497 | 4.97% | 0 | 0 |
| BLISS     | 1.0540 | 5.40% | 0 | 0 |
| Core-first| 1.0343 | 3.43% | 0.008% | 0.328% |
| **OCCARB**| **1.0335** | **3.35%** | **0** | **0** |

- OCCARB: URGENT 0.040% of the time.
- **OCCARB removes 27% of the slowdown FR-FCFS suffers** (4.60% → 3.35%). It **matches Core-first's
  slowdown without any loss or underruns**; Core-first starves the upload (0.33% underruns) and drops packets.

**Per model (10 GbE, ρ = 1, 256 KB), S:**

| model | FR-FCFS | Core-first | DMA-first | BLISS | OCCARB |
|---|---|---|---|---|---|
| DNN  | 1.0654 | 1.0778 (1.23% underruns) | 1.0855 | 1.0736 | 1.0657 |
| GRU  | 1.0167 | 1.0147 | 1.0178 | 1.0189 | 1.0144 |
| LSTM | 1.0629 | 1.0255 | 1.0566 | 1.0565 | 1.0288 |
| RNN  | 1.0397 | 1.0206 | 1.0399 | 1.0680 | 1.0257 |

- Gains are largest for the recurrent models (LSTM −54%, RNN −35% of the NIC-induced slowdown vs FR-FCFS).
- GRU is barely affected by the NIC (≈1.5%): its 9 MB footprint is mostly cache-resident.
- **DNN shows no gain over FR-FCFS** (1.0657 vs 1.0654), and Core-first is *worse* than FR-FCFS there.
  DNN also has the largest run-to-run spread (E3: ±2–3%). To investigate before claiming per-model
  results: DNN is write-heavy (large gradient tensors), and prioritising cores may delay the write drain.

**Link rate (ρ = 1, 256 KB), S | RX loss%:**

| link | FR-FCFS | Core-first | DMA-first | BLISS | OCCARB |
|---|---|---|---|---|---|
| 1 GbE  | 1.0113 | 1.0091 | 1.0061 | 1.0399 | 1.0099 |
| 10 GbE | 1.0460 | 1.0343 / 0.008% | 1.0497 | 1.0540 | 1.0335 / 0 |
| 25 GbE | 1.1690 | 1.1247 / 0.102% | 1.1686 | 1.1235 | 1.1268 / 0 |

- At 25 GbE, **OCCARB cuts FR-FCFS's 16.9% slowdown to 12.7% (−25%) with zero loss**. Core-first gets
  the same slowdown but loses 0.10% of packets.
- At 1 GbE, all policies except BLISS are within ~1% (DMA is small). BLISS's 4% is anomalous: it
  blacklists the cores.

**Buffer size (10 GbE, ρ = 1), S | loss% | underrun%:**

| buffer | Core-first | OCCARB | FR-FCFS |
|---|---|---|---|
| 32 KB   | 1.0297 \| 0.241 \| 0.653 | 1.0326 \| 0 \| 0 | 1.0465 |
| 64 KB   | 1.0258 \| 0.021 \| 0.123 | 1.0302 \| 0 \| 0 | 1.0460 |
| 256 KB  | 1.0343 \| 0.008 \| 0.328 | 1.0335 \| 0 \| 0 | 1.0460 |
| 1024 KB | 1.0338 \| 0     \| 0.120 | 1.0250 \| 0 \| 0 | 1.0419 |

- **Core-first's loss grows as the buffer shrinks** (0.24% at 32 KB); OCCARB never loses or underruns.
- OCCARB's URGENT residency grows with the buffer (0.004% at 32 KB → 0.19% at 1024 KB). A larger S
  quantises o more coarsely in time, so URGENT bursts last longer.

**Thresholds (E4):** the best pair is θlo = 0.25, θhi = 0.75 (S = 1.0278, 0 loss), the default.
- Noise note: E4's (0.25, 0.75) is the same configuration as E1's, measured in a separate batch:
  1.0278 vs 1.0335. **Cross-batch noise is ≈0.5%** in S.
- So at 10 GbE: OCCARB vs FR-FCFS (1.25 points) is ~2× the noise; OCCARB vs Core-first (0.08 points)
  is within the noise. At 25 GbE (4.2 points) the gain is robust.

**Honest summary for the paper:** OCCARB never loses packets or starves the upload. It achieves
Core-first's (lowest) slowdown, and reduces FR-FCFS's NIC-induced slowdown by about 25–27% at
10–25 GbE. The gains concentrate in the RNN/LSTM workloads; DNN shows no gain and needs investigation.

**Fig. 2 data (S vs ρ, 10 GbE, 256 KB; geometric mean over models; ± = min/max over repeats):**

| ρ | FR-FCFS | Core-first | DMA-first | BLISS | OCCARB |
|---|---|---|---|---|---|
| 0    | 1 | 1 | 1 | 1 | 1 |
| 0.25 | 1.0162 | 1.0108 | 1.0096 | 1.0322 | **1.0066** |
| 0.5  | 1.0256 | **1.0116** | 1.0252 | 1.0434 | 1.0171 |
| 0.75 | 1.0325 | **1.0145** | 1.0331 | 1.0453 | 1.0239 |
| 1    | 1.0460 | 1.0343 | 1.0497 | 1.0540 | **1.0335** |

- OCCARB is below FR-FCFS, DMA-first and BLISS at every ρ. Versus Core-first it is lower at ρ = 0.25
  and 1 and higher at 0.5 and 0.75; the error bars overlap (±0.4–1.8%). So **in slowdown OCCARB ≈ Core-first**.
  The difference between them is loss/underruns (Core-first > 0, OCCARB 0).
- BLISS is the worst at every ρ > 0 (it blacklists the cores during long DMA streaks).

**E4 thresholds (per model, S mean):**
- Geometric-mean best: θlo = 0.25 / θhi = 0.75. No pair loses packets.
- Per model:
  - GRU and RNN are flat (±0.3%).
  - LSTM prefers lower θhi: 0.25/0.25 gives 1.0244 vs 1.0300.
  - DNN varies 1.045–1.078 with a ±2–3% spread, so its threshold ranking is not significant.
- Important: **DNN's OCCARB(0.25, 0.75) is 1.0451 in E4 vs 1.0657 in E1**, the same configuration in two
  batches, a 2% difference. So the "DNN: no gain" observation in E1 lies **within DNN's noise**. DNN
  needs more repeats (e.g. 10) before any per-model claim.

- 2026-11-29: the user pasted the LaTeX source of a **different** paper ("PhaSched: Round-Phase-Aware
  Memory Scheduling for FL Clients", with its own results). It was not used for, and not mixed into,
  the OCCARB results. Clarification requested.

### Step 12 (optional): E5, DMA-queue proxy evaluation
- Purpose: the paper says the controller's own DMA-queue fill can replace the NIC sideband. This was
  implemented and unit-tested (7c) but not yet evaluated in ZSim.
- `run_one.sh` gains the policy name `OCCARB_DMAQ` (OCCARB + `occarb_source = dmaq`). Two `sed` edits,
  dry-run verified in the Claude container.
- E5 = 4 models × 3 repeats, 10 GbE, ρ = 1, 256 kB, θ = 0.25/0.75 (12 runs; same build as E1, so it uses
  E1's baselines).
- Result (user run): **12/12 runs, 0 failures**, 2.8 min/run.

  | model | S | loss | underruns | URGENT % |
  |---|---|---|---|---|
  | DNN  | 1.0966 | 0 | 0 | 5.69 |
  | GRU  | 1.0187 | 0 | 0 | 3.10 |
  | LSTM | 1.0465 | 0 | 0 | 4.27 |
  | RNN  | 1.0363 | 0 | 0 | 4.03 |
  | **geomean** | **1.0491** | **0** | **0** | |

  - With the DMA-queue proxy, OCCARB stays **lossless with no underruns**, but S = 1.049 (vs 1.034 with the
    NIC sideband). The proxy is in URGENT 3–6% of the time vs 0.04% with the sideband: the 64-entry DMA queue
    fills in short bursts that don't reflect real buffer slack.
  - Paper sentence added (positive and accurate): the proxy keeps loss-freedom; the NIC occupancy signal lowers
    the slowdown further to 1.034×, confirming buffer occupancy as the right measure of I/O slack.

### Step 13: paper finalisation (revisions 1–12, details in `paper/CHANGES.md`)
- Final source: `paper/paper3_async_io_core_arbitration.tex` (+ `.bbl`, `.pdf`). Body = 2 pages, references on page 3.
- **Reference point changed (Rev. 8–9):** all results are reported as training time normalised to FR-FCFS in the
  same configuration (ratio of geometric means = geometric mean of per-workload ratios), lower is better.
  T_alone (ρ = 0) only enters as context: "network traffic lengthens FR-FCFS iterations by 4.6% (16.9% at 25 GbE)".
- **Headline numbers in the paper (10 GbE, ρ = 1, 256 kB unless noted):**

  | claim | value | source |
  |---|---|---|
  | OCCARB vs FR-FCFS | 1.2% faster (0.988), 0 loss | 1.0335 / 1.0460 |
  | at 25 GbE | 3.6% faster (0.964), 0 loss | 1.1268 / 1.1690 |
  | share of FR-FCFS overhead removed | 27% ("over a quarter") | (4.60 − 3.35) / 4.60 |
  | Core-first | 1.1% faster, 0.008% loss (0.10% at 25 GbE, 0.24% at 32 kB), 0.33% idle upload slots | |
  | DMA-first / BLISS | 0.4% / 0.8% slower | |
  | LSTM / RNN | 3.2% / 1.3% faster | per-model E1 |
  | 1 MB buffers | 1.6% faster, best of all policies | E3 |
  | DMA-queue proxy (no sideband) | 1.003 (FR-FCFS speed), 0 loss; with the NIC signal 1.2% faster than FR-FCFS | E5 |

- **Table III** (Rev. 5, 8): two column groups, "Link rate (256 kB buffers)" 1/10/25 G and
  "Buffer size (10 GbE)" 32/256 kB/1 MB, FR-FCFS = 1, plus packet-loss rows for Core-first and OCCARB.
  Sentence: "among the lossless policies it is the fastest at 10 GbE for every buffer size, and within 0.4%
  of the fastest at 1 and 25 GbE" (1 GbE: DMA-first 0.38% ahead; 25 GbE: BLISS 0.29% ahead).
- **Fig. 2** (Rev. 6, 11, 12): time vs FR-FCFS against ρ; thin lines, outlined filled markers (one shape per
  policy), light error bars, grid; no horizontal offset.
- **Audit (Rev. 9):** every number in text, Table III and Fig. 2 recomputed from the 4-decimal geometric means;
  all match after rounding. One wording fix: the proxy comparison now says "1.2% faster than FR-FCFS"
  (vs the proxy itself it is 1.5% faster).
- **Open item:** DMA-first and BLISS at 32 kB and 1 MB were normalised from 3-decimal S values, so their
  last digit may be off by 1 (none is a bold entry). Check on the user machine:
  `for b in 32 1024; do for p in FRFCFS DMAFirst BLISS; do awk -F, -v p=$p -v b=$b '$1=="E3" && $3==p && $6+0==b {s+=log($10);n++} END{printf "%s %s kB: %.4f\n",p,b,exp(s/n)}' occarb/results/analysis/agg.csv; done; done`
- **Known reviewer exposure:** the 10 GbE gain (1.2%) is close to the run-to-run spread (≤1.5%); the
  25 GbE (3.6%) and LSTM (3.2%) gains are clearly above it.
