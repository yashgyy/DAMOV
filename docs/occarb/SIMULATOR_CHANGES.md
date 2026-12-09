# DAMOV-SIM Change Log (OCCARB)

Every change made to the simulator (ZSim, Ramulator, configs, scripts) for OCCARB.
For each change: what file, what changed, why, and how to undo it.

Base: unmodified DAMOV repository (commit `7a2147b`, "Update get_stats_per_app.py").

Legend: **[NEW]** new file · **[MOD]** modified existing file · **[DEL]** deleted file

---

## Summary of touched files

| File | Type | Step | Purpose |
|---|---|---|---|
| `simulator/occarb/step1/smoke.cfg` | NEW | 1 | Smoke-test config: 1 core + Ramulator DDR4 |
| `simulator/occarb/step1/run_check.sh` | NEW | 1 | Automated Step 1 checks (1a–1d) |

| `simulator/ramulator-configs/DDR4-occarb.cfg` | NEW | 2 | DDR4-2400, 1 ch, 1 rank, 8Gb x8, `queue_size = 64` |
| `simulator/templates/template_occarb.cfg` | NEW | 2 | Table II system template (4 OOO cores, L1/L2/L3, Ramulator) |
| `simulator/ramulator/Controller.h` | **MOD** | 2 | `queue_size` config knob for readq/writeq depth + print |
| `simulator/occarb/rebuild.sh` | NEW | 2 | Clean rebuild of Ramulator + ZSim |
| `simulator/occarb/lib.sh` | NEW | 2 | Shared helpers for check scripts |
| `simulator/occarb/step2/run_check.sh` | NEW | 2 | Step 2 checks (2a–2e) |

| `simulator/ramulator/Request.h` | **MOD** | 3 | `bool is_dma = false;` source tag |
| `simulator/occarb/step3/test_request.cc` | NEW | 3 | Unit test for the tag |
| `simulator/occarb/step3/run_check.sh` | NEW | 3 | Step 3 checks (3a–3c) |

| `simulator/ramulator/NicModel.h` | NEW | 4 | NIC RX/TX buffer + link + occupancy model (header-only) |
| `simulator/occarb/step4/test_nic.cc` | NEW | 4 | NIC unit tests (4a–4j) |
| `simulator/occarb/step4/run_check.sh` | NEW | 4 | Builds and runs the NIC unit tests |

| `simulator/src/ramulator_mem_ctrl.h` | **MOD** | 5a | `clockDivide` flag + `setClockDivide()` |
| `simulator/src/ramulator_mem_ctrl.cpp` | **MOD** | 5a | Optional clock divider in `tick()`; setter |
| `simulator/src/init.cpp` | **MOD** | 5a | Reads `sys.mem.clockDivide` (default false) |
| `simulator/templates/template_occarb.cfg` | MOD | 5a | `clockDivide = true;` |
| `simulator/occarb/step5a/run_check.sh` | NEW | 5a | Step 5a checks |

| `simulator/src/ramulator_mem_ctrl.h` | **MOD** | 5b | NIC injector members, `setNic()`, DMA callbacks |
| `simulator/src/ramulator_mem_ctrl.cpp` | **MOD** | 5b | `#include "NicModel.h"`, NIC stats, `nicTick()` in `tick()`, `setNic`, callbacks |
| `simulator/src/init.cpp` | **MOD** | 5b | `#include "NicModel.h"`; reads `sys.mem.nic.*`, attaches the NIC |
| `simulator/templates/template_occarb.cfg` | MOD | 5b | `nic = { enable = false; ... }` block |
| `simulator/occarb/lib.sh` | MOD | 5b | `zstat`, `nic_set` helpers |
| `simulator/occarb/step5b/run_check.sh` | NEW | 5b | Step 5b checks (b0–b7) |

| `simulator/ramulator/Controller.h` | **MOD** | 6 | `dmaq`, `src_policy`, `pick_dma()`, DMA routing in `enqueue`, arbitration in `tick` |
| `simulator/ramulator/Memory.h` | **MOD** | 6 | `pending_requests()` counts `dmaq` |
| `simulator/occarb/step6/test_sched.cc` | NEW | 6 | Ramulator-only scheduler unit tests (via RamulatorWrapper) |
| `simulator/occarb/step6/run_check.sh` | NEW | 6 | Step 6 checks |
| `simulator/occarb/lib.sh` | MOD | 6 | `ram_policy DIR POLICY` helper |

| `simulator/ramulator/Controller.h` | **MOD** | 7 | OCCARB policy, mode FSM `occ_update()`, `occupancy()`, `set_io_level()`, `bank_has_core_req()`, stats |
| `simulator/ramulator/Memory.h` | **MOD** | 7 | `MemoryBase::set_io_level` (virtual, default no-op) + `Memory<T>` forwarder |
| `simulator/ramulator/RamulatorWrapper.{h,cc}` | **MOD** | 7 | `set_io_level()` |
| `simulator/src/ramulator_mem_ctrl.cpp` | **MOD** | 7 | `nicTick()` sends the level each cycle |
| `simulator/occarb/step7/step7.patch` | NEW | 7 | Unified diff of the 5 source files (apply with GNU `patch`) |
| `simulator/occarb/step7/test_occarb.cc` | NEW | 7 | OCCARB unit tests |
| `simulator/occarb/step7/run_check.sh`, `stress.sh` | NEW | 7 | ZSim checks / 4-core stress experiment |
| `simulator/occarb/lib.sh` | MOD | 7 | `ram_set DIR KEY VALUE` |

Existing simulator source files modified so far: `ramulator/Controller.h` (Steps 2, 6, 7, 8), `ramulator/Request.h` (Step 3),
`ramulator/Memory.h` (Steps 6, 7), `ramulator/RamulatorWrapper.{h,cc}` (Step 7), `src/ramulator_mem_ctrl.h`,
`src/ramulator_mem_ctrl.cpp` (Steps 5a, 5b, 7), `src/init.cpp` (Steps 5a, 5b).

---

## Step 1: Baseline build + smoke run

### What we did
- Built the unmodified simulator (`scripts/compile.sh`: libconfig → `libramulator.so` → ZSim via scons).
- Added a smoke test to confirm that ZSim drives Ramulator DDR4 and that results are repeatable.

### Changes
- **[NEW] `simulator/occarb/step1/smoke.cfg`**
  - 1 `Simple` core, 32 kB L1i/L1d, 256 kB L2, `mem.type = "Ramulator"` using the
    existing `ramulator-configs/DDR4-config.cfg`.
  - Workload: `dd if=/dev/zero of=/dev/null bs=4M count=100`. The 4 MB buffer is bigger
    than the L2, so the traffic must reach DRAM.
  - `sim.stats = "smoke"`, so Ramulator writes `smoke.ramulator.stats` to the run directory.
- **[NEW] `simulator/occarb/step1/run_check.sh`**
  - Runs the smoke config twice, in `occarb/step1/out_run1` and `out_run2`. It symlinks
    `ramulator-configs/` into each run directory, because the config path is relative.
  - Checks:
    - 1a: build outputs exist.
    - 1b: the run exits 0 and writes `smoke.zsim.out`.
    - 1c: core cycles > 0 and Ramulator `read_requests` > 0 (originally `numberofreads_s_0`, which is a DRAMPower-only stat).
    - 1d: the cycle count is identical across the two runs.

- **[MOD, our own file] `simulator/occarb/step1/run_check.sh`** (after run 1):
  - It now reads `smoke.zsim.out` instead of `zsim.out`.

- **[MOD, our own files] `smoke.cfg` + `run_check.sh`** (after run 2, Pin injector crash):
  - `smoke.cfg` now mirrors `templates/template_host_ooo.cfg`: OOO core, `pinOptions = "-ifeellucky"`,
    `gmMBytes = 8192`, `deadlockDetection = false`, `startFastForwarded = True`. The workload is
    `WORKLOADS_ROOT/STREAM/stream_copy 1` instead of `dd`.
  - `run_check.sh` replaces `WORKLOADS_ROOT` with `<repo>/workloads` and writes the result into each run directory.

### Ramulator stats to use (lesson from Step 1)
- Request counts: `read_requests`, `write_requests`, `incoming_requests` (`ramulator/Memory.h:176-199`).
- `numberof*_s_<ch>` (`Controller.h:414+`) are DRAMPower energy counters. Don't use them for traffic.

### Required ZSim settings on this setup (lesson from Step 1)
- `sim.pinOptions = "-ifeellucky"` is **mandatory**. Without it, Pin 2.14 aborts
  (`Injector exited with signal 6`) and the harness still exits 0.
- Use workload binaries from `workloads/`. Don't use system binaries.
- Every OCCARB config will be derived from DAMOV's templates to inherit these settings.

### DAMOV output-file naming (important for all later scripts)
DAMOV changed ZSim's output naming. Every output goes to the run's working directory
(`getcwd`, `src/zsim_harness.cpp:332`) with the `sim.stats` value as a prefix:
- `<stats>.zsim.out`, `<stats>.zsim.h5`, `<stats>.zsim-ev.h5`, `<stats>.zsim-cmp.h5` (`src/init.cpp:842-845`)
- `<stats>.ramulator.stats` (`src/ramulator_mem_ctrl.cpp:105`)

### Simulator behaviour changed?
No. Only new files were added.

### Undo
`rm -rf simulator/occarb/step1`

### Observations for later steps (no change made yet)
- `ramulator/Controller.h:170`: `Queue::max = 32`. Table II needs 64 (Step 2).
- `ramulator/Scheduler.h:28`: only FCFS, FRFCFS, FRFCFS_Cap and FRFCFS_PriorHit exist.
  Core-first, DMA-first, OCCARB and BLISS must be added (Steps 6–8).
- `ramulator/Request.h:22`: requests carry only `coreid`. There is no source (DMA/core) tag yet (Step 3).
- `src/ramulator_mem_ctrl.cpp:161`: `Ramulator::tick()` is where the NIC/DMA injector will hook in (Step 5).
- `templates/template_host_ooo.cfg:68`: uses the HMC config, not DDR4 (Step 2).

---

## Step 2: Table II system config

### What we did
- Defined the paper's system (Table II) as a DAMOV-style template plus a dedicated DDR4 config.
- Made the Ramulator controller queue depth configurable, because the paper needs 64 entries
  and the stock value is a hard-coded 32.

### Changes
- **[NEW] `simulator/ramulator-configs/DDR4-occarb.cfg`**
  - Copy of `DDR4-config.cfg` with `org = DDR4_8Gb_x8` (8 GB, 1 rank) and a new line
    `queue_size = 64`.
  - Unchanged: `standard = DDR4`, `channels = 1`, `ranks = 1`, `speed = DDR4_2400R`.
  - The Ramulator config parser takes exactly 2 tokens per line, so inline comments are not allowed.
- **[NEW] `simulator/templates/template_occarb.cfg`**
  - Derived from `template_host_ooo.cfg`: OOO cores; L1d 32 kB/8-way/4 cyc; L1i 32 kB/4-way/3 cyc;
    L2 256 kB/8-way/7 cyc private; L3 8 MB/16-way/16 banks/27 cyc shared; Ramulator memory;
    `-ifeellucky`; `gmMBytes = 8192`; `startFastForwarded = True`.
  - Placeholders: `NUMBER_CORES`, `STATS_PATH`, `COMMAND_STRING`, `MAX_INSTRS`, `RAMULATOR_CONFIG`.
- **[MOD] `simulator/ramulator/Controller.h`**: in the `Controller(const Config&, DRAM<T>*)`
  constructor, after `fake_ideal_DRAM(configs);`:
  ```cpp
  // OCCARB: configurable read/write queue depth (default 32 when absent)
  if (configs["queue_size"] != "") {
      readq.max = writeq.max = stoul(configs["queue_size"]);
  }
  if (channel->id == 0)
      printf("[RAMULATOR] Controller queue depth: readq=%u writeq=%u\n", readq.max, writeq.max);
  ```
  - Write-drain watermarks (`0.8*writeq.max` / `0.2*writeq.max`, `Controller.h:628-633`) scale
    automatically with the new depth.
  - `otherq` (refresh) is left at 32.
  - Applies to the generic `Controller<T>` (DDR3/DDR4/...). `HMC_Controller.h` is untouched.
- **[NEW] `simulator/occarb/rebuild.sh`**: `make clean && make libramulator.so` in `ramulator/`,
  then `scons`. A clean build is needed because Ramulator's Makefile has no header dependencies,
  so edits to `.h` files are not picked up by a plain `make`.
- **[NEW] `simulator/occarb/lib.sh`**: helpers `gen_cfg`, `run_dir`, `max_cycles`, `ncores`, `rstat`.
- **[NEW] `simulator/occarb/step2/run_check.sh`**: checks 2a–2e.

### Simulator behaviour changed?
- Configs without `queue_size`: no change, apart from 1 extra log line. Check 2a verifies this
  (Step 1 cycles must stay 26,637,522).
- Configs with `queue_size = N`: the read/write queues hold N entries.

### Undo
- Delete the 5 new files.
- Remove the 6 added lines from `Controller.h`.
- Run `bash occarb/rebuild.sh`.

### Script fixes after Step 2 run 1
- `occarb/lib.sh`: `max_cycles` now matches with grep. This system's awk is mawk, which doesn't
  support `[[:space:]]`. **Rule: never use POSIX character classes inside awk in these scripts.**
- `occarb/step2/run_check.sh`: 2a compares against the current-build reference 26,587,526
  and also requires Step 1 to be deterministic; 2d fails if cycles parse as 0.

### Methodology note: rebuilds change absolute cycles
- A rebuild of ZSim/Ramulator changed the Step 1 smoke result from 26,637,522 to 26,587,526
  cycles (−0.19%), with no functional change on that path. The likely cause is that a different
  tool binary changes the address-space layout, which changes physical address → bank mapping.
- Consequence: T_alone and T_overlap must always come from the same build. After each rebuild,
  re-run the baseline.

### Multi-core measurement noise (from Step 2)
- Two identical 4-core runs differ by about 0.12% in cycles, and slightly in DRAM request counts.
  Thread interleaving under ZSim depends on host scheduling.
- Rule: each multi-core configuration is run 3 times, and we report the mean (min–max).
- Single-core runs are bit-reproducible within a build.

### Build note
- In this (Claude) container, the newer GCC fails on `StatType.h` without `#include <cstdint>`.
  This is pre-existing and unrelated to OCCARB. The user's toolchain builds it as is.
  If a newer compiler is used later, add `#include <cstdint>` to `ramulator/StatType.h`.

---

## Step 3: DMA source tag

### What we did
Added a per-request source bit, so later steps can tell NIC DMA traffic from core traffic.
This is the "one source bit per queue entry" that the paper's cost analysis (§II-C) counts.

### Changes
- **[MOD] `simulator/ramulator/Request.h`**: inside `class Request`, right after `int coreid = -1;`:
  ```cpp
  // OCCARB: request source. false = core (cache hierarchy), true = NIC DMA (cache-bypassing)
  bool is_dma = false;
  ```
  - The in-class default means every existing constructor, and therefore every core request
    built in `src/ramulator_mem_ctrl.cpp` (`tick()`, `enqueue()`), is tagged as a core request.
  - The field is copied with the request into the controller queues.
  - This header is included by ZSim (`src/ramulator_mem_ctrl.cpp`), so **both** libraries must be
    rebuilt: `bash occarb/rebuild.sh`.
- **[NEW] `simulator/occarb/step3/test_request.cc`**: standalone unit test that needs no simulator.
- **[NEW] `simulator/occarb/step3/run_check.sh`**: checks 3a–3c.

### Simulator behaviour changed?
No. Nothing reads `is_dma` yet. Absolute cycles may shift by <0.5% from the layout effect.

### Undo
- Remove the 2 lines from `Request.h`.
- Delete `occarb/step3/`.
- Run `bash occarb/rebuild.sh`.

---

## Step 4: NIC model (standalone)

### What we did
Wrote the network-interface model from paper §II-A / §III as a self-contained class, and verified
it with unit tests before connecting it to the simulator.

### Changes
- **[NEW] `simulator/ramulator/NicModel.h`**: `ramulator::NicParams` + `ramulator::NicModel`.
  - It lives in `ramulator/` so that both the ZSim-side injector (Step 5) and the Ramulator
    scheduler (Steps 6–7) can include it.
  - Parameters (defaults): `buf_bytes` S (1 MiB), `link_gbps` (10), `cycle_hz` (1.2e9),
    `rho` (1.0), `period_cycles` (1e6), `pkt_bytes` (1500), `line_bytes` (64),
    `rx_enable`/`tx_enable` (true), `occ_bits` (2).
  - API:
    - `tick()`
    - `want_rx_write()` / `issue_rx_write()` → bytes / `complete_rx_write(bytes)`
    - `want_tx_read()` / `issue_tx_read()` / `complete_tx_read()`
    - `occupancy()`, `level()`, `active()`, `rx_loss_rate()`
    - public counters
- **[NEW] `simulator/occarb/step4/test_nic.cc`**, **[NEW] `simulator/occarb/step4/run_check.sh`**.

### Simulator behaviour changed?
No. Nothing includes `NicModel.h` yet (the check script verifies this), so no rebuild is needed.

### Undo
`rm ramulator/NicModel.h; rm -rf occarb/step4`

---

## Step 5a: Optional CPU/DRAM clock divider

### Why
- ZSim calls `Ramulator::tick()` every CPU cycle (it returns delay 1), and DAMOV had commented out
  the divider. Ramulator therefore ran one DRAM clock per CPU cycle.
- For DDR4-2400 (tCK 0.833 ns = 1.2 GHz) with a 2.4 GHz CPU, DRAM was 2× faster than real.
  That doubles the bandwidth that DMA and cores compete for, which is the effect OCCARB studies.

### Changes
- **[MOD] `src/ramulator_mem_ctrl.h`**
  - New private member after `unsigned long long tickCounter = 0;`:
    `bool clockDivide = false;`
  - New public method after `void enqueue(...)`: `void setClockDivide(bool enable);`
- **[MOD] `src/ramulator_mem_ctrl.cpp`**
  - `tick()`: the 4 commented divider lines are replaced with
    ```cpp
    if (!clockDivide || (tickCounter % freqRatio) == 0) {
      wrapper->tick();
    }
    tickCounter++;
    ```
  - New `Ramulator::setClockDivide(bool)` before `finish()`. It logs
    `[RAMULATOR] Clock divider ON/OFF (DRAM ticks every N CPU cycles)`.
  - `freqRatio = ceil(cpuFreq/memFreq)` was already computed by DAMOV: 2 for 2400/1200.
- **[MOD] `src/init.cpp`**, in the `type == "Ramulator"` branch after `zinfo -> ramulator = ...;`:
  ```cpp
  static_cast<Ramulator*>(mem)->setClockDivide(config.get<bool>("sys.mem.clockDivide", false));  // OCCARB
  ```
- **[MOD] `templates/template_occarb.cfg`**: `mem` block gains `clockDivide = true;`.
- **[NEW] `occarb/step5a/run_check.sh`**.

### Simulator behaviour changed?
- Configs without `clockDivide` (all DAMOV configs, Step 1): no change, apart from 1 log line.
- OCCARB configs (template): DRAM now advances at its real clock. All OCCARB baselines are
  re-measured from Step 5a on.
- Note: the overflow-queue retry in `tick()` still runs every CPU cycle. It only retries `send()`,
  which is harmless.

### Undo
- Revert the 3 source edits.
- Remove the template line (or set `clockDivide = false;`).
- Run `bash occarb/rebuild.sh`.

---

## Step 5b: NIC DMA injector

### What we did
Connected `NicModel` (Step 4) to the simulator. The NIC now generates real cache-bypassing DMA
traffic into Ramulator, alongside the cores' traffic, and reports loss, goodput, DMA latency and
occupancy-level residency.

### Changes
- **[MOD] `src/ramulator_mem_ctrl.h`**
  - Forward declarations `class NicModel; struct NicParams;`.
  - Public `setNic(params, rxBase, txBase, regionBytes, maxInflight)`.
  - Private state: `nic` pointer, ring offsets, in-flight maps (addr → bytes/issue cycle), level
    residency array, latency sums, send-fail counters, 2 callbacks, `nicTick()`.
- **[MOD] `src/ramulator_mem_ctrl.cpp`**
  - `#include "NicModel.h"`.
  - `initStats`: 20 `nic*` lambda stats, only if `nic` is set.
  - `tick()`: `if (nic) nicTick();` after the overflow-queue retry, before `curCycle++`.
  - New `setNic()` (logs `[NIC] enabled: ...`), `nicTick()`, `NIC_rx_write_cb()`, `NIC_tx_read_cb()`.
  - Each cycle: `nic->tick()`; count the level; at most 1 RX write and 1 TX read. A request is
    only marked issued in the NIC model after `wrapper->send()` accepts it.
- **[MOD] `src/init.cpp`**
  - `#include "NicModel.h"`.
  - After `setClockDivide(...)`: reads all `sys.mem.nic.*` keys, then `setNic(...)` if
    `enable`, else logs `[NIC] disabled`.
  - `np.cycle_hz = 1e6 * frequency` (CPU MHz), because `tick()` runs every CPU cycle.
    `np.line_bytes = lineSize`.
- **[MOD] `templates/template_occarb.cfg`**: `nic` block, disabled by default.
- **[MOD] `occarb/lib.sh`**: `zstat DIR STATS NAME`, `nic_set CFG KEY VALUE`.
- **[NEW] `occarb/step5b/run_check.sh`**.

### Modelling notes (for the paper's methodology)
- DMA addresses are sequential and line-granular; they never touch the caches (cache-bypassing).
- DMA requests use `coreid = 0` so Ramulator's per-core vectors stay in range. Total request
  counts include DMA. The NIC-specific numbers come from the `nic*` stats.
- RX space is freed only when the DRAM write *completes*, which is conservative.
- At most 1 request per direction per CPU cycle, and `maxInflight` outstanding per direction
  (default 64).

### Simulator behaviour changed?
- No NIC configured (all DAMOV configs, Step 1) or `enable = false`: no change, only a log line.
- `enable = true` with ρ = 0: the NIC ticks but injects nothing, so timing must be bit-identical
  (check b2).

### Undo
- Revert the edits in the 3 source files.
- Remove the `nic` block from the template.
- Run `bash occarb/rebuild.sh`.

---

## Step 6: Source arbitration policies

### Why a separate DMA queue
Ramulator's controller picks **one** queue per cycle: `readq`, or `writeq` in write-drain mode, or
`otherq` for refresh. DMA writes placed in `writeq` would trigger write drain at 80% occupancy and
block all core reads. No priority rule inside one queue could prevent that. The paper also
specifies separate logical queues.

### Changes (`ramulator/Controller.h`)
1. Members after `Queue otherq;`:
   - `Queue dmaq;`
   - `enum class SrcPolicy { FRFCFS, CoreFirst, DMAFirst } src_policy;`
   - counters `dma_cmds`, `core_cmds`
2. Constructor, after the `queue_size` block:
   - `dmaq.max = readq.max;`
   - parse `src_policy` (absent/`FRFCFS`/`CoreFirst`/`DMAFirst`; anything else aborts)
   - the log line now reads `queue depth: readq=.. writeq=.. dmaq=.., src_policy=..`
3. `enqueue()`:
   - `req.is_dma` → `dmaq`;
   - the read-after-write forwarding shortcut is limited to core reads (`!req.is_dma`).
4. `tick()`:
   - the `req_queue_length_sum` stat includes `dmaq`;
   - after `auto req = scheduler->get_head(queue->q);`, if `dmaq` is non-empty and the selected
     queue is not `otherq`, take the `dmaq` head and let `pick_dma()` decide.
5. `tick()`: `dma_cmds`/`core_cmds` are counted when a request issues its first command.
6. New method `pick_dma(core, core_end, dma)` before `is_ready()`.

`ramulator/Memory.h`: `pending_requests()` also counts `dmaq`.

### Simulator behaviour changed?
- No DMA traffic: `dmaq` stays empty, so the arbitration block never runs and scheduling is identical
  to before. Checked by unit test 6f (core-only) and ZSim check 6i.
- With DMA (Step 5b runs): DMA no longer shares `readq`/`writeq` with the cores, so FR-FCFS numbers
  differ from Step 5b. The Step 6 FRFCFS run is the new baseline.

### Undo
- Revert the `Controller.h` and `Memory.h` edits.
- Delete `occarb/step6/`.
- Run `bash occarb/rebuild.sh`.

---

## Step 7: OCCARB

### Changes
- **`ramulator/Controller.h`**
  - `SrcPolicy` gains `OCCARB`.
  - New members: `OccMode { RELAXED, NEUTRAL, URGENT }`, `occ_theta_lo/hi`, `occ_from_dmaq`,
    `occ_bits`, `io_level/io_levels`, `relaxed_strict`, counters, and 4 `ScalarStat`s.
  - Constructor: parses `src_policy = OCCARB`, `occarb_theta_lo`, `occarb_theta_hi`,
    `occarb_occ_bits`, `occarb_source`, `relaxed_strict`; aborts if lo > hi; names the stats and logs
    `OCCARB: theta_lo=.. theta_hi=.. source=..` (OCCARB only).
  - `tick()`: `if (src_policy == OCCARB) occ_update();` right after the queue-length stats.
  - New methods: `set_io_level()`, `occupancy()`, `occ_update()`, `bank_has_core_req()`.
  - `pick_dma()`: OCCARB maps its mode to CoreFirst/FRFCFS/DMAFirst. CoreFirst also applies
    `relaxed_strict` when on (counts `strict_blocked`).
- **`ramulator/Memory.h`**: `MemoryBase` gets `virtual void set_io_level(int, int) {}`;
  `Memory<T>` forwards it to all controllers.
- **`ramulator/RamulatorWrapper.{h,cc}`**: `set_io_level(level, levels)` → `mem->set_io_level`.
- **`src/ramulator_mem_ctrl.cpp`**, `nicTick()`:
  `wrapper->set_io_level(nic->level(), 1 << nic->p.occ_bits);` after `nic->tick()`.

### Simulator behaviour changed?
- `src_policy` ≠ OCCARB: no. `occ_update()` is not called; `set_io_level` only stores two ints.
  `relaxed_strict` is off by default.
- OCCARB at degenerate thresholds reproduces the static policies exactly (unit test 7b, ZSim check 7g).

### Undo
- `git checkout` the 5 source files to their Step 6 state.
- Run `bash occarb/rebuild.sh`.

### Step 7 follow-up: OpenMP environment and noise tolerance
- **[MOD] `templates/template_occarb.cfg`**: `process0` gains
  `env = "OMP_NUM_THREADS=NUMBER_CORES OMP_WAIT_POLICY=ACTIVE";` (ZSim `processN.env`, `src/pin_cmd.cpp:120-179`).
- **[MOD] `occarb/step1/smoke.cfg`**: the same, with 1 thread. The Step 1 reference becomes 26,459,523.
- **[MOD] `occarb/step7/run_check.sh`**: REF1; 7g/7i compare within a 2% run-to-run noise band.
- Reason: runs with several sequential streams sharing DRAM banks (multi-core, or core + DMA) are
  non-repeatable by 1–15% (row-conflict sensitivity). See PROGRESS.md Step 7.

---

## Step 8: BLISS baseline

### Changes (`ramulator/Controller.h`, 7 edits)
- **E1:** a new block (from `occarb/step8/bliss_block.txt`) after the OCCARB stats line.
  - Members: `bliss_threshold`, `bliss_clear_cycles`, `bliss_last_src`, `bliss_streak`,
    `bliss_black` (65 entries: cores 0..63, NIC 64), `bliss_blacklistings`, `bliss_blacklist_stat`.
  - Methods: `bliss_src()`, `bliss_bl()`, `bliss_config()`, `bliss_tick()`, `bliss_served()`,
    `bliss_better()`, `bliss_head()`.
- **E2:** `SrcPolicy` gains `BLISS`.
- **E3:** constructor parses `src_policy = BLISS` and calls `bliss_config(configs)`, which reads the
  parameters, names the stat and logs `BLISS: threshold=.. clear_cycles=..`.
- **E4:** `tick()` calls `bliss_tick()` (periodic clear) under BLISS.
- **E5:** under BLISS, the core-queue head (not for refresh/otherq) and the DMA-queue head come from
  `bliss_head()` instead of `scheduler->get_head()`.
- **E6:** when a request issues its first command, `bliss_served(*req)` updates the streak/blacklist.
- **E7:** `pick_dma()` gains `case SrcPolicy::BLISS: return bliss_better(dma, core);`.

### Simulator behaviour changed?
No for any other policy: every BLISS path is guarded by `src_policy == SrcPolicy::BLISS`. Checked by unit test 8e
and the Step 6/7 unit tests.

### Undo
- Remove the E1 block and the 6 one-line edits.
- Run `bash occarb/rebuild.sh`.

## Steps 9–12: workloads, sweep, analysis, DMA-queue proxy (no simulator source changes)
Steps 9–12 add files under `simulator/occarb/` only. **ZSim and Ramulator source code is unchanged after Step 8**
(last source commit: "Step 8: BLISS baseline").

### Step 9: FL training workloads (`occarb/workloads/fltrain/`)
- `nn.h`: header-only C++ DNN (MLP), RNN, LSTM and GRU with forward/backward passes, SGD and OpenMP loops.
- `fltrain.cc`: `fltrain check` (gradient and convergence tests, native), `fltrain info <model>`,
  `fltrain <model> [k=v ...]`. Runs `warmup` iterations natively, then exactly `iters` (default 1) iterations between
  `zsim_roi_begin()` / `zsim_roi_end()`. Defaults: batch 8; DNN D=1024 H=2048 L=2; RNN H=1024; LSTM/GRU H=512;
  D=256, T=8 for the recurrent models. Weights + gradients 9–48 MB, larger than the 8 MB L3.
- `build.sh`: `g++ -O3 -fopenmp -std=c++11 -I ../../../misc/hooks` (SSE only, no `-march`, so Pin 2.14 can run it).
- `occarb/step9/run_check.sh`: native checks plus one ZSim run per model.
- Runs use `env OMP_NUM_THREADS=<cores> OMP_WAIT_POLICY=ACTIVE`.
- Undo: delete `occarb/workloads/fltrain/` and `occarb/step9/`.

### Step 10: experiment sweep (`occarb/step10/`)
- `run_one.sh EXP MODEL POLICY LINK RHO BUF LO HI REP`: builds one run directory under `occarb/results/<EXP>/`
  from `templates/template_occarb.cfg` and `ramulator-configs/DDR4-occarb.cfg` (via `lib.sh`: `gen_cfg`,
  `ram_policy`, `ram_set`, `nic_set`), runs 4-core ZSim with fltrain (iters=1, warmup=1) and writes `DONE`.
  At rho = 0 the NIC is disabled (this gives the T_alone baseline).
- `sweep.sh jobs|run|status`:
  - E1: rho in {0.25, 0.5, 0.75, 1} at 10 GbE, 256 kB, all 5 policies, plus a rho = 0 baseline.
  - E2: link rate 1 and 25 GbE.
  - E3: buffer size 32, 64 and 1024 kB.
  - E4: 6 OCCARB threshold pairs.
  - All of E1–E4: 4 models × 3 repeats. Restartable: finished runs are skipped.
- `collect.sh`: one CSV row per run, written to `occarb/results/results.csv`. Columns: cycles, DRAM stats,
  `nic*` stats, `occarb_*_cycles_0`, `occarb_transitions_0`, `bliss_blacklistings_0`.
- Undo: delete `occarb/step10/` and `occarb/results/`.

### Step 11: analysis (`occarb/step11/analyze.sh`, bash + awk only)
- S = cycles / T_alone(model), where T_alone is the mean of the E1 rho = 0 runs. Mean, min and max over repeats.
- Loss = rx_dropped / rx_arrived.
- Underruns = tx_underruns / (tx_sent + tx_underruns).
- URGENT % = urgent / (relaxed + neutral + urgent) cycles.
- Writes `occarb/results/analysis/`: `agg.csv`, `summary.txt`, `paper_numbers.txt`, `fig2_<model>.dat`,
  `fig2.tex` and `fig2.svg`.
- The paper reports time normalised to FR-FCFS (paper Rev. 8): the ratio of the geometric-mean S values for the
  same configuration. This equals the geometric mean of the per-workload ratios, because T_alone cancels out.

### Step 12: DMA-queue proxy policy name (`occarb/step10/run_one.sh`, 2 edits)
- Policy `OCCARB_DMAQ` = `src_policy = OCCARB` plus `occarb_source = dmaq`. The `occarb_source` option already
  existed in Controller.h (Step 7, unit test 7c).
- Line 13: `if [ "$POL" = OCCARB_DMAQ ]; then ram_policy "$D" OCCARB; ram_set "$D" occarb_source dmaq; else ram_policy "$D" "$POL"; fi`
- Line 14: the threshold settings apply to both `OCCARB` and `OCCARB_DMAQ` (`[ "${POL%_DMAQ}" = OCCARB ]`).
- E5 = 4 models × 3 repeats at 10 GbE, rho = 1, 256 kB. Results are in PROGRESS.md, Step 12.
- Simulator behaviour changed? No. The change is only in a run script.
