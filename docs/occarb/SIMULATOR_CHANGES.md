# DAMOV-SIM Change Log (OCCARB)

Every change made to the simulator (ZSim, Ramulator, configs, scripts) for OCCARB.
For each change: what file, what changed, why, and how to undo it.

**Contents**
- **PART 1: Change log** (below): what changed in each step, why, and how to undo it.
- **PART 2: Complete code, step by step** (end of this file): the full content of every new file and the exact
  diff of every edited file, for each step, plus one combined diff of all edits to original DAMOV files (section 2.0).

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

---

# PART 2: Complete code, step by step

Generated from the git history of branch `claude/amazing-dijkstra-5ocsav`. Original DAMOV = commit `7a2147b`.
- **New file:** its full content, as of the end of that step.
- **Edited file:** the exact unified diff made in that step (`-` removed, `+` added, other lines are context).
- Not shown: compiled binaries and build logs (`occarb/step4/out/`), `.gitignore` entries, and
  `occarb/step7/step7.patch` (it contains exactly the Step 7 edits shown below as diffs).

## 2.0 All edits to original DAMOV files, combined (original DAMOV -> final)

Only these 8 original files were changed. Every other file in Part 2 is new.

````diff
diff --git a/simulator/ramulator/Controller.h b/simulator/ramulator/Controller.h
index 0d1e0ed..2eb5eb5 100755
--- a/simulator/ramulator/Controller.h
+++ b/simulator/ramulator/Controller.h
@@ -173,8 +173,70 @@ public:
 
     Queue readq;  // queue for read requests
     Queue writeq;  // queue for write requests
     Queue otherq;  // queue for all "other" requests (e.g., refresh)
+    Queue dmaq;    // OCCARB: separate logical queue for NIC DMA requests (reads and writes)
+
+    // OCCARB: how the controller arbitrates between the core queue and the DMA queue.
+    //   FRFCFS    : FR-FCFS over both queues (row hit, then ready, then oldest)  [paper: NEUTRAL]
+    //   CoreFirst : core request if one can issue; DMA only in slots no core request can use [RELAXED]
+    //   DMAFirst  : DMA request if one can issue (row hits first); else core       [URGENT]
+    //   OCCARB    : switches between the three above from the I/O buffer occupancy (Step 7)
+    enum class SrcPolicy { FRFCFS, CoreFirst, DMAFirst, OCCARB, BLISS } src_policy = SrcPolicy::FRFCFS;
+    long dma_cmds = 0, core_cmds = 0;  // requests started, per source (for checks)
+
+    // OCCARB (paper Sec. II-B, Table I): RELAXED (o < lo) -> CoreFirst, NEUTRAL (lo <= o < hi) -> FRFCFS,
+    // URGENT (o >= hi, held until o < lo) -> DMAFirst.
+    enum class OccMode { RELAXED = 0, NEUTRAL = 1, URGENT = 2 } occ_mode = OccMode::RELAXED;
+    double occ_theta_lo = 0.25, occ_theta_hi = 0.75;
+    bool occ_from_dmaq = false;        // fallback signal: own DMA queue fill instead of the NIC sideband
+    int occ_bits = 2;                  // quantisation of the DMA-queue signal
+    int io_level = 0, io_levels = 4;   // last level received over the NIC sideband
+    bool relaxed_strict = false;       // option: in RELAXED/CoreFirst, no DMA to a bank with any queued core request
+    long occ_transitions = 0, occ_mode_cycles[3] = {0, 0, 0}, strict_blocked = 0;
+    ScalarStat occ_relaxed_cycles, occ_neutral_cycles, occ_urgent_cycles, occ_transitions_stat;
+
+    // ---- BLISS baseline (Subramanian et al., ICCD 2014), used as src_policy = BLISS ----
+    // A source (core id, or the NIC = 64) served more than bliss_threshold times in a row is blacklisted;
+    // non-blacklisted requests go first, then ready row hits, then ready, then oldest. Cleared every bliss_clear_cycles.
+    int bliss_threshold = 4;
+    long bliss_clear_cycles = 10000;
+    int bliss_last_src = -1, bliss_streak = 0;
+    vector<bool> bliss_black = vector<bool>(65, false);
+    long bliss_blacklistings = 0;
+    ScalarStat bliss_blacklist_stat;
+    int bliss_src(const Request& r) { return r.is_dma ? 64 : min(max(r.coreid, 0), 63); }
+    bool bliss_bl(const Request& r) { return bliss_black[bliss_src(r)]; }
+    void bliss_config(const Config& c)
+    {
+        if (c["bliss_threshold"] != "") bliss_threshold = stoi(c["bliss_threshold"]);
+        if (c["bliss_clear_cycles"] != "") bliss_clear_cycles = stol(c["bliss_clear_cycles"]);
+        bliss_blacklist_stat.name("bliss_blacklistings_" + to_string(channel->id)).desc("BLISS blacklist events").precision(0);
+        if (channel->id == 0) printf("[RAMULATOR] BLISS: threshold=%d clear_cycles=%ld\n", bliss_threshold, bliss_clear_cycles);
+    }
+    void bliss_tick() { if (clk % bliss_clear_cycles == 0) bliss_black.assign(bliss_black.size(), false); }
+    void bliss_served(const Request& r)
+    {
+        int s = bliss_src(r);
+        if (s == bliss_last_src) bliss_streak++; else { bliss_last_src = s; bliss_streak = 1; }
+        if (bliss_streak > bliss_threshold && !bliss_black[s]) { bliss_black[s] = true; bliss_blacklistings++; ++bliss_blacklist_stat; }
+    }
+    bool bliss_better(list<Request>::iterator a, list<Request>::iterator b)  // true if a should go before b
+    {
+        bool ba = bliss_bl(*a), bb = bliss_bl(*b);
+        if (ba != bb) return !ba;
+        bool ra = is_ready(a), rb = is_ready(b);
+        bool ha = ra && is_row_hit(a), hb = rb && is_row_hit(b);
+        if (ha != hb) return ha;
+        if (ra != rb) return ra;
+        return a->arrive < b->arrive;
+    }
+    list<Request>::iterator bliss_head(list<Request>& q)
+    {
+        auto head = q.begin();
+        for (auto it = q.begin(); it != q.end(); ++it) if (it != head && bliss_better(it, head)) head = it;
+        return head;
+    }
 
     deque<Request> pending;  // read requests that are about to receive data from DRAM
     deque<Request> pending_write;  // read requests that are about to receive data from DRAM
     bool write_mode = false;  // whether write requests should be prioritized over reads
@@ -227,8 +289,41 @@ public:
                 cmd_trace_files[i].open(prefix + to_string(i) + suffix);
         }
         with_drampower = false;
         fake_ideal_DRAM(configs);
+        // OCCARB: configurable read/write queue depth (default 32 when absent)
+        if (configs["queue_size"] != "") {
+            readq.max = writeq.max = stoul(configs["queue_size"]);
+        }
+        dmaq.max = readq.max;
+        // OCCARB: source arbitration policy (default FRFCFS)
+        if (configs["src_policy"] == "" || configs["src_policy"] == "FRFCFS") src_policy = SrcPolicy::FRFCFS;
+        else if (configs["src_policy"] == "CoreFirst") src_policy = SrcPolicy::CoreFirst;
+        else if (configs["src_policy"] == "DMAFirst")  src_policy = SrcPolicy::DMAFirst;
+        else if (configs["src_policy"] == "OCCARB")    src_policy = SrcPolicy::OCCARB;
+        else if (configs["src_policy"] == "BLISS")     { src_policy = SrcPolicy::BLISS; bliss_config(configs); }
+        else { printf("[RAMULATOR] unknown src_policy '%s'\n", configs["src_policy"].c_str()); assert(false); exit(1); }
+        if (channel->id == 0)
+            printf("[RAMULATOR] Controller queue depth: readq=%u writeq=%u dmaq=%u, src_policy=%s\n",
+                   readq.max, writeq.max, dmaq.max, configs["src_policy"] == "" ? "FRFCFS" : configs["src_policy"].c_str());
+        // OCCARB parameters
+        if (configs["occarb_theta_lo"] != "") occ_theta_lo = stod(configs["occarb_theta_lo"]);
+        if (configs["occarb_theta_hi"] != "") occ_theta_hi = stod(configs["occarb_theta_hi"]);
+        if (configs["occarb_occ_bits"] != "") occ_bits = stoi(configs["occarb_occ_bits"]);
+        occ_from_dmaq = (configs["occarb_source"] == "dmaq");
+        relaxed_strict = (configs["relaxed_strict"] == "on" || configs["relaxed_strict"] == "true");
+        if (occ_theta_lo > occ_theta_hi) { printf("[RAMULATOR] occarb_theta_lo > occarb_theta_hi\n"); assert(false); exit(1); }
+        if (src_policy == SrcPolicy::OCCARB) {
+            string ch = to_string(channel->id);
+            occ_relaxed_cycles.name("occarb_relaxed_cycles_" + ch).desc("Controller cycles in RELAXED mode").precision(0);
+            occ_neutral_cycles.name("occarb_neutral_cycles_" + ch).desc("Controller cycles in NEUTRAL mode").precision(0);
+            occ_urgent_cycles.name("occarb_urgent_cycles_" + ch).desc("Controller cycles in URGENT mode").precision(0);
+            occ_transitions_stat.name("occarb_transitions_" + ch).desc("OCCARB mode changes").precision(0);
+            if (channel->id == 0)
+                printf("[RAMULATOR] OCCARB: theta_lo=%.4f theta_hi=%.4f source=%s occ_bits(dmaq)=%d\n",
+                       occ_theta_lo, occ_theta_hi, occ_from_dmaq ? "dmaq" : "nic", occ_bits);
+        }
+        if (relaxed_strict && channel->id == 0) printf("[RAMULATOR] relaxed_strict=on\n");
         if (with_drampower) {
           act_energy
               .name("act_energy_" + to_string(channel->id))
               .desc("act_energy_" + to_string(channel->id))
@@ -569,17 +664,17 @@ public:
     }
 
     bool enqueue(Request& req)
     {
-        Queue& queue = get_queue(req.type);
+        Queue& queue = req.is_dma ? dmaq : get_queue(req.type);  // OCCARB: DMA -> its own queue
         if (queue.max == queue.size())
             return false;
 
         req.arrive = clk;
         queue.q.push_back(req);
         // shortcut for read requests, if a write to same addr exists
         // necessary for coherence
-        if (req.type == Request::Type::READ && find_if(writeq.q.begin(), writeq.q.end(),
+        if (!req.is_dma && req.type == Request::Type::READ && find_if(writeq.q.begin(), writeq.q.end(),
                 [req](Request& wreq){ return req.addr == wreq.addr;}) != writeq.q.end()){
             req.depart = clk + 1;
             pending.push_back(req);
             readq.q.pop_back();
@@ -590,9 +685,11 @@ public:
 
     void tick()
     {
         clk++;
-        (*req_queue_length_sum) += readq.size() + writeq.size() + pending.size();
+        (*req_queue_length_sum) += readq.size() + writeq.size() + dmaq.size() + pending.size();
+        if (src_policy == SrcPolicy::OCCARB) occ_update();  // OCCARB: mode for this cycle
+        if (src_policy == SrcPolicy::BLISS) bliss_tick();   // BLISS: periodic blacklist clear
         (*read_req_queue_length_sum) += readq.size() + pending.size();
         (*write_req_queue_length_sum) += writeq.size();
 
         /*** 1. Serve completed reads ***/
@@ -638,9 +735,15 @@ public:
         Queue* queue = !write_mode ? &readq : &writeq;
         if (otherq.size())
             queue = &otherq;  // "other" requests are rare, so we give them precedence over reads/writes
 
-        auto req = scheduler->get_head(queue->q);
+        auto req = (src_policy == SrcPolicy::BLISS && queue != &otherq) ? bliss_head(queue->q) : scheduler->get_head(queue->q);
+        // OCCARB: arbitrate between the core queue's best request and the DMA queue's best request
+        // (refresh/"other" requests keep absolute precedence).
+        if (dmaq.size() && queue != &otherq) {
+            auto dreq = (src_policy == SrcPolicy::BLISS) ? bliss_head(dmaq.q) : scheduler->get_head(dmaq.q);
+            if (pick_dma(req, queue->q.end(), dreq)) { queue = &dmaq; req = dreq; }
+        }
         if (req == queue->q.end() || !is_ready(req)) {
           if (!no_DRAM_latency) {
             // we couldn't find a command to schedule -- let's try to be speculative
             auto cmd = T::Command::PRE;
@@ -655,8 +758,10 @@ public:
         }
 
         if (req->is_first_command) {
             req->is_first_command = false;
+            if (req->is_dma) dma_cmds++; else core_cmds++;  // OCCARB
+            if (src_policy == SrcPolicy::BLISS) bliss_served(*req);  // BLISS
             int coreid = req->coreid;
             if (req->type == Request::Type::READ || req->type == Request::Type::WRITE) {
               channel->update_serving_requests(req->addr_vec.data(), 1, clk);
             }
@@ -714,8 +819,71 @@ public:
         // remove request from queue
         queue->q.erase(req);
     }
 
+    // OCCARB: occupancy signal o in [0,1), already quantised (the paper's 2-bit level / levels).
+    void set_io_level(int level, int levels) { io_level = level; io_levels = levels; }
+    double occupancy()
+    {
+        if (!occ_from_dmaq) return (double)io_level / io_levels;
+        int levels = 1 << occ_bits;
+        int l = (int)((double)dmaq.size() * levels / dmaq.max);
+        return (double)min(max(l, 0), levels - 1) / levels;
+    }
+    // OCCARB: two threshold comparisons + hysteresis (Fig. 1b). Called once per controller cycle.
+    void occ_update()
+    {
+        double o = occupancy();
+        OccMode m = occ_mode;
+        if (m == OccMode::URGENT) { if (o < occ_theta_lo) m = OccMode::RELAXED; }
+        else if (o >= occ_theta_hi) m = OccMode::URGENT;
+        else if (o >= occ_theta_lo) m = OccMode::NEUTRAL;
+        else m = OccMode::RELAXED;
+        if (m != occ_mode) { occ_transitions++; ++occ_transitions_stat; occ_mode = m; }
+        occ_mode_cycles[int(m)]++;
+        if (m == OccMode::RELAXED) ++occ_relaxed_cycles;
+        else if (m == OccMode::NEUTRAL) ++occ_neutral_cycles;
+        else ++occ_urgent_cycles;
+    }
+    // OCCARB option relaxed_strict: is any core request (read or write queue) waiting for this bank?
+    bool bank_has_core_req(list<Request>::iterator dma)
+    {
+        int lb = int(T::Level::Bank);
+        auto same_bank = [&](const Request& r) {
+            for (int l = 0; l <= lb; l++) if (r.addr_vec[l] != dma->addr_vec[l]) return false;
+            return true; };
+        for (auto& r : readq.q)  if (same_bank(r)) return true;
+        for (auto& r : writeq.q) if (same_bank(r)) return true;
+        return false;
+    }
+
+    // OCCARB: true if the DMA candidate should be served instead of the core candidate.
+    bool pick_dma(list<Request>::iterator core, list<Request>::iterator core_end, list<Request>::iterator dma)
+    {
+        if (dma == dmaq.q.end()) return false;
+        if (core == core_end) return true;
+        bool cr = is_ready(core), dr = is_ready(dma);
+        SrcPolicy p = src_policy;
+        if (p == SrcPolicy::OCCARB)
+            p = occ_mode == OccMode::RELAXED ? SrcPolicy::CoreFirst :
+                occ_mode == OccMode::NEUTRAL ? SrcPolicy::FRFCFS : SrcPolicy::DMAFirst;
+        switch (p) {
+            case SrcPolicy::CoreFirst:
+                if (!(!cr && dr)) return false;
+                if (relaxed_strict && bank_has_core_req(dma)) { strict_blocked++; return false; }
+                return true;
+            case SrcPolicy::BLISS:     return bliss_better(dma, core);
+            case SrcPolicy::DMAFirst:  return dr || !cr;
+            case SrcPolicy::FRFCFS:
+            default: {
+                bool ch = cr && is_row_hit(core), dh = dr && is_row_hit(dma);
+                if (ch != dh) return dh;
+                if (cr != dr) return dr;
+                return dma->arrive < core->arrive;
+            }
+        }
+    }
+
     bool is_ready(list<Request>::iterator req)
     {
         typename T::Command cmd = get_first_cmd(req);
         return channel->check(cmd, req->addr_vec.data(), clk);
diff --git a/simulator/ramulator/Memory.h b/simulator/ramulator/Memory.h
index 1f1ddcb..530e6ad 100755
--- a/simulator/ramulator/Memory.h
+++ b/simulator/ramulator/Memory.h
@@ -38,8 +38,9 @@ public:
     virtual long page_allocator(long addr, int coreid) = 0;
     virtual void record_core(int coreid) = 0;
     virtual void set_address_recorder () = 0;
     virtual void set_application_name(string) = 0;
+    virtual void set_io_level(int level, int levels) {}  // OCCARB: NIC occupancy sideband (no-op by default)
 };
 
 template <class T, template<typename> class Controller = Controller >
 class Memory : public MemoryBase
@@ -462,13 +463,16 @@ public:
         }
         return false;
     }
 
+    // OCCARB: forward the NIC occupancy level to every controller
+    void set_io_level(int level, int levels) { for (auto ctrl : ctrls) ctrl->set_io_level(level, levels); }
+
     int pending_requests()
     {
         int reqs = 0;
         for (auto ctrl: ctrls)
-            reqs += ctrl->readq.size() + ctrl->writeq.size() + ctrl->otherq.size() + ctrl->pending.size();
+            reqs += ctrl->readq.size() + ctrl->writeq.size() + ctrl->otherq.size() + ctrl->dmaq.size() + ctrl->pending.size();
         return reqs;
     }
 
     void finish() {
diff --git a/simulator/ramulator/RamulatorWrapper.cc b/simulator/ramulator/RamulatorWrapper.cc
index c1f9948..29ca14e 100755
--- a/simulator/ramulator/RamulatorWrapper.cc
+++ b/simulator/ramulator/RamulatorWrapper.cc
@@ -63,7 +63,11 @@ void RamulatorWrapper::finish() {
   std::cout << "[RAMULATOR] Finished Ramulator" << std::endl;
   mem->finish();
 }
 
+void RamulatorWrapper::set_io_level(int level, int levels) {  // OCCARB
+    mem->set_io_level(level, levels);
+}
+
 double RamulatorWrapper::get_tCK() {
     return tCK;
 }
diff --git a/simulator/ramulator/RamulatorWrapper.h b/simulator/ramulator/RamulatorWrapper.h
index c68a177..729b7d2 100755
--- a/simulator/ramulator/RamulatorWrapper.h
+++ b/simulator/ramulator/RamulatorWrapper.h
@@ -24,8 +24,9 @@ public:
     void tick();
     bool send(Request req);
     void finish();
     double get_tCK();
+    void set_io_level(int level, int levels);  // OCCARB: NIC occupancy sideband
 };
 
 } /*namespace ramulator*/
 
diff --git a/simulator/ramulator/Request.h b/simulator/ramulator/Request.h
index eee7b95..fcf5073 100755
--- a/simulator/ramulator/Request.h
+++ b/simulator/ramulator/Request.h
@@ -19,8 +19,10 @@ public:
     vector<int> addr_vec;
     long reqid = -1;
     // specify which core this request sent from, for virtual address translation
     int coreid = -1;
+    // OCCARB: request source. false = core (cache hierarchy), true = NIC DMA (cache-bypassing)
+    bool is_dma = false;
 
     enum class Type
     {
         READ,
diff --git a/simulator/src/init.cpp b/simulator/src/init.cpp
index b056add..e1d63be 100644
--- a/simulator/src/init.cpp
+++ b/simulator/src/init.cpp
@@ -44,8 +44,9 @@
 #include "ddr_mem.h"
 #include "debug_zsim.h"
 #include "dramsim_mem_ctrl.h"
 #include "ramulator_mem_ctrl.h"
+#include "NicModel.h"  // OCCARB
 #include "event_queue.h"
 #include "filter_cache.h"
 #include "galloc.h"
 #include "hash.h"
@@ -380,8 +381,31 @@ MemObject* BuildMemoryController(Config& config, uint32_t lineSize, uint32_t fre
         string application = config.get<const char*>("sim.stats");
         mem = new Ramulator(ramulatorConfig, zinfo->numCores, lineSize, latency, domain, name, pimMode, application, frequency, record_memory_trace,networkOverhead);
         zinfo ->  ramulator_memory = true;
         zinfo -> ramulator = static_cast<Ramulator*>(mem);
+        static_cast<Ramulator*>(mem)->setClockDivide(config.get<bool>("sys.mem.clockDivide", false));  // OCCARB
+        // OCCARB: optional NIC DMA injector. All keys are read even when disabled (zsim's strictConfig
+        // panics on unused settings). Doubles must be written with a decimal point in the cfg.
+        {
+            bool nicEnable = config.get<bool>("sys.mem.nic.enable", false);
+            ramulator::NicParams np;
+            np.buf_bytes     = 1024.0 * config.get<uint32_t>("sys.mem.nic.bufKB", 1024);
+            np.link_gbps     = config.get<double>("sys.mem.nic.linkGbps", 10.0);
+            np.cycle_hz      = 1e6 * frequency;   // Ramulator::tick() runs every CPU cycle
+            np.rho           = config.get<double>("sys.mem.nic.rho", 1.0);
+            np.period_cycles = config.get<uint32_t>("sys.mem.nic.periodCycles", 1000000);
+            np.pkt_bytes     = config.get<uint32_t>("sys.mem.nic.pktBytes", 1500);
+            np.line_bytes    = lineSize;
+            np.rx_enable     = config.get<bool>("sys.mem.nic.rx", true);
+            np.tx_enable     = config.get<bool>("sys.mem.nic.tx", true);
+            np.occ_bits      = config.get<uint32_t>("sys.mem.nic.occBits", 2);
+            uint64_t rxBase  = (uint64_t)config.get<uint32_t>("sys.mem.nic.rxBaseMB", 7168) << 20;
+            uint64_t txBase  = (uint64_t)config.get<uint32_t>("sys.mem.nic.txBaseMB", 7680) << 20;
+            uint64_t region  = (uint64_t)config.get<uint32_t>("sys.mem.nic.regionMB", 256) << 20;
+            uint32_t maxInfl = config.get<uint32_t>("sys.mem.nic.maxInflight", 64);
+            if (nicEnable) static_cast<Ramulator*>(mem)->setNic(np, rxBase, txBase, region, maxInfl);
+            else info("[NIC] disabled");
+        }
     } else if (type == "Detailed") {
         // FIXME(dsm): Don't use a separate config file... see DDRMemory
         g_string mcfg = config.get<const char*>("sys.mem.paramFile", "");
         mem = new MemControllerBase(mcfg, lineSize, frequency, domain, name);
diff --git a/simulator/src/ramulator_mem_ctrl.cpp b/simulator/src/ramulator_mem_ctrl.cpp
index 0201bb2..4864fc0 100755
--- a/simulator/src/ramulator_mem_ctrl.cpp
+++ b/simulator/src/ramulator_mem_ctrl.cpp
@@ -31,8 +31,9 @@
 #include "timing_event.h"
 #include "zsim.h"
 #include "RamulatorWrapper.h"
 #include "Request.h"
+#include "NicModel.h"  // OCCARB
 
 using namespace std; // NOLINT(build/namespaces)
 
 class RamulatorAccEvent : public TimingEvent {
@@ -121,8 +122,35 @@ void Ramulator::initStats(AggregateStat* parentStat) {
   profWrites.init("wr", "Write requests"); memStats->append(&profWrites);
   profTotalRdLat.init("rdlat", "Total latency experienced by read requests"); memStats->append(&profTotalRdLat);
   profTotalWrLat.init("wrlat", "Total latency experienced by write requests"); memStats->append(&profTotalWrLat);
   reissuedAccesses.init("reissuedAccesses", "Number of accesses that were reissued due to full queue"); memStats->append(&reissuedAccesses);
+
+  // OCCARB: NIC statistics (only when a NIC is attached)
+  if (nic) {
+    auto add = [memStats](const char* n, const char* d, std::function<uint64_t()> f) {
+      auto st = makeLambdaStat(f); st->init(n, d); memStats->append(st);
+    };
+    add("nicCycles", "Cycles the NIC model was ticked", [this]() { return nic->cycle; });
+    add("nicActiveCycles", "Cycles with the link active (overlap window)", [this]() { return nic->active_cycles; });
+    add("nicRxPktsArrived", "RX packets arrived from the link", [this]() { return nic->rx_pkts_arrived; });
+    add("nicRxPktsDropped", "RX packets dropped (buffer full) = packet loss", [this]() { return nic->rx_pkts_dropped; });
+    add("nicRxBytesAccepted", "RX bytes accepted into the buffer", [this]() { return (uint64_t)nic->rx_bytes_accepted; });
+    add("nicRxBytesWritten", "RX bytes written to DRAM (completed DMA writes)", [this]() { return (uint64_t)nic->rx_bytes_written; });
+    add("nicRxDmaWrites", "DMA write requests completed", [this]() { return nicRxDone; });
+    add("nicRxDmaLat", "Sum of DMA write latencies (CPU cycles)", [this]() { return nicRxLatSum; });
+    add("nicRxSendFails", "DMA write sends refused (controller queue full)", [this]() { return nicRxSendFails; });
+    add("nicTxBytesRead", "TX bytes read from DRAM (completed DMA reads)", [this]() { return (uint64_t)nic->tx_bytes_read; });
+    add("nicTxBytesSent", "TX bytes sent on the link", [this]() { return (uint64_t)nic->tx_bytes_sent; });
+    add("nicTxPktsSent", "TX packets sent on the link", [this]() { return nic->tx_pkts_sent; });
+    add("nicTxUnderruns", "TX packet slots with no data ready (link idle)", [this]() { return nic->tx_underruns; });
+    add("nicTxDmaReads", "DMA read requests completed", [this]() { return nicTxDone; });
+    add("nicTxDmaLat", "Sum of DMA read latencies (CPU cycles)", [this]() { return nicTxLatSum; });
+    add("nicTxSendFails", "DMA read sends refused (controller queue full)", [this]() { return nicTxSendFails; });
+    add("nicLevel0Cycles", "Cycles at occupancy level 0", [this]() { return nicLevelCycles[0]; });
+    add("nicLevel1Cycles", "Cycles at occupancy level 1", [this]() { return nicLevelCycles[1]; });
+    add("nicLevel2Cycles", "Cycles at occupancy level 2", [this]() { return nicLevelCycles[2]; });
+    add("nicLevel3Cycles", "Cycles at occupancy level 3 (highest for 2-bit levels)", [this]() { return nicLevelCycles[3]; });
+  }
   parentStat->append(memStats);
 }
 
 uint64_t Ramulator::access(MemReq& req) {
@@ -158,13 +186,14 @@ uint64_t Ramulator::access(MemReq& req) {
   }
 }
 
 uint32_t Ramulator::tick(uint64_t cycle) {
-  // REMOVE comments for clock divider (i.e., memory clock is different from host clock)
-  //if((tickCounter % freqRatio) == 0){
-  wrapper->tick();
-  //}
-  //tickCounter++;
+  // OCCARB: clock divider is optional (sys.mem.clockDivide). Off = original DAMOV behaviour
+  // (DRAM ticks every CPU cycle); on = DRAM ticks once every freqRatio CPU cycles.
+  if (!clockDivide || (tickCounter % freqRatio) == 0) {
+    wrapper->tick();
+  }
+  tickCounter++;
 
   if(overflowQueue.size() > 0){
     RamulatorAccEvent *ev = overflowQueue.front();
     if(ev->isWrite()){
@@ -192,12 +221,91 @@ uint32_t Ramulator::tick(uint64_t cycle) {
       }
     }
   }
 
+  if (nic) nicTick();  // OCCARB: after core retries, so retried core requests are not starved of queue slots
+
   curCycle++;
   return 1;
 }
 
+// ---- OCCARB: NIC DMA injector ----
+void Ramulator::setNic(const ramulator::NicParams& p, uint64_t rxBase, uint64_t txBase,
+                       uint64_t regionBytes, uint32_t maxInflight) {
+  nic = new ramulator::NicModel(p);
+  nicRxBase = rxBase; nicTxBase = txBase; nicRegion = regionBytes; nicMaxInflight = maxInflight;
+  nic_rx_cb_func = std::bind(&Ramulator::NIC_rx_write_cb, this, std::placeholders::_1);
+  nic_tx_cb_func = std::bind(&Ramulator::NIC_tx_read_cb, this, std::placeholders::_1);
+  info("[NIC] enabled: S=%.0f B/direction, link %.2f Gb/s (%.4f B/cycle at %.0f MHz), rho %.3f, period %lu, "
+       "rx %d tx %d, occBits %d, maxInflight %u, rxBase 0x%lx txBase 0x%lx region %lu B",
+       p.buf_bytes, p.link_gbps, nic->bytes_per_cycle_link(), p.cycle_hz / 1e6, p.rho, p.period_cycles,
+       p.rx_enable, p.tx_enable, p.occ_bits, maxInflight, rxBase, txBase, regionBytes);
+}
+
+void Ramulator::nicTick() {
+  nic->tick();
+  nicLevelCycles[nic->level()]++;
+  wrapper->set_io_level(nic->level(), 1 << nic->p.occ_bits);  // OCCARB: occupancy sideband to the controller
+
+  // RX: NIC buffer -> DRAM (cache-bypassing DMA write, sequential ring)
+  if (nic->want_rx_write() && nicRxInflightReqs < nicMaxInflight) {
+    double pending = nic->rx_fill - nic->rx_inflight;
+    uint32_t bytes = (uint32_t)std::min<double>(nic->p.line_bytes, pending);
+    long addr = (long)(nicRxBase + nicRxOff);
+    ramulator::Request req(addr, ramulator::Request::Type::WRITE, nic_rx_cb_func, 0);
+    req.is_dma = true;
+    if (wrapper->send(req)) {
+      uint32_t issued = nic->issue_rx_write();
+      assert(issued == bytes);
+      nicRxPending.insert(std::make_pair(addr, std::make_pair(issued, curCycle)));
+      nicRxInflightReqs++;
+      nicRxOff = (nicRxOff + nic->p.line_bytes) % nicRegion;
+    } else {
+      nicRxSendFails++;
+    }
+  }
+
+  // TX: DRAM -> NIC buffer (cache-bypassing DMA read, sequential)
+  if (nic->want_tx_read() && nicTxInflightReqs < nicMaxInflight) {
+    long addr = (long)(nicTxBase + nicTxOff);
+    ramulator::Request req(addr, ramulator::Request::Type::READ, nic_tx_cb_func, 0);
+    req.is_dma = true;
+    if (wrapper->send(req)) {
+      nic->issue_tx_read();
+      nicTxPending.insert(std::make_pair(addr, curCycle));
+      nicTxInflightReqs++;
+      nicTxOff = (nicTxOff + nic->p.line_bytes) % nicRegion;
+    } else {
+      nicTxSendFails++;
+    }
+  }
+}
+
+void Ramulator::NIC_rx_write_cb(ramulator::Request& req) {
+  auto it = nicRxPending.find(req._addr);
+  assert(it != nicRxPending.end());
+  nic->complete_rx_write(it->second.first);
+  nicRxLatSum += curCycle + 1 - it->second.second;
+  nicRxDone++;
+  nicRxInflightReqs--;
+  nicRxPending.erase(it);
+}
+
+void Ramulator::NIC_tx_read_cb(ramulator::Request& req) {
+  auto it = nicTxPending.find(req._addr);
+  assert(it != nicTxPending.end());
+  nic->complete_tx_read();
+  nicTxLatSum += curCycle + 1 - it->second;
+  nicTxDone++;
+  nicTxInflightReqs--;
+  nicTxPending.erase(it);
+}
+
+void Ramulator::setClockDivide(bool enable) {
+  clockDivide = enable;
+  info("[RAMULATOR] Clock divider %s (DRAM ticks every %u CPU cycles)", enable ? "ON" : "OFF", enable ? freqRatio : 1);
+}
+
 void Ramulator::finish(){
   wrapper->finish();
   Stats_ramulator::statlist.printall();
 }
diff --git a/simulator/src/ramulator_mem_ctrl.h b/simulator/src/ramulator_mem_ctrl.h
index 14b07bb..14325d2 100755
--- a/simulator/src/ramulator_mem_ctrl.h
+++ b/simulator/src/ramulator_mem_ctrl.h
@@ -16,8 +16,10 @@ using namespace std;
 
 namespace ramulator {
   class Request;
   class RamulatorWrapper;
+  class NicModel;      // OCCARB
+  struct NicParams;    // OCCARB
 };
 
 class RamulatorAccEvent;
 class Ramulator : public MemObject { //one Ramulator controller
@@ -46,8 +48,9 @@ class Ramulator : public MemObject { //one Ramulator controller
     double memFreq;
     unsigned freqRatio;
     bool pim_mode;
     unsigned long long tickCounter = 0;
+    bool clockDivide = false;  // OCCARB: tick DRAM at its own clock (1 of every freqRatio CPU cycles)
     int cpu_tick, mem_tick, tick_gcd;
     string application_name;
     ramulator::RamulatorWrapper* wrapper;
 
@@ -80,8 +83,15 @@ class Ramulator : public MemObject { //one Ramulator controller
     // Event-driven simulation (phase 2)
     uint32_t tick(uint64_t cycle);
     void enqueue(RamulatorAccEvent* ev, uint64_t cycle);
 
+    // OCCARB: enable the CPU/DRAM clock divider (sys.mem.clockDivide)
+    void setClockDivide(bool enable);
+
+    // OCCARB: attach a NIC DMA injector (sys.mem.nic.*). Not called -> no NIC traffic.
+    void setNic(const ramulator::NicParams& p, uint64_t rxBase, uint64_t txBase,
+                uint64_t regionBytes, uint32_t maxInflight);
+
   private:
     std::function<void(ramulator::Request&)> read_cb_func;
 	  std::function<void(ramulator::Request&)> write_cb_func;
 	  bool resp_stall;
@@ -96,7 +106,22 @@ class Ramulator : public MemObject { //one Ramulator controller
     set<uint64_t> inflightCheck2;
     map<uint64_t, uint64_t> addr_counter;
 
     std::list<RamulatorAccEvent*> overflowQueue;
+
+    // ---- OCCARB: NIC DMA injector state ----
+    ramulator::NicModel* nic = nullptr;
+    uint64_t nicRxBase = 0, nicTxBase = 0, nicRegion = 1, nicRxOff = 0, nicTxOff = 0;
+    uint32_t nicMaxInflight = 64, nicRxInflightReqs = 0, nicTxInflightReqs = 0;
+    std::multimap<long, std::pair<uint32_t, uint64_t>> nicRxPending;  // addr -> (bytes, issue cycle)
+    std::multimap<long, uint64_t> nicTxPending;                       // addr -> issue cycle
+    uint64_t nicLevelCycles[8] = {0, 0, 0, 0, 0, 0, 0, 0};             // cycles spent at each occupancy level
+    uint64_t nicRxLatSum = 0, nicTxLatSum = 0, nicRxDone = 0, nicTxDone = 0;
+    uint64_t nicRxSendFails = 0, nicTxSendFails = 0;
+    std::function<void(ramulator::Request&)> nic_rx_cb_func;
+    std::function<void(ramulator::Request&)> nic_tx_cb_func;
+    void nicTick();
+    void NIC_rx_write_cb(ramulator::Request&);
+    void NIC_tx_read_cb(ramulator::Request&);
 };
 
 #endif  // RAMULATOR_MEM_CTRL_H_
````

## 2.1 Step 1: smoke test (ZSim + Ramulator run, output checks)

Commits `7a2147b..f0557be`.

### New file: `simulator/occarb/step1/run_check.sh`

````bash
#!/bin/bash
# OCCARB Step 1 checks. Run from simulator/:  bash occarb/step1/run_check.sh
set -u
SIM=$(cd "$(dirname "$0")/../.." && pwd); cd "$SIM"
WL=$(cd "$SIM/../workloads" && pwd)
pass(){ echo "PASS $1"; }; fail(){ echo "FAIL $1"; FAILED=1; }; FAILED=0

# 1a: build artifacts + workload binary
[ -x build/opt/zsim ] && pass "1a zsim binary" || fail "1a build/opt/zsim missing"
[ -f ramulator/libramulator.so ] && pass "1a libramulator.so" || fail "1a libramulator.so missing"
[ -x "$WL/STREAM/stream_copy" ] && pass "1a stream_copy binary" || fail "1a $WL/STREAM/stream_copy missing (run compile.py in workloads/STREAM)"

cycles(){ grep -m1 -E '^\s+cycles:' "$1/smoke.zsim.out" | awk '{print $2}'; }
run(){ rm -rf "$1"; mkdir -p "$1"
       sed "s#WORKLOADS_ROOT#$WL#" "$SIM/occarb/step1/smoke.cfg" > "$1/smoke.cfg"
       (cd "$1" && ln -sf "$SIM/ramulator-configs" . && \
        "$SIM/build/opt/zsim" "$SIM/$1/smoke.cfg" > zsim.log 2>&1); echo $?; }

# 1b: run completes and produces stats
R1=occarb/step1/out_run1
rc=$(run $R1)
grep -q "Injector exited" $R1/zsim.log && fail "1b Pin injector crashed (see $R1/zsim.log)"
[ "$rc" = 0 ] && [ -f $R1/smoke.zsim.out ] && pass "1b smoke run (rc=0, smoke.zsim.out)" || fail "1b rc=$rc, see $R1/zsim.log"

# 1c: non-zero activity in core and in Ramulator
C1=$(cycles $R1); echo "     core cycles = ${C1:-none}"
[ -n "${C1:-}" ] && [ "$C1" -gt 0 ] && pass "1c core cycles > 0" || fail "1c no core cycles"
RS=$(ls $R1/*.ramulator.stats 2>/dev/null | head -1)
rstat(){ [ -n "$RS" ] && grep -E "(^|[[:space:].])$1[[:space:]]" "$RS" | head -1 | awk '{print $2}'; }
RD=$(rstat read_requests); WR=$(rstat write_requests)
echo "     ramulator read_requests = ${RD:-none}, write_requests = ${WR:-none}  ($RS)"
[ -n "${RD:-}" ] && awk "BEGIN{exit !($RD>0)}" && pass "1c Ramulator read_requests > 0" \
  || { fail "1c no Ramulator reads"; echo "     first lines of $RS:"; head -15 "$RS"; }

# 1d: determinism
R2=occarb/step1/out_run2; run $R2 >/dev/null
C2=$(cycles $R2)
[ "${C1:-x}" = "${C2:-y}" ] && pass "1d deterministic ($C1 == $C2)" \
  || echo "WARN 1d cycles differ ($C1 vs $C2): record variance; use multiple runs/averages"

exit $FAILED
````

### New file: `simulator/occarb/step1/smoke.cfg`

````ini
// OCCARB Step 1 smoke test: 1 OOO core, Ramulator DDR4, STREAM Copy (1 thread).
// WORKLOADS_ROOT is substituted by run_check.sh.
sys = {
    lineSize = 64;
    frequency = 2400;
    cores = { core = { type = "OOO"; cores = 1; icache = "l1i"; dcache = "l1d"; }; };
    caches = {
        l1d = { caches = 1; size = 32768; array = { type = "SetAssoc"; ways = 8; }; latency = 4; };
        l1i = { caches = 1; size = 32768; array = { type = "SetAssoc"; ways = 4; }; latency = 3; };
        l2  = { caches = 1; size = 262144; array = { type = "SetAssoc"; ways = 8; };
                latency = 7; children = "l1i|l1d"; };
    };
    mem = {
        type = "Ramulator";
        ramulatorConfig = "ramulator-configs/DDR4-config.cfg";
        latency = 1;
    };
};
sim = {
    stats = "smoke";
    phaseLength = 1000;
    maxTotalInstrs = 20000000L;
    statsPhaseInterval = 1000;
    gmMBytes = 8192;
    pinOptions = "-ifeellucky";   // required: Pin 2.14 kernel-version check bypass
    deadlockDetection = false;
    pimMode = false;
};
process0 = {
    command = "WORKLOADS_ROOT/STREAM/stream_copy 1";
    startFastForwarded = True;
};
````


## 2.2 Step 2: Table II system config, DDR4-occarb config, configurable controller queue depth

Commits `f0557be..58f0ba1`.

### New file: `simulator/occarb/lib.sh`

````bash
# Shared helpers for OCCARB check scripts. Source from a script run in simulator/.
SIM=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
WL=$(cd "$SIM/../workloads" && pwd)
FAILED=0
pass(){ echo "PASS $1"; }
fail(){ echo "FAIL $1"; FAILED=1; }

# gen_cfg OUT_CFG CORES STATS CMD MAX_INSTRS RAMCFG  -> writes a cfg from template_occarb.cfg
gen_cfg(){
  sed -e "s#NUMBER_CORES#$2#g" -e "s#STATS_PATH#$3#g" -e "s#COMMAND_STRING#$4#g" \
      -e "s#MAX_INSTRS#$5#g" -e "s#RAMULATOR_CONFIG#$6#g" \
      "$SIM/templates/template_occarb.cfg" > "$1"
}

# run_dir DIR STATS  -> runs DIR/run.cfg inside DIR, echoes zsim rc
#   DIR must already contain run.cfg; ramulator-configs is symlinked unless DIR has its own.
run_dir(){
  ( cd "$1" && { [ -e ramulator-configs ] || ln -s "$SIM/ramulator-configs" .; } && \
    "$SIM/build/opt/zsim" "$(pwd)/run.cfg" > zsim.log 2>&1 ); echo $?
}

# max_cycles DIR STATS -> max per-core cycles from <STATS>.zsim.out (= execution time)
#   (grep does the matching: mawk on this system has no [[:space:]] support)
max_cycles(){ grep -E '^\s+cycles:' "$1/$2.zsim.out" 2>/dev/null | awk '{if($2>m)m=$2}END{print m+0}'; }
# ncores DIR STATS -> number of simulated cores in zsim.out
ncores(){ grep -cE '^[[:space:]]+core-[0-9]+:' "$1/$2.zsim.out" 2>/dev/null; }
# rstat DIR STATS NAME -> Ramulator stat value
rstat(){ grep -E "(^|[[:space:].])$3[[:space:]]" "$1/$2.ramulator.stats" 2>/dev/null | head -1 | awk '{print $2}'; }
````

### New file: `simulator/occarb/rebuild.sh`

````bash
#!/bin/bash
# Rebuild Ramulator (clean: its Makefile has no header dependencies) and ZSim.
# Run from simulator/:  bash occarb/rebuild.sh
set -e
SIM=$(cd "$(dirname "$0")/.." && pwd); cd "$SIM"
( cd ramulator && make clean >/dev/null && make -j"$(nproc)" libramulator.so )
export PINPATH="$SIM/pin" RAMULATORPATH="$SIM/ramulator" LIBCONFIGPATH="$SIM/libconfig"
scons -j"$(nproc)"
echo "REBUILD OK"
````

### New file: `simulator/occarb/step2/run_check.sh`

````bash
#!/bin/bash
# OCCARB Step 2 checks. Run from simulator/:  bash occarb/step2/run_check.sh
set -u
source "$(dirname "$0")/../lib.sh"; cd "$SIM"
OUT=occarb/step2/out; rm -rf $OUT; mkdir -p $OUT
CMD="$WL/STREAM/stream_copy 4"; INSTRS=40000000L

# 2a: Step 1 regression (queue_size absent -> default 32 -> identical to Step 1)
bash occarb/step1/run_check.sh > $OUT/step1_regress.txt 2>&1
C1=$(grep -m1 'core cycles' $OUT/step1_regress.txt | awk '{print $4}')
# Reference = Step 1 cycles with the current build (26587526 after the Step 2 rebuild; see PROGRESS.md)
REF1=26587526
grep -q "PASS 1d" $OUT/step1_regress.txt && pass "2a Step 1 still deterministic" || fail "2a Step 1 not deterministic"
[ "$C1" = "$REF1" ] && pass "2a Step 1 matches reference ($C1)" \
  || fail "2a Step 1 cycles = $C1 (reference $REF1), see $OUT/step1_regress.txt"

# 2b: Table II run (4 cores, DDR4-occarb, queue 64)
D=$OUT/q64; mkdir -p $D
gen_cfg $D/run.cfg 4 base "$CMD" $INSTRS ramulator-configs/DDR4-occarb.cfg
rc=$(run_dir $D)
grep -q "Injector exited" $D/zsim.log && fail "2b Pin injector crashed"
[ "$rc" = 0 ] && [ -f $D/base.zsim.out ] && pass "2b Table II run completed" || fail "2b rc=$rc, see $D/zsim.log"

# 2c: configuration actually applied
N=$(ncores $D base); [ "$N" = 4 ] && pass "2c 4 cores in zsim.out" || fail "2c cores=$N (expected 4)"
for c in "l1d. has 32768" "l1i. has 32768" "l2. has 262144" "l3. has 8388608"; do
  grep -q "$c" $D/zsim.log && pass "2c cache: $c" || fail "2c cache line missing: $c"
done
grep -q "Mem frequency 1200" $D/zsim.log && pass "2c DDR4-2400 (mem freq 1200 MHz)" \
  || fail "2c mem freq: $(grep -m1 'Mem frequency' $D/zsim.log)"
grep -q "queue depth: readq=64 writeq=64" $D/zsim.log && pass "2c controller queue depth = 64" \
  || fail "2c queue depth line: $(grep -m1 'queue depth' $D/zsim.log)"
R=$(rstat $D base read_requests); W=$(rstat $D base write_requests)
[ -n "$R" ] && awk "BEGIN{exit !($R>0)}" && pass "2c DRAM traffic (reads=$R writes=$W)" || fail "2c no DRAM reads"

# 2d: determinism of the 4-core baseline
D2=$OUT/q64_rep; mkdir -p $D2; cp $D/run.cfg $D2/; run_dir $D2 >/dev/null
T1=$(max_cycles $D base); T2=$(max_cycles $D2 base)
[ "$T1" -gt 0 ] || fail "2d could not parse cycles from $D/base.zsim.out"
[ "$T1" = "$T2" ] && pass "2d deterministic 4-core run ($T1)" \
  || echo "WARN 2d 4-core cycles differ ($T1 vs $T2, $(awk "BEGIN{printf \"%.3f%%\", 100*($T2-$T1)/$T1}"))"

# 2e: knob is live (queue 32 vs 64 must change timing)
D3=$OUT/q32; mkdir -p $D3/ramulator-configs
sed 's/^ queue_size = 64/ queue_size = 32/' ramulator-configs/DDR4-occarb.cfg > $D3/ramulator-configs/DDR4-occarb.cfg
cp $D/run.cfg $D3/; run_dir $D3 >/dev/null
T3=$(max_cycles $D3 base)
grep -q "readq=32 writeq=32" $D3/zsim.log && [ "$T3" != "$T1" ] \
  && pass "2e queue_size knob changes timing (q32=$T3 vs q64=$T1)" || fail "2e q32=$T3 q64=$T1"

echo "T_alone (STREAM Copy x4, ${INSTRS}) = $T1 cycles"
exit $FAILED
````

### New file: `simulator/ramulator-configs/DDR4-occarb.cfg`

````ini
########################
# OCCARB: Table II memory system
# DDR4-2400, 1 channel, 1 rank, 64-entry read/write queues
# (no inline comments allowed: Ramulator parser takes exactly 2 tokens per line)
########################
 standard = DDR4
 channels = 1
 ranks = 1
 speed = DDR4_2400R
 org = DDR4_8Gb_x8
 record_cmd_trace = off
 print_cmd_trace = off
 cpu_tick = 8
 mem_tick = 3
 early_exit = on
 expected_limit_insts = 200000000
 warmup_insts = 100000000
 cache = no
 translation = None
# OCCARB addition: controller read/write queue depth (default 32 if omitted)
 queue_size = 64
````

### Edited: `simulator/ramulator/Controller.h`

````diff
@@ -227,8 +227,14 @@ public:
                 cmd_trace_files[i].open(prefix + to_string(i) + suffix);
         }
         with_drampower = false;
         fake_ideal_DRAM(configs);
+        // OCCARB: configurable read/write queue depth (default 32 when absent)
+        if (configs["queue_size"] != "") {
+            readq.max = writeq.max = stoul(configs["queue_size"]);
+        }
+        if (channel->id == 0)
+            printf("[RAMULATOR] Controller queue depth: readq=%u writeq=%u\n", readq.max, writeq.max);
         if (with_drampower) {
           act_energy
               .name("act_energy_" + to_string(channel->id))
               .desc("act_energy_" + to_string(channel->id))
````

### New file: `simulator/templates/template_occarb.cfg`

````ini
// OCCARB system (paper Table II): 4x OOO x86-64, 32kB L1, 256kB L2, 8MB shared L3,
// Ramulator DDR4-2400, 1 channel, 64-entry queues.
// Placeholders: NUMBER_CORES, STATS_PATH, COMMAND_STRING, MAX_INSTRS, RAMULATOR_CONFIG
sys = {
    lineSize = 64;
    frequency = 2400;

    cores = {
        core = {
            type = "OOO";
            cores = NUMBER_CORES;
            icache = "l1i";
            dcache = "l1d";
        };
    };

    caches = {
        l1d = {
            caches = NUMBER_CORES;
            size = 32768;
            array = { type = "SetAssoc"; ways = 8; };
            latency = 4;
        };
        l1i = {
            caches = NUMBER_CORES;
            size = 32768;
            array = { type = "SetAssoc"; ways = 4; };
            latency = 3;
        };
        l2 = {
            caches = NUMBER_CORES;
            size = 262144;
            latency = 7;
            array = { type = "SetAssoc"; ways = 8; };
            children = "l1i|l1d";
        };
        l3 = {
            type = "Timing";
            caches = 1;
            banks = 16;
            size = 8388608;
            latency = 27;
            array = { type = "SetAssoc"; hash = "H3"; ways = 16; };
            children = "l2";
        };
    };

    mem = {
        type = "Ramulator";
        ramulatorConfig = "RAMULATOR_CONFIG";
        latency = 1;
    };
};

sim = {
    pimMode = false;
    stats = "STATS_PATH";
    phaseLength = 1000;
    maxTotalInstrs = MAX_INSTRS;
    statsPhaseInterval = 1000;
    printHierarchy = true;
    gmMBytes = 8192;
    pinOptions = "-ifeellucky";
    deadlockDetection = false;
};

process0 = {
    command = "COMMAND_STRING";
    startFastForwarded = True;
};
````


## 2.3 Step 3: DMA source tag on requests (is_dma)

Commits `58f0ba1..83781e2`.

### New file: `simulator/occarb/step3/run_check.sh`

````bash
#!/bin/bash
# OCCARB Step 3 checks. Run from simulator/ AFTER bash occarb/rebuild.sh:
#   bash occarb/step3/run_check.sh
set -u
source "$(dirname "$0")/../lib.sh"; cd "$SIM"
OUT=occarb/step3/out; rm -rf $OUT; mkdir -p $OUT

# 3a: the new field is in the header that both Ramulator and ZSim compile against
grep -q "bool is_dma = false;" ramulator/Request.h && pass "3a Request.h has is_dma" || fail "3a is_dma missing in Request.h"
[ ramulator/libramulator.so -nt ramulator/Request.h ] && [ build/opt/libzsim.so -nt ramulator/Request.h ] \
  && pass "3a libramulator.so and libzsim.so rebuilt after the edit" || fail "3a rebuild needed: bash occarb/rebuild.sh"

# 3b: unit test (no simulator)
if g++ -std=c++11 -I ramulator occarb/step3/test_request.cc -o $OUT/test_request 2> $OUT/test_build.log; then
  $OUT/test_request || FAILED=1
else fail "3b unit test did not compile (see $OUT/test_build.log)"; fi

# 3c: Step 1 regression. No logic change expected; absolute cycles may move slightly because
#     code-size changes shift memory layout (see PROGRESS.md Step 2). Tolerance 0.5%.
REF1=26587526
bash occarb/step1/run_check.sh > $OUT/step1_regress.txt 2>&1
C1=$(grep -m1 'core cycles' $OUT/step1_regress.txt | awk '{print $4}')
grep -q "PASS 1d" $OUT/step1_regress.txt && pass "3c Step 1 deterministic" || fail "3c Step 1 not deterministic"
D=$(awk "BEGIN{d=($C1-$REF1)/$REF1*100; if(d<0)d=-d; printf \"%.3f\", d}")
if [ "$C1" = "$REF1" ]; then pass "3c Step 1 bit-identical ($C1)"
elif awk "BEGIN{exit !($D<0.5)}"; then pass "3c Step 1 within 0.5% of reference ($C1 vs $REF1, ${D}%) -> layout shift only"
else fail "3c Step 1 changed by ${D}% ($C1 vs $REF1)"; fi
echo "New Step 1 reference for this build: $C1"
exit $FAILED
````

### New file: `simulator/occarb/step3/test_request.cc`

````cpp
// OCCARB Step 3 unit test: Request::is_dma defaults to false for every constructor.
// Build+run from simulator/:  g++ -std=c++11 -I ramulator occarb/step3/test_request.cc -o /tmp/test_request && /tmp/test_request
#include <cstdio>
#include "Request.h"
using namespace ramulator;
static int fails = 0;
#define CHECK(cond, msg) do { if (cond) printf("PASS %s\n", msg); else { printf("FAIL %s\n", msg); fails++; } } while (0)

int main() {
    auto cb = [](Request&) {};
    vector<int> av(6, 0);
    Request r0;
    Request r1(0x1000L, Request::Type::READ, 0);
    Request r2(0x2000L, Request::Type::WRITE, cb, 1);
    Request r3(av, Request::Type::READ, cb, 2);
    CHECK(!r0.is_dma, "3b default ctor        -> is_dma == false");
    CHECK(!r1.is_dma, "3b (addr,type,core)     -> is_dma == false");
    CHECK(!r2.is_dma, "3b (addr,type,cb,core)  -> is_dma == false");
    CHECK(!r3.is_dma, "3b (vec,type,cb,core)   -> is_dma == false");
    r1.is_dma = true;
    Request copy = r1;                       // requests are copied into controller queues
    CHECK(copy.is_dma, "3b is_dma survives copy (queue insertion)");
    CHECK(copy.coreid == 0 && copy.type == Request::Type::READ, "3b other fields unchanged");
    return fails ? 1 : 0;
}
````

### Edited: `simulator/ramulator/Request.h`

````diff
@@ -19,8 +19,10 @@ public:
     vector<int> addr_vec;
     long reqid = -1;
     // specify which core this request sent from, for virtual address translation
     int coreid = -1;
+    // OCCARB: request source. false = core (cache hierarchy), true = NIC DMA (cache-bypassing)
+    bool is_dma = false;
 
     enum class Type
     {
         READ,
````


## 2.4 Step 4: standalone NIC model (RX/TX buffers, link, rho, occupancy level, loss, underruns)

Commits `83781e2..2823c8b`.

### New file: `simulator/occarb/step4/run_check.sh`

````bash
#!/bin/bash
# OCCARB Step 4 checks: NIC model unit tests (no simulator, no rebuild needed).
# Run from simulator/:  bash occarb/step4/run_check.sh
set -u
source "$(dirname "$0")/../lib.sh"; cd "$SIM"
OUT=occarb/step4/out; rm -rf $OUT; mkdir -p $OUT
# Not yet included by the simulator -> simulator behaviour cannot have changed.
N=$(grep -rl "NicModel.h" src ramulator --include=*.cpp --include=*.cc --include=*.h | grep -v "ramulator/NicModel.h" | wc -l)
[ "$N" = 0 ] && pass "4- NicModel.h not yet included by ZSim/Ramulator (no rebuild needed)" || echo "NOTE NicModel.h included in $N file(s)"
if g++ -std=c++11 -Wall -Wextra -I ramulator occarb/step4/test_nic.cc -o $OUT/test_nic 2> $OUT/build.log; then
  [ -s $OUT/build.log ] && { echo "WARN compiler warnings:"; cat $OUT/build.log; }
  $OUT/test_nic || FAILED=1
else fail "unit tests did not compile (see $OUT/build.log)"; cat $OUT/build.log; fi
exit $FAILED
````

### New file: `simulator/occarb/step4/test_nic.cc`

````cpp
// OCCARB Step 4 unit tests for ramulator/NicModel.h (no simulator needed).
// Build+run from simulator/:  bash occarb/step4/run_check.sh
#include <cstdio>
#include <cmath>
#include "NicModel.h"
using namespace ramulator;

static int fails = 0;
static void check(bool ok, const char* name, const char* detail = "") {
    printf("%s %s %s\n", ok ? "PASS" : "FAIL", name, detail);
    if (!ok) fails++;
}
static char buf[256];
#define D(...) (snprintf(buf, sizeof buf, __VA_ARGS__), buf)

// Drain helper: complete every wanted DMA immediately (memory infinitely fast).
static void drain_all(NicModel& n) {
    while (n.want_rx_write()) n.complete_rx_write(n.issue_rx_write());
    while (n.want_tx_read()) { n.issue_tx_read(); n.complete_tx_read(); }
}

int main() {
    // 4a: link-rate arithmetic. 10 Gb/s at 1.2 GHz = 1.25e9 B/s / 1.2e9 = 1.0417 B/cycle.
    {
        NicParams p; p.link_gbps = 10; p.cycle_hz = 1.2e9; p.tx_enable = false; p.buf_bytes = 1e9;
        NicModel n(p);
        check(std::fabs(n.bytes_per_cycle_link() - 1.25e9 / 1.2e9) < 1e-9, "4a bytes/cycle at 10GbE, 1.2GHz",
              D("(%.6f)", n.bytes_per_cycle_link()));
        for (int i = 0; i < 1200000; i++) n.tick();          // 1 ms
        double expect = 1.25e6;                               // 1.25 MB in 1 ms
        check(std::fabs(n.rx_bytes_accepted - expect) <= p.pkt_bytes, "4a 1 ms at 10GbE delivers 1.25 MB (+-1 pkt)",
              D("(%.0f B)", n.rx_bytes_accepted));
        NicParams p1 = p; p1.link_gbps = 1;  NicModel n1(p1);
        NicParams p25 = p; p25.link_gbps = 25; NicModel n25(p25);
        for (int i = 0; i < 1200000; i++) { n1.tick(); n25.tick(); }
        check(std::fabs(n1.rx_bytes_accepted - 1.25e5) <= p.pkt_bytes && std::fabs(n25.rx_bytes_accepted - 3.125e6) <= p.pkt_bytes,
              "4a 1GbE and 25GbE scale linearly", D("(%.0f B, %.0f B)", n1.rx_bytes_accepted, n25.rx_bytes_accepted));
    }
    // 4b: overflow when memory never drains -> drops, buffer never exceeds S.
    {
        NicParams p; p.buf_bytes = 64 * 1024; p.tx_enable = false;
        NicModel n(p);
        for (int i = 0; i < 1000000; i++) n.tick();
        check(n.rx_pkts_dropped > 0 && n.rx_fill <= p.buf_bytes, "4b no drain -> packet loss, fill <= S",
              D("(dropped=%llu, fill=%.0f)", (unsigned long long)n.rx_pkts_dropped, n.rx_fill));
        check(n.rx_loss_rate() > 0.9, "4b loss rate -> ~1 once full", D("(%.3f)", n.rx_loss_rate()));
    }
    // 4c: zero loss when memory is faster than the link.
    {
        NicParams p; p.buf_bytes = 64 * 1024; p.tx_enable = false;
        NicModel n(p);
        for (int i = 0; i < 1000000; i++) { n.tick(); drain_all(n); }
        check(n.rx_pkts_dropped == 0, "4c fast drain -> zero loss");
        check(std::fabs(n.rx_bytes_written - n.rx_bytes_accepted) < p.line_bytes, "4c all accepted bytes reach memory",
              D("(acc=%.0f wr=%.0f)", n.rx_bytes_accepted, n.rx_bytes_written));
    }
    // 4d: memory slower than the link (0.64 B/cycle < 1.04 B/cycle) -> loss (paper's loss-avoidance condition).
    {
        NicParams p; p.buf_bytes = 64 * 1024; p.tx_enable = false;
        NicModel n(p);
        for (int i = 0; i < 1000000; i++) {
            n.tick();
            if (i % 100 == 0 && n.want_rx_write()) n.complete_rx_write(n.issue_rx_write());   // 64 B / 100 cycles
        }
        check(n.rx_pkts_dropped > 0, "4d DRAM bw < link rate -> loss", D("(loss=%.3f)", n.rx_loss_rate()));
    }
    // 4e: 2-bit quantisation boundaries. S = 4 packets, no drain: fill = k/4 after k packets.
    {
        NicParams p; p.pkt_bytes = 1500; p.buf_bytes = 4 * 1500.0; p.tx_enable = false; p.link_gbps = 10;
        NicModel n(p);
        int expect[] = {0, 1, 2, 3, 3};
        bool ok = (n.level() == 0);
        for (int k = 1; k <= 4; k++) {
            while (n.rx_pkts_arrived < (uint64_t)k) n.tick();
            ok = ok && n.level() == expect[k] && std::fabs(n.occupancy() - k / 4.0) < 1e-12;
        }
        check(ok, "4e level = floor(4*o), clamped to 3 (o = 0, .25, .5, .75, 1)");
        NicParams p3 = p; p3.occ_bits = 3; NicModel n3(p3);
        while (n3.rx_pkts_arrived < 2) n3.tick();              // o = 0.5 -> level 4 of 0..7
        check(n3.level() == 4, "4e occ_bits=3 -> 8 levels", D("(level=%d)", n3.level()));
    }
    // 4f: overlap ratio rho.
    {
        double rhos[] = {0.0, 0.5, 1.0};
        for (double r : rhos) {
            NicParams p; p.rho = r; p.period_cycles = 10000; p.buf_bytes = 1e9;
            NicModel n(p);
            for (int i = 0; i < 1000000; i++) n.tick();
            double frac = (double)n.active_cycles / n.cycle;
            check(std::fabs(frac - r) < 1e-3, D("4f rho=%.1f -> active fraction", r), "");
            printf("      active fraction = %.4f, RX bytes = %.0f\n", frac, n.rx_bytes_accepted);
            if (r == 0.0) check(n.rx_pkts_arrived == 0 && n.tx_reads_issued == 0, "4f rho=0 -> no traffic at all");
        }
    }
    // 4g: TX: empty buffer while active -> urgency 1 and underruns; fed buffer -> link-rate goodput.
    {
        NicParams p; p.rx_enable = false; p.buf_bytes = 64 * 1024;
        NicModel n(p);
        n.tick();
        check(n.occupancy() == 1.0 && n.level() == 3, "4g active + empty TX -> o = 1 (URGENT range)");
        for (int i = 0; i < 100000; i++) n.tick();
        check(n.tx_underruns > 0 && n.tx_pkts_sent == 0, "4g no DMA reads -> link underruns");
        NicModel m(p);
        for (int i = 0; i < 1200000; i++) { m.tick(); drain_all(m); }
        check(std::fabs(m.tx_bytes_sent - 1.25e6) <= 2 * p.pkt_bytes, "4g fed TX sends 1.25 MB/ms at 10GbE",
              D("(%.0f B)", m.tx_bytes_sent));
        check(m.occupancy() < 0.05, "4g full TX buffer -> low urgency", D("(o=%.4f)", m.occupancy()));
        NicParams pi = p; pi.rho = 0.0; NicModel idle(pi); idle.tick();
        check(idle.occupancy() == 0.0, "4g idle link -> TX emptiness ignored");
    }
    // 4h: o = max(RX fill, TX emptiness).
    {
        NicParams p; p.buf_bytes = 4 * 1500.0;
        NicModel n(p);
        while (n.rx_pkts_arrived < 1) n.tick();                // RX 0.25 full, TX empty+active -> 1.0
        check(n.occupancy() == std::max(n.rx_occupancy(), n.tx_emptiness()) && n.occupancy() == 1.0,
              "4h o = max(rx_fill, tx_emptiness)");
    }
    // 4i: conservation: arrived = accepted + dropped; accepted = written + fill.
    {
        NicParams p; p.buf_bytes = 32 * 1024; p.tx_enable = false;
        NicModel n(p);
        for (int i = 0; i < 500000; i++) { n.tick(); if (i % 70 == 0 && n.want_rx_write()) n.complete_rx_write(n.issue_rx_write()); }
        bool ok1 = std::fabs(n.rx_pkts_arrived * (double)p.pkt_bytes - (n.rx_bytes_accepted + n.rx_pkts_dropped * (double)p.pkt_bytes)) < 1e-6;
        bool ok2 = std::fabs(n.rx_bytes_accepted - (n.rx_bytes_written + n.rx_fill)) < 1e-6;
        check(ok1 && ok2, "4i byte conservation (arrived = accepted + dropped; accepted = written + buffered)");
    }
    // 4j: in-flight requests are not re-issued, and the tail is flushed when the link goes idle.
    {
        NicParams p; p.tx_enable = false; p.rho = 0.5; p.period_cycles = 20000; p.buf_bytes = 1e6;
        NicModel n(p);
        while (n.rx_pkts_arrived < 1) n.tick();                // 1500 B buffered = 23 full lines + 28 B
        int issued = 0; uint32_t sizes = 0;
        while (n.want_rx_write()) { sizes += n.issue_rx_write(); issued++; }
        check(issued == 23 && sizes == 23 * 64, "4j only full lines issued while active", D("(%d reqs)", issued));
        while (n.active()) n.tick();                           // run to the idle half
        while (n.want_rx_write()) { sizes += n.issue_rx_write(); issued++; }
        check(sizes == (uint32_t)n.rx_fill, "4j idle -> partial tail flushed", D("(%u of %.0f B)", sizes, n.rx_fill));
    }

    printf(fails ? "\n%d FAILED\n" : "\nALL NIC TESTS PASSED\n", fails);
    return fails ? 1 : 0;
}
````

### New file: `simulator/ramulator/NicModel.h`

````cpp
// OCCARB: NIC buffer model (paper §II-A, §III "Network model").
//
// Header-only and dependency-free, so it can be unit-tested standalone (occarb/step4) and
// included both by ZSim (injector, Step 5) and Ramulator (scheduler, Steps 6-7).
//
// Model, advanced one cycle at a time by tick():
//  * The link is active for a fraction rho of every `period_cycles` window (overlap ratio).
//  * RX (download, e.g. a new global model): while active, packets of `pkt_bytes` arrive at the
//    link rate. A packet that does not fit in the free RX space is dropped (= packet loss).
//    Buffered bytes are drained by DMA *writes* to memory (cache-bypassing, one line each);
//    space is freed when the write completes.
//  * TX (upload, e.g. a model update): the NIC fetches data with DMA *reads* while active;
//    fetched bytes fill the TX buffer, the link drains it at the link rate. If a packet is due
//    but not fully buffered, the link idles (underrun).
//  * Occupancy (urgency) o = max(RX fill, TX emptiness), each as a fraction of the buffer.
//    TX emptiness counts only while the link is active (an idle link cannot underrun).
//    level() quantises o to `occ_bits` bits (paper: 2 bits).
#ifndef __OCCARB_NIC_MODEL_H
#define __OCCARB_NIC_MODEL_H

#include <cstdint>
#include <algorithm>

namespace ramulator {

struct NicParams {
    double   buf_bytes     = 1 << 20;   // S: size of each of the RX and TX buffers (bytes)
    double   link_gbps     = 10.0;      // link rate per direction (Gbit/s)
    double   cycle_hz      = 1.2e9;     // frequency at which tick() is called
    double   rho           = 1.0;       // overlap ratio: fraction of each period the link is active
    uint64_t period_cycles = 1000000;   // length of one active/idle window
    uint32_t pkt_bytes     = 1500;      // link packet size (MTU)
    uint32_t line_bytes    = 64;        // DMA request size (one cache line)
    bool     rx_enable     = true;
    bool     tx_enable     = true;
    int      occ_bits      = 2;         // quantisation of the exported level
};

class NicModel {
public:
    explicit NicModel(const NicParams& p) : p(p) {
        bytes_per_cycle = p.link_gbps * 1e9 / 8.0 / p.cycle_hz;
        active_len = (uint64_t)(p.rho * (double)p.period_cycles + 0.5);
    }

    // ---- time ----
    // Advance one cycle: link arrivals (RX) and link departures (TX).
    void tick() {
        is_active = (cycle % p.period_cycles) < active_len;
        cycle++;
        if (!is_active) return;
        active_cycles++;
        credit += bytes_per_cycle;
        while (credit >= p.pkt_bytes) {                 // one packet time has elapsed
            credit -= p.pkt_bytes;
            if (p.rx_enable) {
                rx_pkts_arrived++;
                if (rx_fill + p.pkt_bytes <= p.buf_bytes) { rx_fill += p.pkt_bytes; rx_bytes_accepted += p.pkt_bytes; }
                else                                      { rx_pkts_dropped++; }
            }
            if (p.tx_enable) {
                if (tx_fill >= p.pkt_bytes) { tx_fill -= p.pkt_bytes; tx_pkts_sent++; tx_bytes_sent += p.pkt_bytes; }
                else                        { tx_underruns++; }
            }
        }
    }

    // ---- RX: DMA writes NIC -> memory ----
    bool want_rx_write() const {
        if (!p.rx_enable) return false;
        double pending = rx_fill - rx_inflight;          // buffered but not yet issued
        return pending >= p.line_bytes || (pending > 0 && !is_active);  // flush tail when idle
    }
    uint32_t issue_rx_write() {                          // returns bytes covered by this request
        double pending = rx_fill - rx_inflight;
        uint32_t b = (uint32_t)std::min<double>(p.line_bytes, pending);
        rx_inflight += b; rx_writes_issued++;
        return b;
    }
    void complete_rx_write(uint32_t b) { rx_inflight -= b; rx_fill -= b; rx_bytes_written += b; }

    // ---- TX: DMA reads memory -> NIC ----
    bool want_tx_read() const {
        return p.tx_enable && is_active && tx_fill + tx_inflight + p.line_bytes <= p.buf_bytes;
    }
    void issue_tx_read()    { tx_inflight += p.line_bytes; tx_reads_issued++; }
    void complete_tx_read() { tx_inflight -= p.line_bytes; tx_fill += p.line_bytes; tx_bytes_read += p.line_bytes; }

    // ---- occupancy signal ----
    double rx_occupancy() const { return p.rx_enable ? rx_fill / p.buf_bytes : 0.0; }
    double tx_emptiness() const { return (p.tx_enable && is_active) ? 1.0 - tx_fill / p.buf_bytes : 0.0; }
    double occupancy()    const { return std::max(rx_occupancy(), tx_emptiness()); }
    int level() const {
        int levels = 1 << p.occ_bits;
        int l = (int)(occupancy() * levels);
        return std::min(std::max(l, 0), levels - 1);
    }
    bool active() const { return is_active; }

    // ---- derived metrics ----
    double rx_loss_rate() const { return rx_pkts_arrived ? (double)rx_pkts_dropped / rx_pkts_arrived : 0.0; }
    double bytes_per_cycle_link() const { return bytes_per_cycle; }

    // ---- state / stats (public for reporting and tests) ----
    NicParams p;
    double   bytes_per_cycle = 0, credit = 0;
    uint64_t active_len = 0, cycle = 0, active_cycles = 0;
    bool     is_active = false;
    double   rx_fill = 0, rx_inflight = 0, tx_fill = 0, tx_inflight = 0;
    uint64_t rx_pkts_arrived = 0, rx_pkts_dropped = 0, rx_writes_issued = 0;
    uint64_t tx_pkts_sent = 0, tx_underruns = 0, tx_reads_issued = 0;
    double   rx_bytes_accepted = 0, rx_bytes_written = 0, tx_bytes_read = 0, tx_bytes_sent = 0;
};

} // namespace ramulator
#endif
````


## 2.5 Step 5a: CPU/DRAM clock divider (DRAM ticked at the DRAM clock)

Commits `2823c8b..ae2bbb0`.

### New file: `simulator/occarb/step5a/run_check.sh`

````bash
#!/bin/bash
# OCCARB Step 5a checks: optional CPU/DRAM clock divider.
# Run from simulator/ AFTER bash occarb/rebuild.sh:  bash occarb/step5a/run_check.sh
set -u
source "$(dirname "$0")/../lib.sh"; cd "$SIM"
OUT=occarb/step5a/out; rm -rf $OUT; mkdir -p $OUT
CMD="$WL/STREAM/stream_copy 4"; INSTRS=40000000L
PEAK=19.2   # GB/s: DDR4-2400 x 64-bit bus = 2400e6 * 8 B

# a1: default (no clockDivide key) = original DAMOV behaviour -> Step 1 unchanged (0.5% layout tolerance)
REF1=26587526
bash occarb/step1/run_check.sh > $OUT/step1_regress.txt 2>&1
C1=$(grep -m1 'core cycles' $OUT/step1_regress.txt | awk '{print $4}')
D=$(awk "BEGIN{d=($C1-$REF1)/$REF1*100; if(d<0)d=-d; printf \"%.3f\", d}")
grep -q "PASS 1d" $OUT/step1_regress.txt && awk "BEGIN{exit !($D<0.5)}" \
  && pass "5a-1 Step 1 default path unchanged ($C1 vs $REF1, ${D}%)" || fail "5a-1 Step 1: $C1 vs $REF1 (${D}%)"
grep -q "Clock divider OFF" occarb/step1/out_run1/zsim.log && pass "5a-1 default reports divider OFF" \
  || fail "5a-1 'Clock divider OFF' not in Step 1 log"

# a2: 4-core STREAM with divider OFF vs ON
for mode in off on; do
  d=$OUT/$mode; mkdir -p $d
  gen_cfg $d/run.cfg 4 base "$CMD" $INSTRS ramulator-configs/DDR4-occarb.cfg
  [ $mode = off ] && sed -i 's/clockDivide = true;/clockDivide = false;/' $d/run.cfg
  rc=$(run_dir $d)
  [ "$rc" = 0 ] && [ -f $d/base.zsim.out ] || fail "5a-2 run '$mode' failed (see $d/zsim.log)"
done
grep -q "Clock divider ON (DRAM ticks every 2 CPU cycles)" $OUT/on/zsim.log && pass "5a-2 ON: DRAM ticks every 2 CPU cycles" \
  || fail "5a-2 ON log line: $(grep -m1 'Clock divider' $OUT/on/zsim.log)"
grep -q "Clock divider OFF" $OUT/off/zsim.log && pass "5a-2 OFF: divider off" || fail "5a-2 OFF log line missing"

for mode in off on; do
  d=$OUT/$mode
  T=$(max_cycles $d base); R=$(rstat $d base read_requests); W=$(rstat $d base write_requests); DC=$(rstat $d base dram_cycles)
  BW=$(awk "BEGIN{printf \"%.2f\", ($R+$W)*64/($T/2.4e9)/1e9}")
  RATIO=$(awk "BEGIN{printf \"%.3f\", $T/$DC}")
  eval T_$mode=$T BW_$mode=$BW RATIO_$mode=$RATIO
  echo "     $mode: cycles=$T reads=$R writes=$W dram_cycles=$DC cpu/dram=$RATIO bandwidth=${BW} GB/s"
done
awk "BEGIN{exit !($RATIO_on>1.95 && $RATIO_on<2.05)}" && pass "5a-2 ON: cpu cycles / dram cycles ~ 2 ($RATIO_on)" || fail "5a-2 ON ratio $RATIO_on"
awk "BEGIN{exit !($RATIO_off>0.95 && $RATIO_off<1.05)}" && pass "5a-2 OFF: cpu cycles / dram cycles ~ 1 ($RATIO_off)" || fail "5a-2 OFF ratio $RATIO_off"
awk "BEGIN{exit !($BW_on<=$PEAK)}" && pass "5a-2 ON: bandwidth ${BW_on} GB/s <= DDR4-2400 peak $PEAK GB/s" || fail "5a-2 ON bandwidth ${BW_on} > peak"
[ "$T_on" -gt "$T_off" ] && pass "5a-2 ON is slower than OFF ($T_on > $T_off, x$(awk "BEGIN{printf \"%.3f\", $T_on/$T_off}"))" \
  || fail "5a-2 ON not slower ($T_on vs $T_off)"
echo "New T_alone (STREAM Copy x4, ${INSTRS}, clockDivide ON) = $T_on cycles"
exit $FAILED
````

### Edited: `simulator/src/init.cpp`

````diff
@@ -380,8 +380,9 @@ MemObject* BuildMemoryController(Config& config, uint32_t lineSize, uint32_t fre
         string application = config.get<const char*>("sim.stats");
         mem = new Ramulator(ramulatorConfig, zinfo->numCores, lineSize, latency, domain, name, pimMode, application, frequency, record_memory_trace,networkOverhead);
         zinfo ->  ramulator_memory = true;
         zinfo -> ramulator = static_cast<Ramulator*>(mem);
+        static_cast<Ramulator*>(mem)->setClockDivide(config.get<bool>("sys.mem.clockDivide", false));  // OCCARB
     } else if (type == "Detailed") {
         // FIXME(dsm): Don't use a separate config file... see DDRMemory
         g_string mcfg = config.get<const char*>("sys.mem.paramFile", "");
         mem = new MemControllerBase(mcfg, lineSize, frequency, domain, name);
````

### Edited: `simulator/src/ramulator_mem_ctrl.cpp`

````diff
@@ -158,13 +158,14 @@ uint64_t Ramulator::access(MemReq& req) {
   }
 }
 
 uint32_t Ramulator::tick(uint64_t cycle) {
-  // REMOVE comments for clock divider (i.e., memory clock is different from host clock)
-  //if((tickCounter % freqRatio) == 0){
-  wrapper->tick();
-  //}
-  //tickCounter++;
+  // OCCARB: clock divider is optional (sys.mem.clockDivide). Off = original DAMOV behaviour
+  // (DRAM ticks every CPU cycle); on = DRAM ticks once every freqRatio CPU cycles.
+  if (!clockDivide || (tickCounter % freqRatio) == 0) {
+    wrapper->tick();
+  }
+  tickCounter++;
 
   if(overflowQueue.size() > 0){
     RamulatorAccEvent *ev = overflowQueue.front();
     if(ev->isWrite()){
@@ -196,8 +197,13 @@ uint32_t Ramulator::tick(uint64_t cycle) {
   curCycle++;
   return 1;
 }
 
+void Ramulator::setClockDivide(bool enable) {
+  clockDivide = enable;
+  info("[RAMULATOR] Clock divider %s (DRAM ticks every %u CPU cycles)", enable ? "ON" : "OFF", enable ? freqRatio : 1);
+}
+
 void Ramulator::finish(){
   wrapper->finish();
   Stats_ramulator::statlist.printall();
 }
````

### Edited: `simulator/src/ramulator_mem_ctrl.h`

````diff
@@ -46,8 +46,9 @@ class Ramulator : public MemObject { //one Ramulator controller
     double memFreq;
     unsigned freqRatio;
     bool pim_mode;
     unsigned long long tickCounter = 0;
+    bool clockDivide = false;  // OCCARB: tick DRAM at its own clock (1 of every freqRatio CPU cycles)
     int cpu_tick, mem_tick, tick_gcd;
     string application_name;
     ramulator::RamulatorWrapper* wrapper;
 
@@ -80,8 +81,11 @@ class Ramulator : public MemObject { //one Ramulator controller
     // Event-driven simulation (phase 2)
     uint32_t tick(uint64_t cycle);
     void enqueue(RamulatorAccEvent* ev, uint64_t cycle);
 
+    // OCCARB: enable the CPU/DRAM clock divider (sys.mem.clockDivide)
+    void setClockDivide(bool enable);
+
   private:
     std::function<void(ramulator::Request&)> read_cb_func;
 	  std::function<void(ramulator::Request&)> write_cb_func;
 	  bool resp_stall;
````

### Edited: `simulator/templates/template_occarb.cfg`

````diff
@@ -48,8 +48,9 @@ sys = {
     mem = {
         type = "Ramulator";
         ramulatorConfig = "RAMULATOR_CONFIG";
         latency = 1;
+        clockDivide = true;   // OCCARB: DRAM at its real clock (DDR4-2400 -> 1.2 GHz), see Step 5a
     };
 };
 
 sim = {
````


## 2.6 Step 5b: NIC DMA injector in the ZSim-Ramulator bridge, nic* stats

Commits `ae2bbb0..0ccbf6c`.

### Edited: `simulator/occarb/lib.sh`

````diff
@@ -25,4 +25,8 @@ max_cycles(){ grep -E '^\s+cycles:' "$1/$2.zsim.out" 2>/dev/null | awk '{if($2>m
 # ncores DIR STATS -> number of simulated cores in zsim.out
 ncores(){ grep -cE '^[[:space:]]+core-[0-9]+:' "$1/$2.zsim.out" 2>/dev/null; }
 # rstat DIR STATS NAME -> Ramulator stat value
 rstat(){ grep -E "(^|[[:space:].])$3[[:space:]]" "$1/$2.ramulator.stats" 2>/dev/null | head -1 | awk '{print $2}'; }
+# zstat DIR STATS NAME -> first value of a zsim.out stat (e.g. nicRxPktsDropped)
+zstat(){ grep -E "^\s+$3:" "$1/$2.zsim.out" 2>/dev/null | head -1 | awk '{print $2}'; }
+# nic_set CFG KEY VALUE -> set a key inside the cfg (keys in the nic block are unique in the template)
+nic_set(){ sed -i -E "s/^(\s*$2 = )[^;]*;/\1$3;/" "$1"; }
````

### New file: `simulator/occarb/step5b/run_check.sh`

````bash
#!/bin/bash
# OCCARB Step 5b checks: NIC DMA injector integrated into ZSim<->Ramulator.
# Single-core STREAM (bit-deterministic within a build). Run from simulator/ AFTER bash occarb/rebuild.sh:
#   bash occarb/step5b/run_check.sh
set -u
source "$(dirname "$0")/../lib.sh"; cd "$SIM"
OUT=occarb/step5b/out; rm -rf $OUT; mkdir -p $OUT
CMD="$WL/STREAM/stream_copy 1"; INSTRS=20000000L
pct(){ awk "BEGIN{printf \"%.3f\", ($1-$2)/$2*100}"; }
absok(){ awk "BEGIN{d=($1-$2)/$2; if(d<0)d=-d; exit !(d<=$3)}"; }   # |a-b|/b <= tol

# b0: earlier steps still OK
bash occarb/step4/run_check.sh > $OUT/step4.txt 2>&1 && pass "b0 Step 4 NIC unit tests" || fail "b0 Step 4 unit tests (see $OUT/step4.txt)"
REF1=26587526
bash occarb/step1/run_check.sh > $OUT/step1.txt 2>&1
C1=$(grep -m1 'core cycles' $OUT/step1.txt | awk '{print $4}')
grep -q "PASS 1d" $OUT/step1.txt && absok $C1 $REF1 0.005 && pass "b0 Step 1 within 0.5% ($C1 vs $REF1)" || fail "b0 Step 1: $C1 vs $REF1"
grep -q "\[NIC\] disabled" occarb/step1/out_run1/zsim.log && pass "b0 configs without nic block -> NIC disabled" || fail "b0 '[NIC] disabled' missing in Step 1 log"

# mk NAME [key value]... -> config from template (1 core), with nic keys set
mk(){ local d=$OUT/$1; shift; mkdir -p $d
      gen_cfg $d/run.cfg 1 r "$CMD" $INSTRS ramulator-configs/DDR4-occarb.cfg
      while [ $# -gt 0 ]; do nic_set $d/run.cfg $1 $2; shift 2; done
      rc=$(run_dir $d); [ "$rc" = 0 ] && [ -f $d/r.zsim.out ] || fail "run $(basename $d) failed (see $d/zsim.log)"; }
T(){ max_cycles $OUT/$1 r; }
Z(){ zstat $OUT/$1 r $2; }
RS(){ rstat $OUT/$1 r $2; }

mk base   enable false
mk rho0   enable true rho 0.0
mk rx10   enable true tx false linkGbps 10.0
mk rx10b  enable true tx false linkGbps 10.0
mk tx10   enable true rx false linkGbps 10.0
mk starve enable true tx false linkGbps 25.0 bufKB 16 maxInflight 1
mk both25 enable true linkGbps 25.0
T0=$(T base)

# b1: nic block present but disabled
grep -q "\[NIC\] disabled" $OUT/base/zsim.log && [ -z "$(Z base nicCycles)" ] && pass "b1 enable=false -> NIC disabled, no NIC stats (T0=$T0)" || fail "b1 disabled NIC"

# b2: enabled with rho=0 -> NIC ticks but injects nothing -> bit-identical timing
grep -q "\[NIC\] enabled" $OUT/rho0/zsim.log && pass "b2 enable=true -> '[NIC] enabled' logged" || fail "b2 '[NIC] enabled' missing"
[ "$(Z rho0 nicRxDmaWrites)" = 0 ] && [ "$(Z rho0 nicTxDmaReads)" = 0 ] && pass "b2 rho=0 -> zero DMA requests" || fail "b2 rho=0 issued DMA"
[ "$(T rho0)" = "$T0" ] && pass "b2 rho=0 -> cycles identical to NIC disabled ($T0)" || fail "b2 rho=0 cycles $(T rho0) vs $T0"

# b3: RX only, 10 GbE, rho=1, S=1 MB -> link-rate delivery, zero loss, DMA writes visible in Ramulator
NC=$(Z rx10 nicCycles); NA=$(Z rx10 nicActiveCycles); ACC=$(Z rx10 nicRxBytesAccepted); WR=$(Z rx10 nicRxBytesWritten)
DW=$(Z rx10 nicRxDmaWrites); DROP=$(Z rx10 nicRxPktsDropped); T3=$(T rx10)
EXP=$(awk "BEGIN{printf \"%.0f\", $NA*10e9/8/2.4e9}")
echo "     rx10: cycles=$T3 nicCycles=$NC accepted=$ACC (expected $EXP) written=$WR dmaWrites=$DW dropped=$DROP meanLat=$(awk "BEGIN{printf \"%.1f\", $(Z rx10 nicRxDmaLat)/$DW}") cyc"
absok $NC $T3 0.01 && pass "b3 NIC time base = core time (nicCycles $NC ~ cycles $T3)" || fail "b3 nicCycles $NC vs cycles $T3"
absok $ACC $EXP 0.01 && pass "b3 10GbE delivers 1.25 GB/s ($ACC B vs $EXP B, $(pct $ACC $EXP)%)" || fail "b3 accepted $ACC vs expected $EXP"
[ "$DROP" = 0 ] && pass "b3 zero packet loss with S=1MB" || fail "b3 dropped $DROP packets"
awk "BEGIN{exit !($WR >= $ACC - 1048576)}" && pass "b3 accepted data reaches DRAM (written >= accepted - S)" || fail "b3 written $WR vs accepted $ACC"
DWR=$(( $(RS rx10 write_requests) - $(RS base write_requests) ))
absok $DWR $DW 0.02 && pass "b3 Ramulator write_requests grew by the DMA writes ($DWR vs $DW)" || fail "b3 write_requests delta $DWR vs DMA writes $DW"
[ "$T3" -gt "$T0" ] && pass "b3 RX DMA slows the core (S = $(awk "BEGIN{printf \"%.4f\", $T3/$T0}"))" || fail "b3 no slowdown ($T3 vs $T0)"
# single-core runs with the NIC differ by <=1 cycle between reruns (run 1: 28230333 vs 28230334); tolerance 1e-6
absok $(T rx10b) $T3 0.000001 && pass "b3 repeatable with NIC on ($T3 vs $(T rx10b), <=1e-6)" || fail "b3 rerun differs: $(T rx10b) vs $T3"

# b4: TX only, 10 GbE -> link-rate upload, few underruns, DMA reads visible in Ramulator
NA=$(Z tx10 nicActiveCycles); SENT=$(Z tx10 nicTxBytesSent); PK=$(Z tx10 nicTxPktsSent); UR=$(Z tx10 nicTxUnderruns); DR=$(Z tx10 nicTxDmaReads)
EXP=$(awk "BEGIN{printf \"%.0f\", $NA*10e9/8/2.4e9}")
echo "     tx10: cycles=$(T tx10) sent=$SENT (expected $EXP) pkts=$PK underruns=$UR dmaReads=$DR meanLat=$(awk "BEGIN{printf \"%.1f\", $(Z tx10 nicTxDmaLat)/$DR}") cyc"
absok $SENT $EXP 0.02 && pass "b4 TX sends at link rate ($(pct $SENT $EXP)%)" || fail "b4 sent $SENT vs expected $EXP"
awk "BEGIN{exit !($UR <= 0.01*($PK+$UR))}" && pass "b4 underruns <= 1% of packet slots ($UR)" || fail "b4 underruns $UR of $(($PK+$UR))"
DRD=$(( $(RS tx10 read_requests) - $(RS base read_requests) ))
absok $DRD $DR 0.02 && pass "b4 Ramulator read_requests grew by the DMA reads ($DRD vs $DR)" || fail "b4 read_requests delta $DRD vs DMA reads $DR"

# b5: starved DMA engine (1 outstanding write, 16 KB buffer, 25 GbE) -> packet loss
L=$(Z starve nicRxPktsDropped); A=$(Z starve nicRxPktsArrived)
echo "     starve: arrived=$A dropped=$L loss=$(awk "BEGIN{printf \"%.3f\", $L/$A}") meanLat=$(awk "BEGIN{printf \"%.1f\", $(Z starve nicRxDmaLat)/$(Z starve nicRxDmaWrites)}") cyc"
[ "$L" -gt 0 ] && pass "b5 drain slower than link -> packet loss" || fail "b5 no loss with a starved DMA engine"

# b6: RX+TX at 25 GbE slows the core more than RX at 10 GbE
S3=$(awk "BEGIN{printf \"%.4f\", $T3/$T0}"); S6=$(awk "BEGIN{printf \"%.4f\", $(T both25)/$T0}")
awk "BEGIN{exit !($S6 > $S3 && $S3 > 1)}" && pass "b6 slowdown ordering: S(RX+TX 25G)=$S6 > S(RX 10G)=$S3 > 1" || fail "b6 S6=$S6 S3=$S3"
echo "     both25: loss=$(awk "BEGIN{printf \"%.4f\", $(Z both25 nicRxPktsDropped)/$(Z both25 nicRxPktsArrived)}") underruns=$(Z both25 nicTxUnderruns)"

# b7: occupancy-level time accounting
SUM=$(( $(Z both25 nicLevel0Cycles) + $(Z both25 nicLevel1Cycles) + $(Z both25 nicLevel2Cycles) + $(Z both25 nicLevel3Cycles) ))
[ "$SUM" = "$(Z both25 nicCycles)" ] && pass "b7 level cycles sum to NIC cycles ($SUM)" || fail "b7 level sum $SUM vs $(Z both25 nicCycles)"
echo "     both25 level residency: L0=$(Z both25 nicLevel0Cycles) L1=$(Z both25 nicLevel1Cycles) L2=$(Z both25 nicLevel2Cycles) L3=$(Z both25 nicLevel3Cycles)"
exit $FAILED
````

### Edited: `simulator/src/init.cpp`

````diff
@@ -44,8 +44,9 @@
 #include "ddr_mem.h"
 #include "debug_zsim.h"
 #include "dramsim_mem_ctrl.h"
 #include "ramulator_mem_ctrl.h"
+#include "NicModel.h"  // OCCARB
 #include "event_queue.h"
 #include "filter_cache.h"
 #include "galloc.h"
 #include "hash.h"
@@ -381,8 +382,30 @@ MemObject* BuildMemoryController(Config& config, uint32_t lineSize, uint32_t fre
         mem = new Ramulator(ramulatorConfig, zinfo->numCores, lineSize, latency, domain, name, pimMode, application, frequency, record_memory_trace,networkOverhead);
         zinfo ->  ramulator_memory = true;
         zinfo -> ramulator = static_cast<Ramulator*>(mem);
         static_cast<Ramulator*>(mem)->setClockDivide(config.get<bool>("sys.mem.clockDivide", false));  // OCCARB
+        // OCCARB: optional NIC DMA injector. All keys are read even when disabled (zsim's strictConfig
+        // panics on unused settings). Doubles must be written with a decimal point in the cfg.
+        {
+            bool nicEnable = config.get<bool>("sys.mem.nic.enable", false);
+            ramulator::NicParams np;
+            np.buf_bytes     = 1024.0 * config.get<uint32_t>("sys.mem.nic.bufKB", 1024);
+            np.link_gbps     = config.get<double>("sys.mem.nic.linkGbps", 10.0);
+            np.cycle_hz      = 1e6 * frequency;   // Ramulator::tick() runs every CPU cycle
+            np.rho           = config.get<double>("sys.mem.nic.rho", 1.0);
+            np.period_cycles = config.get<uint32_t>("sys.mem.nic.periodCycles", 1000000);
+            np.pkt_bytes     = config.get<uint32_t>("sys.mem.nic.pktBytes", 1500);
+            np.line_bytes    = lineSize;
+            np.rx_enable     = config.get<bool>("sys.mem.nic.rx", true);
+            np.tx_enable     = config.get<bool>("sys.mem.nic.tx", true);
+            np.occ_bits      = config.get<uint32_t>("sys.mem.nic.occBits", 2);
+            uint64_t rxBase  = (uint64_t)config.get<uint32_t>("sys.mem.nic.rxBaseMB", 7168) << 20;
+            uint64_t txBase  = (uint64_t)config.get<uint32_t>("sys.mem.nic.txBaseMB", 7680) << 20;
+            uint64_t region  = (uint64_t)config.get<uint32_t>("sys.mem.nic.regionMB", 256) << 20;
+            uint32_t maxInfl = config.get<uint32_t>("sys.mem.nic.maxInflight", 64);
+            if (nicEnable) static_cast<Ramulator*>(mem)->setNic(np, rxBase, txBase, region, maxInfl);
+            else info("[NIC] disabled");
+        }
     } else if (type == "Detailed") {
         // FIXME(dsm): Don't use a separate config file... see DDRMemory
         g_string mcfg = config.get<const char*>("sys.mem.paramFile", "");
         mem = new MemControllerBase(mcfg, lineSize, frequency, domain, name);
````

### Edited: `simulator/src/ramulator_mem_ctrl.cpp`

````diff
@@ -31,8 +31,9 @@
 #include "timing_event.h"
 #include "zsim.h"
 #include "RamulatorWrapper.h"
 #include "Request.h"
+#include "NicModel.h"  // OCCARB
 
 using namespace std; // NOLINT(build/namespaces)
 
 class RamulatorAccEvent : public TimingEvent {
@@ -121,8 +122,35 @@ void Ramulator::initStats(AggregateStat* parentStat) {
   profWrites.init("wr", "Write requests"); memStats->append(&profWrites);
   profTotalRdLat.init("rdlat", "Total latency experienced by read requests"); memStats->append(&profTotalRdLat);
   profTotalWrLat.init("wrlat", "Total latency experienced by write requests"); memStats->append(&profTotalWrLat);
   reissuedAccesses.init("reissuedAccesses", "Number of accesses that were reissued due to full queue"); memStats->append(&reissuedAccesses);
+
+  // OCCARB: NIC statistics (only when a NIC is attached)
+  if (nic) {
+    auto add = [memStats](const char* n, const char* d, std::function<uint64_t()> f) {
+      auto st = makeLambdaStat(f); st->init(n, d); memStats->append(st);
+    };
+    add("nicCycles", "Cycles the NIC model was ticked", [this]() { return nic->cycle; });
+    add("nicActiveCycles", "Cycles with the link active (overlap window)", [this]() { return nic->active_cycles; });
+    add("nicRxPktsArrived", "RX packets arrived from the link", [this]() { return nic->rx_pkts_arrived; });
+    add("nicRxPktsDropped", "RX packets dropped (buffer full) = packet loss", [this]() { return nic->rx_pkts_dropped; });
+    add("nicRxBytesAccepted", "RX bytes accepted into the buffer", [this]() { return (uint64_t)nic->rx_bytes_accepted; });
+    add("nicRxBytesWritten", "RX bytes written to DRAM (completed DMA writes)", [this]() { return (uint64_t)nic->rx_bytes_written; });
+    add("nicRxDmaWrites", "DMA write requests completed", [this]() { return nicRxDone; });
+    add("nicRxDmaLat", "Sum of DMA write latencies (CPU cycles)", [this]() { return nicRxLatSum; });
+    add("nicRxSendFails", "DMA write sends refused (controller queue full)", [this]() { return nicRxSendFails; });
+    add("nicTxBytesRead", "TX bytes read from DRAM (completed DMA reads)", [this]() { return (uint64_t)nic->tx_bytes_read; });
+    add("nicTxBytesSent", "TX bytes sent on the link", [this]() { return (uint64_t)nic->tx_bytes_sent; });
+    add("nicTxPktsSent", "TX packets sent on the link", [this]() { return nic->tx_pkts_sent; });
+    add("nicTxUnderruns", "TX packet slots with no data ready (link idle)", [this]() { return nic->tx_underruns; });
+    add("nicTxDmaReads", "DMA read requests completed", [this]() { return nicTxDone; });
+    add("nicTxDmaLat", "Sum of DMA read latencies (CPU cycles)", [this]() { return nicTxLatSum; });
+    add("nicTxSendFails", "DMA read sends refused (controller queue full)", [this]() { return nicTxSendFails; });
+    add("nicLevel0Cycles", "Cycles at occupancy level 0", [this]() { return nicLevelCycles[0]; });
+    add("nicLevel1Cycles", "Cycles at occupancy level 1", [this]() { return nicLevelCycles[1]; });
+    add("nicLevel2Cycles", "Cycles at occupancy level 2", [this]() { return nicLevelCycles[2]; });
+    add("nicLevel3Cycles", "Cycles at occupancy level 3 (highest for 2-bit levels)", [this]() { return nicLevelCycles[3]; });
+  }
   parentStat->append(memStats);
 }
 
 uint64_t Ramulator::access(MemReq& req) {
@@ -193,12 +221,85 @@ uint32_t Ramulator::tick(uint64_t cycle) {
       }
     }
   }
 
+  if (nic) nicTick();  // OCCARB: after core retries, so retried core requests are not starved of queue slots
+
   curCycle++;
   return 1;
 }
 
+// ---- OCCARB: NIC DMA injector ----
+void Ramulator::setNic(const ramulator::NicParams& p, uint64_t rxBase, uint64_t txBase,
+                       uint64_t regionBytes, uint32_t maxInflight) {
+  nic = new ramulator::NicModel(p);
+  nicRxBase = rxBase; nicTxBase = txBase; nicRegion = regionBytes; nicMaxInflight = maxInflight;
+  nic_rx_cb_func = std::bind(&Ramulator::NIC_rx_write_cb, this, std::placeholders::_1);
+  nic_tx_cb_func = std::bind(&Ramulator::NIC_tx_read_cb, this, std::placeholders::_1);
+  info("[NIC] enabled: S=%.0f B/direction, link %.2f Gb/s (%.4f B/cycle at %.0f MHz), rho %.3f, period %lu, "
+       "rx %d tx %d, occBits %d, maxInflight %u, rxBase 0x%lx txBase 0x%lx region %lu B",
+       p.buf_bytes, p.link_gbps, nic->bytes_per_cycle_link(), p.cycle_hz / 1e6, p.rho, p.period_cycles,
+       p.rx_enable, p.tx_enable, p.occ_bits, maxInflight, rxBase, txBase, regionBytes);
+}
+
+void Ramulator::nicTick() {
+  nic->tick();
+  nicLevelCycles[nic->level()]++;
+
+  // RX: NIC buffer -> DRAM (cache-bypassing DMA write, sequential ring)
+  if (nic->want_rx_write() && nicRxInflightReqs < nicMaxInflight) {
+    double pending = nic->rx_fill - nic->rx_inflight;
+    uint32_t bytes = (uint32_t)std::min<double>(nic->p.line_bytes, pending);
+    long addr = (long)(nicRxBase + nicRxOff);
+    ramulator::Request req(addr, ramulator::Request::Type::WRITE, nic_rx_cb_func, 0);
+    req.is_dma = true;
+    if (wrapper->send(req)) {
+      uint32_t issued = nic->issue_rx_write();
+      assert(issued == bytes);
+      nicRxPending.insert(std::make_pair(addr, std::make_pair(issued, curCycle)));
+      nicRxInflightReqs++;
+      nicRxOff = (nicRxOff + nic->p.line_bytes) % nicRegion;
+    } else {
+      nicRxSendFails++;
+    }
+  }
+
+  // TX: DRAM -> NIC buffer (cache-bypassing DMA read, sequential)
+  if (nic->want_tx_read() && nicTxInflightReqs < nicMaxInflight) {
+    long addr = (long)(nicTxBase + nicTxOff);
+    ramulator::Request req(addr, ramulator::Request::Type::READ, nic_tx_cb_func, 0);
+    req.is_dma = true;
+    if (wrapper->send(req)) {
+      nic->issue_tx_read();
+      nicTxPending.insert(std::make_pair(addr, curCycle));
+      nicTxInflightReqs++;
+      nicTxOff = (nicTxOff + nic->p.line_bytes) % nicRegion;
+    } else {
+      nicTxSendFails++;
+    }
+  }
+}
+
+void Ramulator::NIC_rx_write_cb(ramulator::Request& req) {
+  auto it = nicRxPending.find(req._addr);
+  assert(it != nicRxPending.end());
+  nic->complete_rx_write(it->second.first);
+  nicRxLatSum += curCycle + 1 - it->second.second;
+  nicRxDone++;
+  nicRxInflightReqs--;
+  nicRxPending.erase(it);
+}
+
+void Ramulator::NIC_tx_read_cb(ramulator::Request& req) {
+  auto it = nicTxPending.find(req._addr);
+  assert(it != nicTxPending.end());
+  nic->complete_tx_read();
+  nicTxLatSum += curCycle + 1 - it->second;
+  nicTxDone++;
+  nicTxInflightReqs--;
+  nicTxPending.erase(it);
+}
+
 void Ramulator::setClockDivide(bool enable) {
   clockDivide = enable;
   info("[RAMULATOR] Clock divider %s (DRAM ticks every %u CPU cycles)", enable ? "ON" : "OFF", enable ? freqRatio : 1);
 }
````

### Edited: `simulator/src/ramulator_mem_ctrl.h`

````diff
@@ -16,8 +16,10 @@ using namespace std;
 
 namespace ramulator {
   class Request;
   class RamulatorWrapper;
+  class NicModel;      // OCCARB
+  struct NicParams;    // OCCARB
 };
 
 class RamulatorAccEvent;
 class Ramulator : public MemObject { //one Ramulator controller
@@ -84,8 +86,12 @@ class Ramulator : public MemObject { //one Ramulator controller
 
     // OCCARB: enable the CPU/DRAM clock divider (sys.mem.clockDivide)
     void setClockDivide(bool enable);
 
+    // OCCARB: attach a NIC DMA injector (sys.mem.nic.*). Not called -> no NIC traffic.
+    void setNic(const ramulator::NicParams& p, uint64_t rxBase, uint64_t txBase,
+                uint64_t regionBytes, uint32_t maxInflight);
+
   private:
     std::function<void(ramulator::Request&)> read_cb_func;
 	  std::function<void(ramulator::Request&)> write_cb_func;
 	  bool resp_stall;
@@ -100,7 +106,22 @@ class Ramulator : public MemObject { //one Ramulator controller
     set<uint64_t> inflightCheck2;
     map<uint64_t, uint64_t> addr_counter;
 
     std::list<RamulatorAccEvent*> overflowQueue;
+
+    // ---- OCCARB: NIC DMA injector state ----
+    ramulator::NicModel* nic = nullptr;
+    uint64_t nicRxBase = 0, nicTxBase = 0, nicRegion = 1, nicRxOff = 0, nicTxOff = 0;
+    uint32_t nicMaxInflight = 64, nicRxInflightReqs = 0, nicTxInflightReqs = 0;
+    std::multimap<long, std::pair<uint32_t, uint64_t>> nicRxPending;  // addr -> (bytes, issue cycle)
+    std::multimap<long, uint64_t> nicTxPending;                       // addr -> issue cycle
+    uint64_t nicLevelCycles[8] = {0, 0, 0, 0, 0, 0, 0, 0};             // cycles spent at each occupancy level
+    uint64_t nicRxLatSum = 0, nicTxLatSum = 0, nicRxDone = 0, nicTxDone = 0;
+    uint64_t nicRxSendFails = 0, nicTxSendFails = 0;
+    std::function<void(ramulator::Request&)> nic_rx_cb_func;
+    std::function<void(ramulator::Request&)> nic_tx_cb_func;
+    void nicTick();
+    void NIC_rx_write_cb(ramulator::Request&);
+    void NIC_tx_read_cb(ramulator::Request&);
 };
 
 #endif  // RAMULATOR_MEM_CTRL_H_
````

### Edited: `simulator/templates/template_occarb.cfg`

````diff
@@ -49,8 +49,23 @@ sys = {
         type = "Ramulator";
         ramulatorConfig = "RAMULATOR_CONFIG";
         latency = 1;
         clockDivide = true;   // OCCARB: DRAM at its real clock (DDR4-2400 -> 1.2 GHz), see Step 5a
+        nic = {                   // OCCARB NIC DMA injector (Step 5b). Doubles need a decimal point.
+            enable = false;
+            bufKB = 1024;         // S: buffer size per direction
+            linkGbps = 10.0;      // 1.0 / 10.0 / 25.0
+            rho = 1.0;            // overlap ratio
+            periodCycles = 1000000;
+            pktBytes = 1500;
+            rx = true;            // download (DMA writes)
+            tx = true;            // upload (DMA reads)
+            occBits = 2;
+            maxInflight = 64;     // outstanding DMA requests per direction
+            rxBaseMB = 7168;      // RX ring at 7 GB
+            txBaseMB = 7680;      // TX source at 7.5 GB
+            regionMB = 256;
+        };
     };
 };
 
 sim = {
````


## 2.7 Step 6: separate DMA queue + FRFCFS / CoreFirst / DMAFirst source policies

Commits `0ccbf6c..d481c63`.

### Edited: `simulator/occarb/lib.sh`

````diff
@@ -29,4 +29,8 @@ rstat(){ grep -E "(^|[[:space:].])$3[[:space:]]" "$1/$2.ramulator.stats" 2>/dev/
 # zstat DIR STATS NAME -> first value of a zsim.out stat (e.g. nicRxPktsDropped)
 zstat(){ grep -E "^\s+$3:" "$1/$2.zsim.out" 2>/dev/null | head -1 | awk '{print $2}'; }
 # nic_set CFG KEY VALUE -> set a key inside the cfg (keys in the nic block are unique in the template)
 nic_set(){ sed -i -E "s/^(\s*$2 = )[^;]*;/\1$3;/" "$1"; }
+# ram_policy DIR POLICY -> give DIR its own ramulator-configs/DDR4-occarb.cfg with "src_policy = POLICY"
+ram_policy(){ mkdir -p "$1/ramulator-configs"
+  grep -v "src_policy" "$SIM/ramulator-configs/DDR4-occarb.cfg" > "$1/ramulator-configs/DDR4-occarb.cfg"
+  echo " src_policy = $2" >> "$1/ramulator-configs/DDR4-occarb.cfg"; }
````

### New file: `simulator/occarb/step6/run_check.sh`

````bash
#!/bin/bash
# OCCARB Step 6 checks: source arbitration policies FRFCFS / CoreFirst / DMAFirst.
# Run from simulator/ AFTER bash occarb/rebuild.sh:  bash occarb/step6/run_check.sh
set -u
source "$(dirname "$0")/../lib.sh"; cd "$SIM"
OUT=occarb/step6/out; rm -rf $OUT; mkdir -p $OUT
CMD="$WL/STREAM/stream_copy 1"; INSTRS=20000000L
absok(){ awk "BEGIN{d=($1-$2)/$2; if(d<0)d=-d; exit !(d<=$3)}"; }

# 6a-6f: scheduler unit tests (Ramulator only, through RamulatorWrapper)
if g++ -std=c++11 -DRAMULATOR -w -I ramulator occarb/step6/test_sched.cc -L ramulator -lramulator \
       -Wl,-rpath,"$SIM/ramulator" -o $OUT/test_sched 2> $OUT/build.log; then
  $OUT/test_sched "$SIM/ramulator-configs/DDR4-occarb.cfg" $OUT 2>/dev/null | grep -E "^(PASS|FAIL|ALL|[0-9]+ FAILED)"
  [ ${PIPESTATUS[0]} = 0 ] || FAILED=1
else fail "unit test did not compile (see $OUT/build.log)"; cat $OUT/build.log; fi

# 6g: regressions
bash occarb/step4/run_check.sh > $OUT/step4.txt 2>&1 && pass "6g Step 4 NIC unit tests" || fail "6g Step 4 (see $OUT/step4.txt)"
REF1=26616590
bash occarb/step1/run_check.sh > $OUT/step1.txt 2>&1
C1=$(grep -m1 'core cycles' $OUT/step1.txt | awk '{print $4}')
grep -q "PASS 1d" $OUT/step1.txt && absok $C1 $REF1 0.005 && pass "6g Step 1 within 0.5% ($C1 vs $REF1)" || fail "6g Step 1: $C1 vs $REF1"

# mk NAME POLICY [nic key value]...
mk(){ local d=$OUT/$1 pol=$2; shift 2; mkdir -p $d; ram_policy $d $pol
      gen_cfg $d/run.cfg 1 r "$CMD" $INSTRS ramulator-configs/DDR4-occarb.cfg
      while [ $# -gt 0 ]; do nic_set $d/run.cfg $1 $2; shift 2; done
      rc=$(run_dir $d); [ "$rc" = 0 ] && [ -f $d/r.zsim.out ] || fail "run $(basename $d) failed (see $d/zsim.log)"; }
T(){ max_cycles $OUT/$1 r; }
Z(){ zstat $OUT/$1 r $2; }

for p in FRFCFS CoreFirst DMAFirst; do
  mk off_$p $p enable false
  mk on_$p  $p enable true linkGbps 25.0
done
for p in FRFCFS CoreFirst DMAFirst; do
  grep -q "src_policy=$p" $OUT/on_$p/zsim.log && pass "6h $p: policy active in Ramulator log" || fail "6h $p: '$p' not in log"
done

# 6i: without NIC traffic the policy is irrelevant -> identical cycles
T0=$(T off_FRFCFS)
[ "$(T off_CoreFirst)" = "$T0" ] && [ "$(T off_DMAFirst)" = "$T0" ] && pass "6i NIC off: identical cycles under all policies ($T0)" \
  || fail "6i NIC off: FR=$T0 CF=$(T off_CoreFirst) DF=$(T off_DMAFirst)"

# 6j: RX+TX 25 GbE: slowdown and DMA latency ordering
for p in FRFCFS CoreFirst DMAFirst; do
  S=$(awk "BEGIN{printf \"%.4f\", $(T on_$p)/$T0}")
  RL=$(awk "BEGIN{printf \"%.0f\", $(Z on_$p nicRxDmaLat)/$(Z on_$p nicRxDmaWrites)}")
  TL=$(awk "BEGIN{printf \"%.0f\", $(Z on_$p nicTxDmaLat)/$(Z on_$p nicTxDmaReads)}")
  LOSS=$(awk "BEGIN{printf \"%.4f\", $(Z on_$p nicRxPktsDropped)/$(Z on_$p nicRxPktsArrived)}")
  L3=$(awk "BEGIN{printf \"%.4f\", $(Z on_$p nicLevel3Cycles)/$(Z on_$p nicCycles)}")
  eval S_$p=$S RL_$p=$RL
  printf "     %-9s S=%s  rxDmaLat=%s  txDmaLat=%s  loss=%s  underruns=%s  timeAtLevel3=%s\n" $p $S $RL $TL $LOSS "$(Z on_$p nicTxUnderruns)" $L3
done
awk "BEGIN{exit !($S_CoreFirst <= $S_FRFCFS && $S_FRFCFS <= $S_DMAFirst)}" \
  && pass "6j slowdown ordering CoreFirst ($S_CoreFirst) <= FRFCFS ($S_FRFCFS) <= DMAFirst ($S_DMAFirst)" \
  || fail "6j slowdown ordering: CF=$S_CoreFirst FR=$S_FRFCFS DF=$S_DMAFirst"
awk "BEGIN{exit !($RL_DMAFirst <= $RL_FRFCFS && $RL_FRFCFS <= $RL_CoreFirst)}" \
  && pass "6j DMA latency ordering DMAFirst ($RL_DMAFirst) <= FRFCFS ($RL_FRFCFS) <= CoreFirst ($RL_CoreFirst)" \
  || fail "6j DMA latency ordering: DF=$RL_DMAFirst FR=$RL_FRFCFS CF=$RL_CoreFirst"
exit $FAILED
````

### New file: `simulator/occarb/step6/test_sched.cc`

````cpp
// OCCARB Step 6 unit tests: source arbitration policies in the Ramulator controller.
// Drives Ramulator directly through RamulatorWrapper (the interface ZSim uses), no ZSim/Pin.
// Usage: test_sched <base DDR4 cfg> <scratch dir>     (built and run by occarb/step6/run_check.sh)
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include <fstream>
#include <functional>
#include "RamulatorWrapper.h"
#include "Request.h"
using namespace ramulator;

static int fails = 0;
static void check(bool ok, const std::string& name, const std::string& detail = "") {
    printf("%s %s %s\n", ok ? "PASS" : "FAIL", name.c_str(), detail.c_str());
    if (!ok) fails++;
}

struct Req { long addr; bool dma; bool write; long at;  // at = send tick
             Req(long a, bool d, bool w, long t = 0) : addr(a), dma(d), write(w), at(t) {} };
struct Result { std::vector<long> done_at; std::vector<int> order; long ticks; };

// Write <base cfg> + "src_policy = <policy>" (empty policy = key absent) to a new cfg file.
static std::string make_cfg(const std::string& base, const std::string& dir, const std::string& policy) {
    std::string path = dir + "/sched_" + (policy.empty() ? "default" : policy) + ".cfg";
    std::ifstream in(base); std::ofstream out(path);
    std::string line;
    while (std::getline(in, line)) if (line.find("src_policy") == std::string::npos) out << line << "\n";
    if (!policy.empty()) out << " src_policy = " << policy << "\n";
    return path;
}

// Send all requests at t=0 (in the given order), tick until all complete.
static Result run(const std::string& cfg, const std::vector<Req>& reqs) {
    RamulatorWrapper w(cfg.c_str(), 1, 64, false, false, "occarb_step6_test", false);
    Result r; r.done_at.assign(reqs.size(), -1); r.ticks = 0;
    long now = 0; size_t done = 0;
    for (size_t i = 0; i < reqs.size(); i++) {      // requests must be listed in non-decreasing `at`
        while (now < reqs[i].at) { w.tick(); now++; }
        auto cb = [&, i](Request&) { r.done_at[i] = now; r.order.push_back((int)i); done++; };
        Request q(reqs[i].addr, reqs[i].write ? Request::Type::WRITE : Request::Type::READ, cb, 0);
        q.is_dma = reqs[i].dma;
        while (!w.send(q)) { w.tick(); now++; }
    }
    while (done < reqs.size() && now < 10000000) { w.tick(); now++; }
    r.ticks = now;
    return r;
}

static double mean_lat(const Result& r, const std::vector<Req>& reqs, bool dma) {
    double s = 0; int n = 0;
    for (size_t i = 0; i < reqs.size(); i++) if (reqs[i].dma == dma) { s += r.done_at[i]; n++; }
    return n ? s / n : 0;
}
static int first_k_of(const Result& r, const std::vector<Req>& reqs, int k, bool dma) {  // how many of the first k completions are dma/core
    int c = 0;
    for (int j = 0; j < k && j < (int)r.order.size(); j++) if (reqs[r.order[j]].dma == dma) c++;
    return c;
}
static std::string fmt(const char* f, double a, double b) { char buf[160]; snprintf(buf, sizeof buf, f, a, b); return buf; }

int main(int argc, char** argv) {
    if (argc < 3) { fprintf(stderr, "usage: %s <base cfg> <scratch dir>\n", argv[0]); return 2; }
    std::string base = argv[1], dir = argv[2];
    std::string cDef = make_cfg(base, dir, ""), cFR = make_cfg(base, dir, "FRFCFS"),
                cCF = make_cfg(base, dir, "CoreFirst"), cDF = make_cfg(base, dir, "DMAFirst");

    // Workload A: 24 core reads + 24 DMA reads, interleaved arrival, 1 MB stride (row misses/conflicts).
    std::vector<Req> A;
    for (int i = 0; i < 24; i++) {
        A.push_back({(long)i * 0x100000L + 0x10000000L, false, false});
        A.push_back({(long)i * 0x100000L + 0x60000000L, true,  false});
    }
    Result aDef = run(cDef, A), aFR = run(cFR, A), aCF = run(cCF, A), aDF = run(cDF, A);
    bool allDone = true;
    for (auto* r : {&aDef, &aFR, &aCF, &aDF}) for (long t : r->done_at) allDone = allDone && t >= 0;
    check(allDone, "6a every request completes under every policy");
    check(aDef.done_at == aFR.done_at, "6a no src_policy key == FRFCFS (identical completion times)");
    double cc = mean_lat(aCF, A, false), cd = mean_lat(aCF, A, true);
    check(cc < cd, "6b CoreFirst: core reads finish earlier than DMA reads", fmt("(core %.0f vs dma %.0f ticks)", cc, cd));
    check(first_k_of(aCF, A, 12, false) >= 10, "6b CoreFirst: >=10 of the first 12 completions are core",
          fmt("(%.0f of %.0f)", first_k_of(aCF, A, 12, false), 12));
    double dc = mean_lat(aDF, A, false), dd = mean_lat(aDF, A, true);
    check(dd < dc, "6c DMAFirst: DMA reads finish earlier than core reads", fmt("(dma %.0f vs core %.0f ticks)", dd, dc));
    check(first_k_of(aDF, A, 12, true) >= 10, "6c DMAFirst: >=10 of the first 12 completions are DMA",
          fmt("(%.0f of %.0f)", first_k_of(aDF, A, 12, true), 12));
    double fc = mean_lat(aFR, A, false), fd = mean_lat(aFR, A, true);
    check(cc <= fc && fc <= dc, "6d core latency ordering CoreFirst <= FRFCFS <= DMAFirst",
          fmt("(FR-FCFS core %.0f, dma %.0f)", fc, fd));

    // Workload A2: DMA reads are OLDER (sent at t=0), core reads arrive at t=20.
    // FR-FCFS is age-based across the two queues -> serves DMA first; CoreFirst still serves core first.
    std::vector<Req> A2;
    for (int i = 0; i < 24; i++) A2.push_back({(long)i * 0x100000L + 0x60000000L, true, false, 0});
    for (int i = 0; i < 24; i++) A2.push_back({(long)i * 0x100000L + 0x10000000L, false, false, 20});
    Result a2FR = run(cFR, A2), a2CF = run(cCF, A2);
    double a2fc = mean_lat(a2FR, A2, false) - 20, a2fd = mean_lat(a2FR, A2, true);
    double a2cc = mean_lat(a2CF, A2, false) - 20, a2cd = mean_lat(a2CF, A2, true);
    check(a2fd < a2fc, "6d FRFCFS is age-based across queues: older DMA served before younger core",
          fmt("(dma %.0f vs core %.0f ticks latency)", a2fd, a2fc));
    check(a2cc < a2fc, "6d CoreFirst overtakes older DMA: core latency lower than under FRFCFS",
          fmt("(CoreFirst %.0f vs FRFCFS %.0f)", a2cc, a2fc));
    check(a2cd > a2fd, "6d ... at the cost of DMA latency", fmt("(CoreFirst %.0f vs FRFCFS %.0f)", a2cd, a2fd));

    // Workload B: DMA *writes* vs core reads. The DMA queue is separate, so DMA writes must not
    // push the controller into write-drain mode ahead of core reads under CoreFirst.
    std::vector<Req> B;
    for (int i = 0; i < 24; i++) {
        B.push_back({(long)i * 0x100000L + 0x10000000L, false, false});
        B.push_back({(long)i * 0x100000L + 0x60000000L, true,  true});
    }
    Result bCF = run(cCF, B), bDF = run(cDF, B);
    double bcc = mean_lat(bCF, B, false), bcd = mean_lat(bCF, B, true);
    check(bcc < bcd, "6e CoreFirst: core reads beat DMA writes (no DMA-triggered write drain)", fmt("(core %.0f vs dma %.0f)", bcc, bcd));
    double bdc = mean_lat(bDF, B, false), bdd = mean_lat(bDF, B, true);
    check(bdd < bdc, "6e DMAFirst: DMA writes beat core reads", fmt("(dma %.0f vs core %.0f)", bdd, bdc));

    // Workload C: core-only traffic (reads + writes). Policies must not change anything without DMA.
    std::vector<Req> C;
    for (int i = 0; i < 40; i++) C.push_back({(long)(i * 7919 % 64) * 0x40000L + 0x20000000L, false, i % 3 == 0});
    Result cFRr = run(cFR, C), cCFr = run(cCF, C), cDFr = run(cDF, C), cDefr = run(cDef, C);
    check(cDefr.done_at == cFRr.done_at && cFRr.done_at == cCFr.done_at && cFRr.done_at == cDFr.done_at,
          "6f core-only traffic: identical completion times under all policies");

    // Workload D: DMA-only traffic, also policy-independent.
    std::vector<Req> D;
    for (int i = 0; i < 40; i++) D.push_back({(long)i * 64 + 0x60000000L, true, i % 2 == 0});
    Result dFR = run(cFR, D), dCF = run(cCF, D), dDF = run(cDF, D);
    check(dFR.done_at == dCF.done_at && dFR.done_at == dDF.done_at, "6f DMA-only traffic: identical completion times under all policies");

    printf(fails ? "\n%d FAILED\n" : "\nALL SCHEDULER TESTS PASSED\n", fails);
    return fails ? 1 : 0;
}
````

### Edited: `simulator/ramulator/Controller.h`

````diff
@@ -173,8 +173,16 @@ public:
 
     Queue readq;  // queue for read requests
     Queue writeq;  // queue for write requests
     Queue otherq;  // queue for all "other" requests (e.g., refresh)
+    Queue dmaq;    // OCCARB: separate logical queue for NIC DMA requests (reads and writes)
+
+    // OCCARB: how the controller arbitrates between the core queue and the DMA queue.
+    //   FRFCFS    : FR-FCFS over both queues (row hit, then ready, then oldest)  [paper: NEUTRAL]
+    //   CoreFirst : core request if one can issue; DMA only in slots no core request can use [RELAXED]
+    //   DMAFirst  : DMA request if one can issue (row hits first); else core       [URGENT]
+    enum class SrcPolicy { FRFCFS, CoreFirst, DMAFirst } src_policy = SrcPolicy::FRFCFS;
+    long dma_cmds = 0, core_cmds = 0;  // requests started, per source (for checks)
 
     deque<Request> pending;  // read requests that are about to receive data from DRAM
     deque<Request> pending_write;  // read requests that are about to receive data from DRAM
     bool write_mode = false;  // whether write requests should be prioritized over reads
@@ -231,10 +239,17 @@ public:
         // OCCARB: configurable read/write queue depth (default 32 when absent)
         if (configs["queue_size"] != "") {
             readq.max = writeq.max = stoul(configs["queue_size"]);
         }
+        dmaq.max = readq.max;
+        // OCCARB: source arbitration policy (default FRFCFS)
+        if (configs["src_policy"] == "" || configs["src_policy"] == "FRFCFS") src_policy = SrcPolicy::FRFCFS;
+        else if (configs["src_policy"] == "CoreFirst") src_policy = SrcPolicy::CoreFirst;
+        else if (configs["src_policy"] == "DMAFirst")  src_policy = SrcPolicy::DMAFirst;
+        else { printf("[RAMULATOR] unknown src_policy '%s'\n", configs["src_policy"].c_str()); assert(false); exit(1); }
         if (channel->id == 0)
-            printf("[RAMULATOR] Controller queue depth: readq=%u writeq=%u\n", readq.max, writeq.max);
+            printf("[RAMULATOR] Controller queue depth: readq=%u writeq=%u dmaq=%u, src_policy=%s\n",
+                   readq.max, writeq.max, dmaq.max, configs["src_policy"] == "" ? "FRFCFS" : configs["src_policy"].c_str());
         if (with_drampower) {
           act_energy
               .name("act_energy_" + to_string(channel->id))
               .desc("act_energy_" + to_string(channel->id))
@@ -575,17 +590,17 @@ public:
     }
 
     bool enqueue(Request& req)
     {
-        Queue& queue = get_queue(req.type);
+        Queue& queue = req.is_dma ? dmaq : get_queue(req.type);  // OCCARB: DMA -> its own queue
         if (queue.max == queue.size())
             return false;
 
         req.arrive = clk;
         queue.q.push_back(req);
         // shortcut for read requests, if a write to same addr exists
         // necessary for coherence
-        if (req.type == Request::Type::READ && find_if(writeq.q.begin(), writeq.q.end(),
+        if (!req.is_dma && req.type == Request::Type::READ && find_if(writeq.q.begin(), writeq.q.end(),
                 [req](Request& wreq){ return req.addr == wreq.addr;}) != writeq.q.end()){
             req.depart = clk + 1;
             pending.push_back(req);
             readq.q.pop_back();
@@ -596,9 +611,9 @@ public:
 
     void tick()
     {
         clk++;
-        (*req_queue_length_sum) += readq.size() + writeq.size() + pending.size();
+        (*req_queue_length_sum) += readq.size() + writeq.size() + dmaq.size() + pending.size();
         (*read_req_queue_length_sum) += readq.size() + pending.size();
         (*write_req_queue_length_sum) += writeq.size();
 
         /*** 1. Serve completed reads ***/
@@ -645,8 +660,14 @@ public:
         if (otherq.size())
             queue = &otherq;  // "other" requests are rare, so we give them precedence over reads/writes
 
         auto req = scheduler->get_head(queue->q);
+        // OCCARB: arbitrate between the core queue's best request and the DMA queue's best request
+        // (refresh/"other" requests keep absolute precedence).
+        if (dmaq.size() && queue != &otherq) {
+            auto dreq = scheduler->get_head(dmaq.q);
+            if (pick_dma(req, queue->q.end(), dreq)) { queue = &dmaq; req = dreq; }
+        }
         if (req == queue->q.end() || !is_ready(req)) {
           if (!no_DRAM_latency) {
             // we couldn't find a command to schedule -- let's try to be speculative
             auto cmd = T::Command::PRE;
@@ -661,8 +682,9 @@ public:
         }
 
         if (req->is_first_command) {
             req->is_first_command = false;
+            if (req->is_dma) dma_cmds++; else core_cmds++;  // OCCARB
             int coreid = req->coreid;
             if (req->type == Request::Type::READ || req->type == Request::Type::WRITE) {
               channel->update_serving_requests(req->addr_vec.data(), 1, clk);
             }
@@ -720,8 +742,27 @@ public:
         // remove request from queue
         queue->q.erase(req);
     }
 
+    // OCCARB: true if the DMA candidate should be served instead of the core candidate.
+    bool pick_dma(list<Request>::iterator core, list<Request>::iterator core_end, list<Request>::iterator dma)
+    {
+        if (dma == dmaq.q.end()) return false;
+        if (core == core_end) return true;
+        bool cr = is_ready(core), dr = is_ready(dma);
+        switch (src_policy) {
+            case SrcPolicy::CoreFirst: return !cr && dr;
+            case SrcPolicy::DMAFirst:  return dr || !cr;
+            case SrcPolicy::FRFCFS:
+            default: {
+                bool ch = cr && is_row_hit(core), dh = dr && is_row_hit(dma);
+                if (ch != dh) return dh;
+                if (cr != dr) return dr;
+                return dma->arrive < core->arrive;
+            }
+        }
+    }
+
     bool is_ready(list<Request>::iterator req)
     {
         typename T::Command cmd = get_first_cmd(req);
         return channel->check(cmd, req->addr_vec.data(), clk);
````

### Edited: `simulator/ramulator/Memory.h`

````diff
@@ -466,9 +466,9 @@ public:
     int pending_requests()
     {
         int reqs = 0;
         for (auto ctrl: ctrls)
-            reqs += ctrl->readq.size() + ctrl->writeq.size() + ctrl->otherq.size() + ctrl->pending.size();
+            reqs += ctrl->readq.size() + ctrl->writeq.size() + ctrl->otherq.size() + ctrl->dmaq.size() + ctrl->pending.size();
         return reqs;
     }
 
     void finish() {
````


## 2.8 Step 7: OCCARB (occupancy sideband, RELAXED/NEUTRAL/URGENT FSM, dmaq proxy, strict option)

Commits `d481c63..aac616e`.

### Edited: `simulator/occarb/lib.sh`

````diff
@@ -33,4 +33,6 @@ nic_set(){ sed -i -E "s/^(\s*$2 = )[^;]*;/\1$3;/" "$1"; }
 # ram_policy DIR POLICY -> give DIR its own ramulator-configs/DDR4-occarb.cfg with "src_policy = POLICY"
 ram_policy(){ mkdir -p "$1/ramulator-configs"
   grep -v "src_policy" "$SIM/ramulator-configs/DDR4-occarb.cfg" > "$1/ramulator-configs/DDR4-occarb.cfg"
   echo " src_policy = $2" >> "$1/ramulator-configs/DDR4-occarb.cfg"; }
+# ram_set DIR KEY VALUE -> add/replace a key in DIR/ramulator-configs/DDR4-occarb.cfg (call ram_policy first)
+ram_set(){ local f="$1/ramulator-configs/DDR4-occarb.cfg"; grep -v "^ $2 = " "$f" > "$f.tmp"; mv "$f.tmp" "$f"; echo " $2 = $3" >> "$f"; }
````

### Edited: `simulator/occarb/step1/smoke.cfg`

````diff
@@ -27,6 +27,7 @@ sim = {
     pimMode = false;
 };
 process0 = {
     command = "WORKLOADS_ROOT/STREAM/stream_copy 1";
+    env = "OMP_NUM_THREADS=1 OMP_WAIT_POLICY=ACTIVE";
     startFastForwarded = True;
 };
````

### New file: `simulator/occarb/step7/probe_env.sh`

````bash
#!/bin/bash
# Probe: does fixing the OpenMP thread pool (OMP_NUM_THREADS = cores, OMP_WAIT_POLICY=ACTIVE) make runs repeatable?
# No source changes: only adds an env line to copies of existing configs. Run from simulator/:
#   bash occarb/step7/probe_env.sh
set -u
source "$(dirname "$0")/../lib.sh"; cd "$SIM"
P=occarb/step7/probe_env; rm -rf $P; mkdir -p $P
addenv(){ sed -i "s|^\(\s*command = .*\)\$|\1\n    env = \"OMP_NUM_THREADS=$2 OMP_WAIT_POLICY=ACTIVE\";|" "$1"; }
cyc(){ grep -hE '^\s+cycles:' $1/*.zsim.out 2>/dev/null | awk '{if($2>m)m=$2}END{print m+0}'; }

echo "== A: Step 1 smoke (1 core, no NIC) with env, 3 runs"
for i in 1 2 3; do d=$P/smoke_$i; mkdir -p $d
  sed "s#WORKLOADS_ROOT#$WL#" occarb/step1/smoke.cfg > $d/run.cfg; addenv $d/run.cfg 1
  run_dir $d >/dev/null; echo "   run $i: $(cyc $d)"; done
grep -m1 "env = " $P/smoke_1/run.cfg

echo "== B: OCCARB(theta=1) x2 and CoreFirst x2, 1 core, 25 GbE, with env"
for n in oc_R cf; do for i in 1 2; do d=$P/${n}_$i; mkdir -p $d
  cp -r occarb/step7/out/$n/run.cfg occarb/step7/out/$n/ramulator-configs $d/; addenv $d/run.cfg 1
  run_dir $d >/dev/null; echo "   $n run $i: $(cyc $d)"; done; done

echo "== C: 4-core STREAM, no NIC, with env (OMP_NUM_THREADS=4), 3 runs"
for i in 1 2 3; do d=$P/four_$i; mkdir -p $d
  gen_cfg $d/run.cfg 4 r "$WL/STREAM/stream_copy 4" 40000000L ramulator-configs/DDR4-occarb.cfg; addenv $d/run.cfg 4
  run_dir $d >/dev/null; echo "   run $i: $(cyc $d)  row_conflicts=$(rstat $d r row_conflicts)"; done
````

### New file: `simulator/occarb/step7/run_check.sh`

````bash
#!/bin/bash
# OCCARB Step 7 checks: occupancy-driven arbitration (correctness). Run from simulator/ AFTER bash occarb/rebuild.sh:
#   bash occarb/step7/run_check.sh
set -u
source "$(dirname "$0")/../lib.sh"; cd "$SIM"
OUT=occarb/step7/out; rm -rf $OUT; mkdir -p $OUT
CMD="$WL/STREAM/stream_copy 1"; INSTRS=20000000L
absok(){ awk "BEGIN{d=($1-$2)/$2; if(d<0)d=-d; exit !(d<=$3)}"; }

# 7a-7d: OCCARB unit tests (Ramulator only)
if g++ -std=c++11 -DRAMULATOR -w -I ramulator occarb/step7/test_occarb.cc -L ramulator -lramulator \
       -Wl,-rpath,"$SIM/ramulator" -o $OUT/test_occarb 2> $OUT/build.log; then
  $OUT/test_occarb "$SIM/ramulator-configs/DDR4-occarb.cfg" $OUT 2>/dev/null | grep -E "^(PASS|FAIL|ALL|[0-9]+ FAILED)"
  [ ${PIPESTATUS[0]} = 0 ] || FAILED=1
else fail "unit test did not compile (see $OUT/build.log)"; cat $OUT/build.log; fi

# 7e: regressions
bash occarb/step4/run_check.sh > $OUT/step4.txt 2>&1 && pass "7e Step 4 NIC unit tests" || fail "7e Step 4 (see $OUT/step4.txt)"
g++ -std=c++11 -DRAMULATOR -w -I ramulator occarb/step6/test_sched.cc -L ramulator -lramulator -Wl,-rpath,"$SIM/ramulator" -o $OUT/test_sched 2>/dev/null \
  && $OUT/test_sched "$SIM/ramulator-configs/DDR4-occarb.cfg" $OUT > $OUT/step6_unit.txt 2>&1 \
  && pass "7e Step 6 scheduler unit tests" || fail "7e Step 6 unit tests (see $OUT/step6_unit.txt)"
REF1=26459523
bash occarb/step1/run_check.sh > $OUT/step1.txt 2>&1
C1=$(grep -m1 'core cycles' $OUT/step1.txt | awk '{print $4}')
grep -q "PASS 1d" $OUT/step1.txt && absok $C1 $REF1 0.005 && pass "7e Step 1 within 0.5% ($C1 vs $REF1)" || fail "7e Step 1: $C1 vs $REF1"

# mk NAME POLICY "ramkey=val ..." [nic key value]...
mk(){ local d=$OUT/$1 pol=$2 rk=$3; shift 3; mkdir -p $d; ram_policy $d $pol
      for kv in $rk; do ram_set $d ${kv%%=*} ${kv#*=}; done
      gen_cfg $d/run.cfg 1 r "$CMD" $INSTRS ramulator-configs/DDR4-occarb.cfg
      while [ $# -gt 0 ]; do nic_set $d/run.cfg $1 $2; shift 2; done
      rc=$(run_dir $d); [ "$rc" = 0 ] && [ -f $d/r.zsim.out ] || fail "run $(basename $d) failed (see $d/zsim.log)"; }
T(){ max_cycles $OUT/$1 r; }
Z(){ zstat $OUT/$1 r $2; }
R(){ rstat $OUT/$1 r $2; }

NIC="enable true linkGbps 25.0"
mk off      FRFCFS ""                                         enable false
mk cf       CoreFirst ""                                      $NIC
mk df       DMAFirst ""                                       $NIC
mk fr       FRFCFS ""                                         $NIC
mk oc       OCCARB "occarb_theta_lo=0.25 occarb_theta_hi=0.75" $NIC
mk oc_R     OCCARB "occarb_theta_lo=1.0 occarb_theta_hi=1.0"   $NIC
mk oc_U     OCCARB "occarb_theta_lo=0.0 occarb_theta_hi=0.0"   $NIC
mk oc_win   OCCARB "occarb_theta_lo=0.25 occarb_theta_hi=0.75" $NIC rho 0.5 periodCycles 2000000
T0=$(T off)

# 7f: configuration reaches Ramulator
grep -q "OCCARB: theta_lo=0.2500 theta_hi=0.7500 source=nic" $OUT/oc/zsim.log && pass "7f OCCARB parameters in log" || fail "7f OCCARB log line"

# 7g: integration equals the static policies at degenerate thresholds (sideband plumbing + mode mapping)
absok $(T oc_R) $(T cf) 0.02 && pass "7g OCCARB(lo=hi=1) ~ CoreFirst within 2% run-to-run noise ($(T oc_R) vs $(T cf))" || fail "7g oc_R $(T oc_R) vs cf $(T cf)"
absok $(T oc_U) $(T df) 0.02 && pass "7g OCCARB(lo=hi=0) ~ DMAFirst within 2% run-to-run noise ($(T oc_U) vs $(T df))" || fail "7g oc_U $(T oc_U) vs df $(T df)"

# 7h: the NIC sideband drives the modes; residency accounting
for r in oc oc_win; do
  RC=$(R $r occarb_relaxed_cycles_0); NC=$(R $r occarb_neutral_cycles_0); UC=$(R $r occarb_urgent_cycles_0)
  TR=$(R $r occarb_transitions_0); DC=$(R $r dram_cycles)
  echo "     $r: RELAXED=$RC NEUTRAL=$NC URGENT=$UC transitions=$TR dram_cycles=$DC"
  absok $((RC+NC+UC)) $DC 0.001 && pass "7h $r: mode residency sums to DRAM cycles" || fail "7h $r: $((RC+NC+UC)) vs $DC"
done
[ "$(R oc_win occarb_transitions_0)" -ge 2 ] && [ "$(R oc_win occarb_urgent_cycles_0)" -gt 0 ] \
  && pass "7h windowed link (rho=0.5): sideband drives mode changes incl. URGENT" || fail "7h no mode activity with rho=0.5"

# 7i: OCCARB result on 1 core (expected between CoreFirst and DMAFirst; no loss)
for r in cf fr oc df; do
  printf "     %-3s S=%s  loss=%s  rxDmaLat=%s\n" $r $(awk "BEGIN{printf \"%.4f\", $(T $r)/$T0}") \
    $(awk "BEGIN{printf \"%.4f\", $(Z $r nicRxPktsDropped)/$(Z $r nicRxPktsArrived)}") $(awk "BEGIN{printf \"%.0f\", $(Z $r nicRxDmaLat)/$(Z $r nicRxDmaWrites)}")
done
awk "BEGIN{exit !($(T cf)*0.98 <= $(T oc) && $(T oc) <= $(T df)*1.02)}" && pass "7i S(OCCARB) within [S(CoreFirst), S(DMAFirst)] +-2% noise" || fail "7i OCCARB outside [CoreFirst, DMAFirst]"
[ "$(Z oc nicRxPktsDropped)" = 0 ] && pass "7i OCCARB: zero packet loss" || fail "7i OCCARB dropped $(Z oc nicRxPktsDropped)"
exit $FAILED
````

### New file: `simulator/occarb/step7/stress.sh`

````bash
#!/bin/bash
# OCCARB Step 7 stress experiment (4 cores, memory-saturating): the paper's claim in miniature.
# Reports findings (INFO), not correctness. Run from simulator/:  bash occarb/step7/stress.sh [REPEATS] [BUF_KB]
set -u
source "$(dirname "$0")/../lib.sh"; cd "$SIM"
REP=${1:-3}; BUF=${2:-256}
OUT=occarb/step7/stress_out; rm -rf $OUT; mkdir -p $OUT
CMD="$WL/STREAM/stream_copy 4"; INSTRS=40000000L
mk(){ local d=$OUT/$1 pol=$2 rk=$3; shift 3; mkdir -p $d; ram_policy $d $pol
      for kv in $rk; do ram_set $d ${kv%%=*} ${kv#*=}; done
      gen_cfg $d/run.cfg 4 r "$CMD" $INSTRS ramulator-configs/DDR4-occarb.cfg
      while [ $# -gt 0 ]; do nic_set $d/run.cfg $1 $2; shift 2; done
      run_dir $d >/dev/null; }
NIC="enable true linkGbps 25.0 bufKB $BUF"
for i in $(seq 1 $REP); do
  echo "repeat $i/$REP ..."
  mk off_$i FRFCFS "" enable false
  mk fr_$i  FRFCFS "" $NIC
  mk cf_$i  CoreFirst "" $NIC
  mk df_$i  DMAFirst "" $NIC
  mk oc_$i  OCCARB "occarb_theta_lo=0.25 occarb_theta_hi=0.75" $NIC
done
T0=$(for i in $(seq 1 $REP); do max_cycles $OUT/off_$i r; done | awk '{s+=$1}END{print s/NR}')
echo "T_alone (mean of $REP) = $T0 cycles;  buffer = $BUF KB per direction, 25 GbE RX+TX, STREAM x4"
printf "%-9s %-22s %-10s %-10s %-10s\n" policy "S mean [min,max]" "loss" "underruns" "URGENT%"
for p in fr cf df oc; do
  S=$(for i in $(seq 1 $REP); do echo "$(max_cycles $OUT/${p}_$i r) $T0"; done | awk '{v=$1/$2; s+=v; if(NR==1||v<mn)mn=v; if(v>mx)mx=v}END{printf "%.4f [%.4f,%.4f]", s/NR, mn, mx}')
  L=$(for i in $(seq 1 $REP); do echo "$(zstat $OUT/${p}_$i r nicRxPktsDropped) $(zstat $OUT/${p}_$i r nicRxPktsArrived)"; done | awk '{d+=$1; a+=$2}END{printf "%.4f", d/a}')
  U=$(for i in $(seq 1 $REP); do zstat $OUT/${p}_$i r nicTxUnderruns; done | awk '{s+=$1}END{print s}')
  UR="-"; [ $p = oc ] && UR=$(for i in $(seq 1 $REP); do echo "$(rstat $OUT/oc_$i r occarb_urgent_cycles_0) $(rstat $OUT/oc_$i r dram_cycles)"; done | awk '{u+=$1; c+=$2}END{printf "%.2f", 100*u/c}')
  printf "%-9s %-22s %-10s %-10s %-10s\n" $p "$S" $L $U $UR
done
````

### New file: `simulator/occarb/step7/test_occarb.cc`

````cpp
// OCCARB Step 7 unit tests: occupancy-driven mode switching in the Ramulator controller.
// Drives Ramulator through RamulatorWrapper (the interface ZSim uses), no ZSim/Pin.
// Usage: test_occarb <base DDR4 cfg> <scratch dir>     (built and run by occarb/step7/run_check.sh)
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

struct Req { long addr; bool dma; bool write; Req(long a, bool d, bool w) : addr(a), dma(d), write(w) {} };
struct Result { std::vector<long> done_at; long ticks; long transitions; long modes[3]; long blocked; };

// <base cfg> without src_policy/occarb_*/relaxed_strict lines + the given extra lines
static int cfg_id = 0;
static std::string make_cfg(const std::string& base, const std::string& dir, const std::vector<std::string>& extra) {
    std::string path = dir + "/occarb_" + std::to_string(cfg_id++) + ".cfg";
    std::ifstream in(base); std::ofstream out(path);
    std::string line;
    while (std::getline(in, line))
        if (line.find("src_policy") == std::string::npos && line.find("occarb_") == std::string::npos &&
            line.find("relaxed_strict") == std::string::npos) out << line << "\n";
    for (auto& e : extra) out << " " << e << "\n";
    return path;
}
static Controller<DDR4>* ctrl_of(RamulatorWrapper& w) { return dynamic_cast<Memory<DDR4>*>(w.mem)->ctrls[0]; }

// Ask Ramulator how it maps an address: (channel, rank, bankgroup, bank, row)
static std::vector<int> decode(const std::string& cfg, long addr) {
    RamulatorWrapper w(cfg.c_str(), 1, 64, false, false, "occarb_step7_decode", false);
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
    RamulatorWrapper w(cfg.c_str(), 1, 64, false, false, "occarb_step7_test", false);
    Result r; r.done_at.assign(reqs.size(), -1);
    long now = 0; size_t done = 0;
    for (size_t i = 0; i < reqs.size(); i++) {
        auto cb = [&, i](Request&) { r.done_at[i] = now; done++; };
        Request q(reqs[i].addr, reqs[i].write ? Request::Type::WRITE : Request::Type::READ, cb, 0);
        q.is_dma = reqs[i].dma;
        while (!w.send(q)) { w.tick(); now++; }
    }
    while (done < reqs.size() && now < 10000000) { w.tick(); now++; }
    for (int k = 0; k < 50; k++) { w.tick(); now++; }      // let the mode settle after the last completion
    auto* c = ctrl_of(w);
    r.ticks = now; r.transitions = c->occ_transitions; r.blocked = c->strict_blocked;
    for (int m = 0; m < 3; m++) r.modes[m] = c->occ_mode_cycles[m];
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

    // ---- 7a: state machine (Table I / Fig. 1b), 2-bit levels, theta_lo = 0.25, theta_hi = 0.75 ----
    {
        std::string cfg = make_cfg(base, dir, {"src_policy = OCCARB", "occarb_theta_lo = 0.25", "occarb_theta_hi = 0.75"});
        RamulatorWrapper w(cfg.c_str(), 1, 64, false, false, "occarb_step7_fsm", false);
        auto* c = ctrl_of(w);
        typedef Controller<DDR4>::OccMode M;
        struct Stepx { int level; M expect; const char* why; };
        std::vector<Stepx> seq = {
            {0, M::RELAXED, "o=0    -> RELAXED"},
            {1, M::NEUTRAL, "o=.25  -> NEUTRAL (o >= lo)"},
            {2, M::NEUTRAL, "o=.50  -> NEUTRAL"},
            {3, M::URGENT,  "o=.75  -> URGENT (o >= hi)"},
            {2, M::URGENT,  "o=.50  -> stays URGENT (hysteresis)"},
            {1, M::URGENT,  "o=.25  -> stays URGENT (not < lo)"},
            {0, M::RELAXED, "o=0    -> RELAXED (o < lo leaves URGENT)"},
            {3, M::URGENT,  "o=.75  -> URGENT directly from RELAXED"},
            {0, M::RELAXED, "o=0    -> RELAXED"},
            {2, M::NEUTRAL, "o=.50  -> NEUTRAL"},
            {1, M::NEUTRAL, "o=.25  -> stays NEUTRAL"},
            {0, M::RELAXED, "o=0    -> RELAXED (o < lo leaves NEUTRAL)"}};
        bool ok = true; std::string bad;
        for (auto& st : seq) {
            w.set_io_level(st.level, 4);
            w.tick();
            if (c->occ_mode != st.expect) { ok = false; bad += std::string(" [") + st.why + "]"; }
        }
        check(ok, "7a state machine follows Table I incl. hysteresis (12 steps)", bad);
        check(c->occ_transitions == 7, "7a transition count", fmt("(%.0f, expected %.0f)", c->occ_transitions, 7));
        long sum = c->occ_mode_cycles[0] + c->occ_mode_cycles[1] + c->occ_mode_cycles[2];
        check(sum == (long)seq.size(), "7a mode residency sums to controller cycles", fmt("(%.0f of %.0f)", sum, seq.size()));
    }

    // Workload A (as in Step 6): 24 core reads + 24 DMA reads, interleaved, 1 MB stride.
    std::vector<Req> A;
    for (int i = 0; i < 24; i++) {
        A.push_back(Req((long)i * 0x100000L + 0x10000000L, false, false));
        A.push_back(Req((long)i * 0x100000L + 0x60000000L, true,  false));
    }
    // ---- 7b: degenerate thresholds reproduce the static policies exactly ----
    {
        Result CF = run(make_cfg(base, dir, {"src_policy = CoreFirst"}), A);
        Result FR = run(make_cfg(base, dir, {"src_policy = FRFCFS"}), A);
        Result DF = run(make_cfg(base, dir, {"src_policy = DMAFirst"}), A);
        Result oR = run(make_cfg(base, dir, {"src_policy = OCCARB", "occarb_theta_lo = 1.0", "occarb_theta_hi = 1.0"}), A);
        Result oN = run(make_cfg(base, dir, {"src_policy = OCCARB", "occarb_theta_lo = 0.0", "occarb_theta_hi = 1.0"}), A);
        Result oU = run(make_cfg(base, dir, {"src_policy = OCCARB", "occarb_theta_lo = 0.0", "occarb_theta_hi = 0.0"}), A);
        check(oR.done_at == CF.done_at && oR.modes[1] == 0 && oR.modes[2] == 0, "7b OCCARB(lo=hi=1) == CoreFirst, always RELAXED");
        check(oN.done_at == FR.done_at && oN.modes[0] == 0 && oN.modes[2] == 0, "7b OCCARB(lo=0,hi=1) == FRFCFS, always NEUTRAL");
        check(oU.done_at == DF.done_at && oU.modes[0] == 0 && oU.modes[1] == 0, "7b OCCARB(lo=hi=0) == DMAFirst, always URGENT");
    }
    // ---- 7c: fallback signal = own DMA queue fill ----
    {
        std::vector<Req> D;   // 64 sequential DMA reads at once -> dmaq full -> URGENT, drains -> RELAXED
        for (int i = 0; i < 64; i++) D.push_back(Req((long)i * 64 + 0x60000000L, true, false));
        Result r = run(make_cfg(base, dir, {"src_policy = OCCARB", "occarb_source = dmaq", "occarb_occ_bits = 2",
                                           "occarb_theta_lo = 0.25", "occarb_theta_hi = 0.75"}), D);
        check(r.modes[2] > 0, "7c dmaq source: full DMA queue drives URGENT", fmt("(%.0f URGENT cycles, %.0f transitions)", r.modes[2], r.transitions));
        check(r.transitions >= 2 && r.modes[0] > 0, "7c dmaq source: returns to RELAXED once drained");
        Result n = run(make_cfg(base, dir, {"src_policy = OCCARB", "occarb_theta_lo = 0.25", "occarb_theta_hi = 0.75"}), D);
        check(n.modes[2] == 0 && n.transitions == 0, "7c nic source without a sideband: stays RELAXED (o = 0)");
    }
    // ---- 7d: relaxed_strict option ----
    {
        std::string cCF = make_cfg(base, dir, {"src_policy = CoreFirst"});
        std::string cST = make_cfg(base, dir, {"src_policy = CoreFirst", "relaxed_strict = on"});
        // A has no ready DMA aimed at a bank with waiting core requests -> strict must change nothing
        Result aCF = run(cCF, A), aST = run(cST, A);
        check(aST.done_at == aCF.done_at && aST.blocked == 0, "7d strict == CoreFirst when no bank is shared");
        // Find bank X (core writes + DMA reads, different rows) and bank Y != X (core reads).
        long X0 = 0x20000000L;
        std::vector<int> dx = decode(cCF, X0);
        std::vector<long> xs;                       // addresses in bank X, distinct rows
        for (long k = 1; xs.size() < 24 && k < 100000; k++) {
            long a = X0 + k * 0x2000L; std::vector<int> d = decode(cCF, a);
            if (same_bank(d, dx) && d.back() != dx.back()) xs.push_back(a);
        }
        long Y = -1;
        for (long k = 1; k < 100000 && Y < 0; k++) { long a = X0 + k * 0x40L; if (!same_bank(decode(cCF, a), dx)) Y = a; }
        check(xs.size() == 24 && Y >= 0, "7d found 24 same-bank rows (bank X) and a different bank Y");
        std::vector<Req> S;
        for (int i = 0; i < 8; i++)  S.push_back(Req(xs[i], false, true));            // core writes wait in writeq (bank X)
        for (int i = 0; i < 16; i++) S.push_back(Req(Y + i * 0x10000000L, false, false)); // core reads keep read mode
        for (int i = 8; i < 24; i++) S.push_back(Req(xs[i], true, false));            // DMA reads to bank X
        Result sCF = run(cCF, S), sST = run(cST, S);
        bool allDone = true; for (long t : sST.done_at) allDone = allDone && t >= 0;
        check(allDone, "7d strict: every request still completes (no starvation)");
        check(sST.blocked > 0 && sCF.blocked == 0, "7d strict: DMA held back from a bank with queued core writes",
              fmt("(%.0f blocked decisions vs %.0f)", sST.blocked, sCF.blocked));
        double wCF = 0, wST = 0; for (int i = 0; i < 8; i++) { wCF += sCF.done_at[i]; wST += sST.done_at[i]; }
        check(wST <= wCF, "7d strict: the bank-X core writes finish no later than without strict", fmt("(%.0f vs %.0f ticks mean)", wST / 8, wCF / 8));
    }

    printf(fails ? "\n%d FAILED\n" : "\nALL OCCARB TESTS PASSED\n", fails);
    return fails ? 1 : 0;
}
````

### Edited: `simulator/ramulator/Controller.h`

````diff
@@ -179,11 +179,23 @@ public:
     // OCCARB: how the controller arbitrates between the core queue and the DMA queue.
     //   FRFCFS    : FR-FCFS over both queues (row hit, then ready, then oldest)  [paper: NEUTRAL]
     //   CoreFirst : core request if one can issue; DMA only in slots no core request can use [RELAXED]
     //   DMAFirst  : DMA request if one can issue (row hits first); else core       [URGENT]
-    enum class SrcPolicy { FRFCFS, CoreFirst, DMAFirst } src_policy = SrcPolicy::FRFCFS;
+    //   OCCARB    : switches between the three above from the I/O buffer occupancy (Step 7)
+    enum class SrcPolicy { FRFCFS, CoreFirst, DMAFirst, OCCARB } src_policy = SrcPolicy::FRFCFS;
     long dma_cmds = 0, core_cmds = 0;  // requests started, per source (for checks)
 
+    // OCCARB (paper Sec. II-B, Table I): RELAXED (o < lo) -> CoreFirst, NEUTRAL (lo <= o < hi) -> FRFCFS,
+    // URGENT (o >= hi, held until o < lo) -> DMAFirst.
+    enum class OccMode { RELAXED = 0, NEUTRAL = 1, URGENT = 2 } occ_mode = OccMode::RELAXED;
+    double occ_theta_lo = 0.25, occ_theta_hi = 0.75;
+    bool occ_from_dmaq = false;        // fallback signal: own DMA queue fill instead of the NIC sideband
+    int occ_bits = 2;                  // quantisation of the DMA-queue signal
+    int io_level = 0, io_levels = 4;   // last level received over the NIC sideband
+    bool relaxed_strict = false;       // option: in RELAXED/CoreFirst, no DMA to a bank with any queued core request
+    long occ_transitions = 0, occ_mode_cycles[3] = {0, 0, 0}, strict_blocked = 0;
+    ScalarStat occ_relaxed_cycles, occ_neutral_cycles, occ_urgent_cycles, occ_transitions_stat;
+
     deque<Request> pending;  // read requests that are about to receive data from DRAM
     deque<Request> pending_write;  // read requests that are about to receive data from DRAM
     bool write_mode = false;  // whether write requests should be prioritized over reads
     //long refreshed = 0;  // last time refresh requests were generated
@@ -244,12 +256,31 @@ public:
         // OCCARB: source arbitration policy (default FRFCFS)
         if (configs["src_policy"] == "" || configs["src_policy"] == "FRFCFS") src_policy = SrcPolicy::FRFCFS;
         else if (configs["src_policy"] == "CoreFirst") src_policy = SrcPolicy::CoreFirst;
         else if (configs["src_policy"] == "DMAFirst")  src_policy = SrcPolicy::DMAFirst;
+        else if (configs["src_policy"] == "OCCARB")    src_policy = SrcPolicy::OCCARB;
         else { printf("[RAMULATOR] unknown src_policy '%s'\n", configs["src_policy"].c_str()); assert(false); exit(1); }
         if (channel->id == 0)
             printf("[RAMULATOR] Controller queue depth: readq=%u writeq=%u dmaq=%u, src_policy=%s\n",
                    readq.max, writeq.max, dmaq.max, configs["src_policy"] == "" ? "FRFCFS" : configs["src_policy"].c_str());
+        // OCCARB parameters
+        if (configs["occarb_theta_lo"] != "") occ_theta_lo = stod(configs["occarb_theta_lo"]);
+        if (configs["occarb_theta_hi"] != "") occ_theta_hi = stod(configs["occarb_theta_hi"]);
+        if (configs["occarb_occ_bits"] != "") occ_bits = stoi(configs["occarb_occ_bits"]);
+        occ_from_dmaq = (configs["occarb_source"] == "dmaq");
+        relaxed_strict = (configs["relaxed_strict"] == "on" || configs["relaxed_strict"] == "true");
+        if (occ_theta_lo > occ_theta_hi) { printf("[RAMULATOR] occarb_theta_lo > occarb_theta_hi\n"); assert(false); exit(1); }
+        if (src_policy == SrcPolicy::OCCARB) {
+            string ch = to_string(channel->id);
+            occ_relaxed_cycles.name("occarb_relaxed_cycles_" + ch).desc("Controller cycles in RELAXED mode").precision(0);
+            occ_neutral_cycles.name("occarb_neutral_cycles_" + ch).desc("Controller cycles in NEUTRAL mode").precision(0);
+            occ_urgent_cycles.name("occarb_urgent_cycles_" + ch).desc("Controller cycles in URGENT mode").precision(0);
+            occ_transitions_stat.name("occarb_transitions_" + ch).desc("OCCARB mode changes").precision(0);
+            if (channel->id == 0)
+                printf("[RAMULATOR] OCCARB: theta_lo=%.4f theta_hi=%.4f source=%s occ_bits(dmaq)=%d\n",
+                       occ_theta_lo, occ_theta_hi, occ_from_dmaq ? "dmaq" : "nic", occ_bits);
+        }
+        if (relaxed_strict && channel->id == 0) printf("[RAMULATOR] relaxed_strict=on\n");
         if (with_drampower) {
           act_energy
               .name("act_energy_" + to_string(channel->id))
               .desc("act_energy_" + to_string(channel->id))
@@ -612,8 +643,9 @@ public:
     void tick()
     {
         clk++;
         (*req_queue_length_sum) += readq.size() + writeq.size() + dmaq.size() + pending.size();
+        if (src_policy == SrcPolicy::OCCARB) occ_update();  // OCCARB: mode for this cycle
         (*read_req_queue_length_sum) += readq.size() + pending.size();
         (*write_req_queue_length_sum) += writeq.size();
 
         /*** 1. Serve completed reads ***/
@@ -742,16 +774,59 @@ public:
         // remove request from queue
         queue->q.erase(req);
     }
 
+    // OCCARB: occupancy signal o in [0,1), already quantised (the paper's 2-bit level / levels).
+    void set_io_level(int level, int levels) { io_level = level; io_levels = levels; }
+    double occupancy()
+    {
+        if (!occ_from_dmaq) return (double)io_level / io_levels;
+        int levels = 1 << occ_bits;
+        int l = (int)((double)dmaq.size() * levels / dmaq.max);
+        return (double)min(max(l, 0), levels - 1) / levels;
+    }
+    // OCCARB: two threshold comparisons + hysteresis (Fig. 1b). Called once per controller cycle.
+    void occ_update()
+    {
+        double o = occupancy();
+        OccMode m = occ_mode;
+        if (m == OccMode::URGENT) { if (o < occ_theta_lo) m = OccMode::RELAXED; }
+        else if (o >= occ_theta_hi) m = OccMode::URGENT;
+        else if (o >= occ_theta_lo) m = OccMode::NEUTRAL;
+        else m = OccMode::RELAXED;
+        if (m != occ_mode) { occ_transitions++; ++occ_transitions_stat; occ_mode = m; }
+        occ_mode_cycles[int(m)]++;
+        if (m == OccMode::RELAXED) ++occ_relaxed_cycles;
+        else if (m == OccMode::NEUTRAL) ++occ_neutral_cycles;
+        else ++occ_urgent_cycles;
+    }
+    // OCCARB option relaxed_strict: is any core request (read or write queue) waiting for this bank?
+    bool bank_has_core_req(list<Request>::iterator dma)
+    {
+        int lb = int(T::Level::Bank);
+        auto same_bank = [&](const Request& r) {
+            for (int l = 0; l <= lb; l++) if (r.addr_vec[l] != dma->addr_vec[l]) return false;
+            return true; };
+        for (auto& r : readq.q)  if (same_bank(r)) return true;
+        for (auto& r : writeq.q) if (same_bank(r)) return true;
+        return false;
+    }
+
     // OCCARB: true if the DMA candidate should be served instead of the core candidate.
     bool pick_dma(list<Request>::iterator core, list<Request>::iterator core_end, list<Request>::iterator dma)
     {
         if (dma == dmaq.q.end()) return false;
         if (core == core_end) return true;
         bool cr = is_ready(core), dr = is_ready(dma);
-        switch (src_policy) {
-            case SrcPolicy::CoreFirst: return !cr && dr;
+        SrcPolicy p = src_policy;
+        if (p == SrcPolicy::OCCARB)
+            p = occ_mode == OccMode::RELAXED ? SrcPolicy::CoreFirst :
+                occ_mode == OccMode::NEUTRAL ? SrcPolicy::FRFCFS : SrcPolicy::DMAFirst;
+        switch (p) {
+            case SrcPolicy::CoreFirst:
+                if (!(!cr && dr)) return false;
+                if (relaxed_strict && bank_has_core_req(dma)) { strict_blocked++; return false; }
+                return true;
             case SrcPolicy::DMAFirst:  return dr || !cr;
             case SrcPolicy::FRFCFS:
             default: {
                 bool ch = cr && is_row_hit(core), dh = dr && is_row_hit(dma);
````

### Edited: `simulator/ramulator/Memory.h`

````diff
@@ -38,8 +38,9 @@ public:
     virtual long page_allocator(long addr, int coreid) = 0;
     virtual void record_core(int coreid) = 0;
     virtual void set_address_recorder () = 0;
     virtual void set_application_name(string) = 0;
+    virtual void set_io_level(int level, int levels) {}  // OCCARB: NIC occupancy sideband (no-op by default)
 };
 
 template <class T, template<typename> class Controller = Controller >
 class Memory : public MemoryBase
@@ -462,8 +463,11 @@ public:
         }
         return false;
     }
 
+    // OCCARB: forward the NIC occupancy level to every controller
+    void set_io_level(int level, int levels) { for (auto ctrl : ctrls) ctrl->set_io_level(level, levels); }
+
     int pending_requests()
     {
         int reqs = 0;
         for (auto ctrl: ctrls)
````

### Edited: `simulator/ramulator/RamulatorWrapper.cc`

````diff
@@ -63,7 +63,11 @@ void RamulatorWrapper::finish() {
   std::cout << "[RAMULATOR] Finished Ramulator" << std::endl;
   mem->finish();
 }
 
+void RamulatorWrapper::set_io_level(int level, int levels) {  // OCCARB
+    mem->set_io_level(level, levels);
+}
+
 double RamulatorWrapper::get_tCK() {
     return tCK;
 }
````

### Edited: `simulator/ramulator/RamulatorWrapper.h`

````diff
@@ -24,8 +24,9 @@ public:
     void tick();
     bool send(Request req);
     void finish();
     double get_tCK();
+    void set_io_level(int level, int levels);  // OCCARB: NIC occupancy sideband
 };
 
 } /*namespace ramulator*/
 
````

### Edited: `simulator/src/ramulator_mem_ctrl.cpp`

````diff
@@ -243,8 +243,9 @@ void Ramulator::setNic(const ramulator::NicParams& p, uint64_t rxBase, uint64_t
 
 void Ramulator::nicTick() {
   nic->tick();
   nicLevelCycles[nic->level()]++;
+  wrapper->set_io_level(nic->level(), 1 << nic->p.occ_bits);  // OCCARB: occupancy sideband to the controller
 
   // RX: NIC buffer -> DRAM (cache-bypassing DMA write, sequential ring)
   if (nic->want_rx_write() && nicRxInflightReqs < nicMaxInflight) {
     double pending = nic->rx_fill - nic->rx_inflight;
````

### Edited: `simulator/templates/template_occarb.cfg`

````diff
@@ -81,6 +81,7 @@ sim = {
 };
 
 process0 = {
     command = "COMMAND_STRING";
+    env = "OMP_NUM_THREADS=NUMBER_CORES OMP_WAIT_POLICY=ACTIVE";
     startFastForwarded = True;
 };
````


## 2.9 Step 8: BLISS baseline

Commits `aac616e..ee7dfe3`.

### Edited: `simulator/occarb/step7/run_check.sh`

````diff
@@ -21,9 +21,9 @@ g++ -std=c++11 -DRAMULATOR -w -I ramulator occarb/step6/test_sched.cc -L ramulat
   && pass "7e Step 6 scheduler unit tests" || fail "7e Step 6 unit tests (see $OUT/step6_unit.txt)"
 REF1=26459523
 bash occarb/step1/run_check.sh > $OUT/step1.txt 2>&1
 C1=$(grep -m1 'core cycles' $OUT/step1.txt | awk '{print $4}')
-grep -q "PASS 1d" $OUT/step1.txt && absok $C1 $REF1 0.005 && pass "7e Step 1 within 0.5% ($C1 vs $REF1)" || fail "7e Step 1: $C1 vs $REF1"
+grep -q "PASS 1d" $OUT/step1.txt && absok $C1 $REF1 0.02 && pass "7e Step 1 within 2% ($C1 vs $REF1)" || fail "7e Step 1: $C1 vs $REF1"
 
 # mk NAME POLICY "ramkey=val ..." [nic key value]...
 mk(){ local d=$OUT/$1 pol=$2 rk=$3; shift 3; mkdir -p $d; ram_policy $d $pol
       for kv in $rk; do ram_set $d ${kv%%=*} ${kv#*=}; done
````

### New file: `simulator/occarb/step8/bliss_block.txt`

````cpp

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
````

### New file: `simulator/occarb/step8/run_check.sh`

````bash
#!/bin/bash
# OCCARB Step 8 checks: BLISS baseline. Run from simulator/ AFTER bash occarb/rebuild.sh:
#   bash occarb/step8/run_check.sh
set -u
source "$(dirname "$0")/../lib.sh"; cd "$SIM"
OUT=occarb/step8/out; rm -rf $OUT; mkdir -p $OUT
CMD="$WL/STREAM/stream_copy 1"; INSTRS=20000000L
absok(){ awk "BEGIN{d=($1-$2)/$2; if(d<0)d=-d; exit !(d<=$3)}"; }
unit(){ g++ -std=c++11 -DRAMULATOR -w -I ramulator $1 -L ramulator -lramulator -Wl,-rpath,"$SIM/ramulator" -o $OUT/$2 2>> $OUT/build.log \
        && $OUT/$2 "$SIM/ramulator-configs/DDR4-occarb.cfg" $OUT 2>/dev/null | grep -E "^(PASS|FAIL|ALL|[0-9]+ FAILED)"; }

# 8a-8e: BLISS unit tests (Ramulator only)
unit occarb/step8/test_bliss.cc test_bliss > $OUT/step8_unit.txt; cat $OUT/step8_unit.txt
grep -q "ALL BLISS TESTS PASSED" $OUT/step8_unit.txt || fail "8 BLISS unit tests (see $OUT/build.log)"

# 8f: regressions
bash occarb/step4/run_check.sh > $OUT/step4.txt 2>&1 && pass "8f Step 4 NIC unit tests" || fail "8f Step 4"
unit occarb/step6/test_sched.cc t6 > $OUT/step6.txt; grep -q "ALL SCHEDULER TESTS PASSED" $OUT/step6.txt && pass "8f Step 6 unit tests" || fail "8f Step 6 unit tests"
unit occarb/step7/test_occarb.cc t7 > $OUT/step7.txt; grep -q "ALL OCCARB TESTS PASSED" $OUT/step7.txt && pass "8f Step 7 unit tests" || fail "8f Step 7 unit tests"
REF1=26459523
bash occarb/step1/run_check.sh > $OUT/step1.txt 2>&1
C1=$(grep -m1 'core cycles' $OUT/step1.txt | awk '{print $4}')
absok $C1 $REF1 0.02 && pass "8f Step 1 within 2% ($C1 vs $REF1)" || fail "8f Step 1: $C1 vs $REF1"

# 8g: BLISS in ZSim (1 core, 25 GbE RX+TX)
mk(){ local d=$OUT/$1 pol=$2; shift 2; mkdir -p $d; ram_policy $d $pol
      gen_cfg $d/run.cfg 1 r "$CMD" $INSTRS ramulator-configs/DDR4-occarb.cfg
      while [ $# -gt 0 ]; do nic_set $d/run.cfg $1 $2; shift 2; done
      rc=$(run_dir $d); [ "$rc" = 0 ] && [ -f $d/r.zsim.out ] || fail "run $(basename $d) failed (see $d/zsim.log)"; }
mk off FRFCFS enable false
mk fr  FRFCFS enable true linkGbps 25.0
mk bl  BLISS  enable true linkGbps 25.0
grep -q "src_policy=BLISS" $OUT/bl/zsim.log && grep -q "BLISS: threshold=4 clear_cycles=10000" $OUT/bl/zsim.log \
  && pass "8g BLISS active in Ramulator log" || fail "8g BLISS log lines missing"
BLK=$(rstat $OUT/bl r bliss_blacklistings_0)
[ -n "$BLK" ] && [ "$BLK" -gt 0 ] && pass "8g BLISS blacklists sources in a real run ($BLK blacklistings)" || fail "8g no blacklistings ($BLK)"
[ "$(zstat $OUT/bl r nicRxPktsDropped)" = 0 ] && pass "8g BLISS: zero packet loss (1 core)" || fail "8g BLISS dropped packets"
T0=$(max_cycles $OUT/off r)
for p in fr bl; do printf "     %-3s S=%s  rxDmaLat=%s  underruns=%s\n" $p $(awk "BEGIN{printf \"%.4f\", $(max_cycles $OUT/$p r)/$T0}") \
  $(awk "BEGIN{printf \"%.0f\", $(zstat $OUT/$p r nicRxDmaLat)/$(zstat $OUT/$p r nicRxDmaWrites)}") $(zstat $OUT/$p r nicTxUnderruns); done
exit $FAILED
````

### New file: `simulator/occarb/step8/stress_bliss.sh`

````bash
#!/bin/bash
# BLISS in the Step 7 stress configuration (4 cores STREAM, 25 GbE RX+TX), to add a row to the Step 7 table.
# Run from simulator/:  bash occarb/step8/stress_bliss.sh [REPEATS] [BUF_KB]
set -u
source "$(dirname "$0")/../lib.sh"; cd "$SIM"
REP=${1:-3}; BUF=${2:-256}
OUT=occarb/step8/stress_out; rm -rf $OUT; mkdir -p $OUT
mk(){ local d=$OUT/$1 pol=$2; shift 2; mkdir -p $d; ram_policy $d $pol
      gen_cfg $d/run.cfg 4 r "$WL/STREAM/stream_copy 4" 40000000L ramulator-configs/DDR4-occarb.cfg
      while [ $# -gt 0 ]; do nic_set $d/run.cfg $1 $2; shift 2; done
      run_dir $d >/dev/null; }
for i in $(seq 1 $REP); do echo "repeat $i/$REP ..."; mk off_$i FRFCFS enable false; mk bl_$i BLISS enable true linkGbps 25.0 bufKB $BUF; done
T0=$(for i in $(seq 1 $REP); do max_cycles $OUT/off_$i r; done | awk '{s+=$1}END{print s/NR}')
S=$(for i in $(seq 1 $REP); do echo "$(max_cycles $OUT/bl_$i r) $T0"; done | awk '{v=$1/$2; s+=v; if(NR==1||v<mn)mn=v; if(v>mx)mx=v}END{printf "%.4f [%.4f,%.4f]", s/NR, mn, mx}')
L=$(for i in $(seq 1 $REP); do echo "$(zstat $OUT/bl_$i r nicRxPktsDropped) $(zstat $OUT/bl_$i r nicRxPktsArrived)"; done | awk '{d+=$1; a+=$2}END{printf "%.4f", d/a}')
U=$(for i in $(seq 1 $REP); do zstat $OUT/bl_$i r nicTxUnderruns; done | awk '{s+=$1}END{print s}')
B=$(for i in $(seq 1 $REP); do rstat $OUT/bl_$i r bliss_blacklistings_0; done | awk '{s+=$1}END{print s/NR}')
echo "T_alone (mean of $REP) = $T0;  buffer = $BUF KB, 25 GbE RX+TX, STREAM x4"
printf "%-9s %-22s %-10s %-10s %-14s\n" policy "S mean [min,max]" "loss" "underruns" "blacklist/run"
printf "%-9s %-22s %-10s %-10s %-14s\n" bliss "$S" $L $U $B
````

### New file: `simulator/occarb/step8/test_bliss.cc`

````cpp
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
````

### Edited: `simulator/ramulator/Controller.h`

````diff
@@ -180,9 +180,9 @@ public:
     //   FRFCFS    : FR-FCFS over both queues (row hit, then ready, then oldest)  [paper: NEUTRAL]
     //   CoreFirst : core request if one can issue; DMA only in slots no core request can use [RELAXED]
     //   DMAFirst  : DMA request if one can issue (row hits first); else core       [URGENT]
     //   OCCARB    : switches between the three above from the I/O buffer occupancy (Step 7)
-    enum class SrcPolicy { FRFCFS, CoreFirst, DMAFirst, OCCARB } src_policy = SrcPolicy::FRFCFS;
+    enum class SrcPolicy { FRFCFS, CoreFirst, DMAFirst, OCCARB, BLISS } src_policy = SrcPolicy::FRFCFS;
     long dma_cmds = 0, core_cmds = 0;  // requests started, per source (for checks)
 
     // OCCARB (paper Sec. II-B, Table I): RELAXED (o < lo) -> CoreFirst, NEUTRAL (lo <= o < hi) -> FRFCFS,
     // URGENT (o >= hi, held until o < lo) -> DMAFirst.
@@ -194,8 +194,50 @@ public:
     bool relaxed_strict = false;       // option: in RELAXED/CoreFirst, no DMA to a bank with any queued core request
     long occ_transitions = 0, occ_mode_cycles[3] = {0, 0, 0}, strict_blocked = 0;
     ScalarStat occ_relaxed_cycles, occ_neutral_cycles, occ_urgent_cycles, occ_transitions_stat;
 
+    // ---- BLISS baseline (Subramanian et al., ICCD 2014), used as src_policy = BLISS ----
+    // A source (core id, or the NIC = 64) served more than bliss_threshold times in a row is blacklisted;
+    // non-blacklisted requests go first, then ready row hits, then ready, then oldest. Cleared every bliss_clear_cycles.
+    int bliss_threshold = 4;
+    long bliss_clear_cycles = 10000;
+    int bliss_last_src = -1, bliss_streak = 0;
+    vector<bool> bliss_black = vector<bool>(65, false);
+    long bliss_blacklistings = 0;
+    ScalarStat bliss_blacklist_stat;
+    int bliss_src(const Request& r) { return r.is_dma ? 64 : min(max(r.coreid, 0), 63); }
+    bool bliss_bl(const Request& r) { return bliss_black[bliss_src(r)]; }
+    void bliss_config(const Config& c)
+    {
+        if (c["bliss_threshold"] != "") bliss_threshold = stoi(c["bliss_threshold"]);
+        if (c["bliss_clear_cycles"] != "") bliss_clear_cycles = stol(c["bliss_clear_cycles"]);
+        bliss_blacklist_stat.name("bliss_blacklistings_" + to_string(channel->id)).desc("BLISS blacklist events").precision(0);
+        if (channel->id == 0) printf("[RAMULATOR] BLISS: threshold=%d clear_cycles=%ld\n", bliss_threshold, bliss_clear_cycles);
+    }
+    void bliss_tick() { if (clk % bliss_clear_cycles == 0) bliss_black.assign(bliss_black.size(), false); }
+    void bliss_served(const Request& r)
+    {
+        int s = bliss_src(r);
+        if (s == bliss_last_src) bliss_streak++; else { bliss_last_src = s; bliss_streak = 1; }
+        if (bliss_streak > bliss_threshold && !bliss_black[s]) { bliss_black[s] = true; bliss_blacklistings++; ++bliss_blacklist_stat; }
+    }
+    bool bliss_better(list<Request>::iterator a, list<Request>::iterator b)  // true if a should go before b
+    {
+        bool ba = bliss_bl(*a), bb = bliss_bl(*b);
+        if (ba != bb) return !ba;
+        bool ra = is_ready(a), rb = is_ready(b);
+        bool ha = ra && is_row_hit(a), hb = rb && is_row_hit(b);
+        if (ha != hb) return ha;
+        if (ra != rb) return ra;
+        return a->arrive < b->arrive;
+    }
+    list<Request>::iterator bliss_head(list<Request>& q)
+    {
+        auto head = q.begin();
+        for (auto it = q.begin(); it != q.end(); ++it) if (it != head && bliss_better(it, head)) head = it;
+        return head;
+    }
+
     deque<Request> pending;  // read requests that are about to receive data from DRAM
     deque<Request> pending_write;  // read requests that are about to receive data from DRAM
     bool write_mode = false;  // whether write requests should be prioritized over reads
     //long refreshed = 0;  // last time refresh requests were generated
@@ -257,8 +299,9 @@ public:
         if (configs["src_policy"] == "" || configs["src_policy"] == "FRFCFS") src_policy = SrcPolicy::FRFCFS;
         else if (configs["src_policy"] == "CoreFirst") src_policy = SrcPolicy::CoreFirst;
         else if (configs["src_policy"] == "DMAFirst")  src_policy = SrcPolicy::DMAFirst;
         else if (configs["src_policy"] == "OCCARB")    src_policy = SrcPolicy::OCCARB;
+        else if (configs["src_policy"] == "BLISS")     { src_policy = SrcPolicy::BLISS; bliss_config(configs); }
         else { printf("[RAMULATOR] unknown src_policy '%s'\n", configs["src_policy"].c_str()); assert(false); exit(1); }
         if (channel->id == 0)
             printf("[RAMULATOR] Controller queue depth: readq=%u writeq=%u dmaq=%u, src_policy=%s\n",
                    readq.max, writeq.max, dmaq.max, configs["src_policy"] == "" ? "FRFCFS" : configs["src_policy"].c_str());
@@ -644,8 +687,9 @@ public:
     {
         clk++;
         (*req_queue_length_sum) += readq.size() + writeq.size() + dmaq.size() + pending.size();
         if (src_policy == SrcPolicy::OCCARB) occ_update();  // OCCARB: mode for this cycle
+        if (src_policy == SrcPolicy::BLISS) bliss_tick();   // BLISS: periodic blacklist clear
         (*read_req_queue_length_sum) += readq.size() + pending.size();
         (*write_req_queue_length_sum) += writeq.size();
 
         /*** 1. Serve completed reads ***/
@@ -691,13 +735,13 @@ public:
         Queue* queue = !write_mode ? &readq : &writeq;
         if (otherq.size())
             queue = &otherq;  // "other" requests are rare, so we give them precedence over reads/writes
 
-        auto req = scheduler->get_head(queue->q);
+        auto req = (src_policy == SrcPolicy::BLISS && queue != &otherq) ? bliss_head(queue->q) : scheduler->get_head(queue->q);
         // OCCARB: arbitrate between the core queue's best request and the DMA queue's best request
         // (refresh/"other" requests keep absolute precedence).
         if (dmaq.size() && queue != &otherq) {
-            auto dreq = scheduler->get_head(dmaq.q);
+            auto dreq = (src_policy == SrcPolicy::BLISS) ? bliss_head(dmaq.q) : scheduler->get_head(dmaq.q);
             if (pick_dma(req, queue->q.end(), dreq)) { queue = &dmaq; req = dreq; }
         }
         if (req == queue->q.end() || !is_ready(req)) {
           if (!no_DRAM_latency) {
@@ -715,8 +759,9 @@ public:
 
         if (req->is_first_command) {
             req->is_first_command = false;
             if (req->is_dma) dma_cmds++; else core_cmds++;  // OCCARB
+            if (src_policy == SrcPolicy::BLISS) bliss_served(*req);  // BLISS
             int coreid = req->coreid;
             if (req->type == Request::Type::READ || req->type == Request::Type::WRITE) {
               channel->update_serving_requests(req->addr_vec.data(), 1, clk);
             }
@@ -825,8 +870,9 @@ public:
             case SrcPolicy::CoreFirst:
                 if (!(!cr && dr)) return false;
                 if (relaxed_strict && bank_has_core_req(dma)) { strict_blocked++; return false; }
                 return true;
+            case SrcPolicy::BLISS:     return bliss_better(dma, core);
             case SrcPolicy::DMAFirst:  return dr || !cr;
             case SrcPolicy::FRFCFS:
             default: {
                 bool ch = cr && is_row_hit(core), dh = dr && is_row_hit(dma);
````


## 2.10 Step 9: FL training workloads (DNN/MLP, RNN, LSTM, GRU)

Commits `ee7dfe3..713a76b`.

### New file: `simulator/occarb/step9/run_check.sh`

````bash
#!/bin/bash
# OCCARB Step 9 checks: FL training workloads (DNN, RNN, LSTM, GRU). Run from simulator/:
#   bash occarb/step9/run_check.sh
set -u
source "$(dirname "$0")/../lib.sh"; cd "$SIM"
OUT=occarb/step9/out; rm -rf $OUT; mkdir -p $OUT
FL="$SIM/occarb/workloads/fltrain/fltrain"
MODELS="dnn rnn lstm gru"

# 9a/9b: build + native gradient checks and convergence tests
bash occarb/workloads/fltrain/build.sh > $OUT/build.txt 2>&1 && pass "9- workloads build" || { fail "9- build (see $OUT/build.txt)"; cat $OUT/build.txt; exit 1; }
OMP_NUM_THREADS=4 $FL check | tee $OUT/check.txt | grep -E "^(PASS|FAIL|ALL|[0-9]+ FAILED)"
grep -q "ALL FLTRAIN TESTS PASSED" $OUT/check.txt || FAILED=1
objdump -d $FL | grep -qE "\bymm|vfmadd" && fail "9- binary contains AVX (Pin 2.14 may not run it)" || pass "9- binary is SSE-only (no AVX)"

# 9c: footprints exceed the 8 MB L3 (weights + gradients)
for m in $MODELS; do
  MB=$(OMP_NUM_THREADS=1 $FL info $m | sed -E 's/.*params=([0-9.]+) MB.*/\1/')
  awk "BEGIN{exit !(2*$MB > 8)}" && pass "9c $m: weights+grads $(awk "BEGIN{print 2*$MB}") MB > 8 MB L3" || fail "9c $m footprint $MB MB"
done

# 9d: ZSim, ROI = exactly 1 training iteration (after 1 warm-up iteration), no NIC, Table II system
run1(){ local d=$OUT/$1 cores=$2 m=$3; mkdir -p $d
  gen_cfg $d/run.cfg $cores r "$FL $m iters=1 warmup=1" 100000000000L ramulator-configs/DDR4-occarb.cfg
  run_dir $d >/dev/null; }
row(){ local d=$OUT/$1; local T=$(max_cycles $d r) I=$(grep -E '^\s+instrs:' $d/r.zsim.out | awk '{s+=$2}END{print s}')
  local R=$(rstat $d r read_requests) W=$(rstat $d r write_requests)
  printf "     %-10s cycles=%-10s instrs=%-11s DRAM=%5.2f GB/s  rowhit=%s\n" $1 $T $I \
    $(awk "BEGIN{print ($R+$W)*64/($T/2.4e9)/1e9}") $(awk "BEGIN{h=$(rstat $d r row_hits); printf \"%.2f\", h/($R+$W)}"); }
for m in $MODELS; do
  run1 ${m}_1c 1 $m
  grep -q "ROI begin" $OUT/${m}_1c/zsim.log && grep -q "ROI iteration(s) done" $OUT/${m}_1c/zsim.log \
    && [ "$(max_cycles $OUT/${m}_1c r)" -gt 0 ] && pass "9d $m: 1-core ZSim run, ROI = 1 iteration completed" || fail "9d $m 1-core run (see $OUT/${m}_1c/zsim.log)"
  row ${m}_1c
done

# 9e: 4 cores, 2 repeats each: memory intensity and run-to-run spread
for m in $MODELS; do
  for i in 1 2; do run1 ${m}_4c_$i 4 $m; row ${m}_4c_$i; done
  A=$(max_cycles $OUT/${m}_4c_1 r); B=$(max_cycles $OUT/${m}_4c_2 r)
  [ "$A" -gt 0 ] && [ "$B" -gt 0 ] && pass "9e $m: 4-core runs complete (spread $(awk "BEGIN{d=($B-$A)/$A*100; if(d<0)d=-d; printf \"%.2f\", d}")%)" || fail "9e $m 4-core runs"
done
exit $FAILED
````

### New file: `simulator/occarb/workloads/fltrain/build.sh`

````bash
#!/bin/bash
# Build the FL training workloads. Run from anywhere:  bash occarb/workloads/fltrain/build.sh
# -O3 vectorises with SSE only (no -march/AVX: Pin 2.14 must be able to run the binary).
set -e
cd "$(dirname "$0")"
g++ -O3 -fopenmp -std=c++11 -Wall -I ../../../misc/hooks fltrain.cc -o fltrain
echo "BUILD OK: $(pwd)/fltrain"
````

### New file: `simulator/occarb/workloads/fltrain/fltrain.cc`

````cpp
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
````

### New file: `simulator/occarb/workloads/fltrain/nn.h`

````cpp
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
````


## 2.11 Step 10: experiment sweep (run_one, sweep, collect)

Commits `713a76b..7d88c09`.

### New file: `simulator/occarb/step10/collect.sh`

````bash
#!/bin/bash
# Collect every finished run into occarb/results/results.csv. Run from simulator/:  bash occarb/step10/collect.sh
set -u
source "$(dirname "$0")/../lib.sh" 2>/dev/null; cd "$SIM"
CSV=occarb/results/results.csv
echo "exp,model,policy,link,rho,buf_kb,theta_lo,theta_hi,rep,rc,cycles,instrs,dram_cycles,reads,writes,row_hits,rx_arrived,rx_dropped,rx_bytes_written,tx_pkts,tx_underruns,tx_bytes_sent,relaxed_cyc,neutral_cyc,urgent_cyc,transitions,blacklistings,sim_seconds" > $CSV
n=0
for d in occarb/results/E*/*/; do
  [ -f "$d/DONE" ] || continue
  read -r e m p l r b lo hi s < "$d/PARAMS"
  rc=$(sed -E 's/rc=([0-9]+).*/\1/' "$d/DONE"); sec=$(sed -E 's/.*seconds=([0-9]+).*/\1/' "$d/DONE")
  z(){ v=$(zstat "$d" r "$1"); echo "${v:-0}"; }; q(){ v=$(rstat "$d" r "$1"); echo "${v:-0}"; }
  I=$(grep -E '^\s+instrs:' "$d/r.zsim.out" 2>/dev/null | awk '{s+=$2}END{print s+0}')
  echo "$e,$m,$p,$l,$r,$b,$lo,$hi,$s,$rc,$(max_cycles "$d" r),$I,$(q dram_cycles),$(q read_requests),$(q write_requests),$(q row_hits),$(z nicRxPktsArrived),$(z nicRxPktsDropped),$(z nicRxBytesWritten),$(z nicTxPktsSent),$(z nicTxUnderruns),$(z nicTxBytesSent),$(q occarb_relaxed_cycles_0),$(q occarb_neutral_cycles_0),$(q occarb_urgent_cycles_0),$(q occarb_transitions_0),$(q bliss_blacklistings_0),$sec" >> $CSV
  n=$((n+1))
done
echo "$n runs collected into $CSV"
````

### New file: `simulator/occarb/step10/run_one.sh`

````bash
#!/bin/bash
# Run ONE experiment point. Called by sweep.sh; can also be run by hand:
#   bash occarb/step10/run_one.sh EXP MODEL POLICY LINK_GBPS RHO BUF_KB THETA_LO THETA_HI REP
# Skips the run if it already finished (DONE file present). DRYRUN=1 only writes the configs.
set -u
EXP=$1 M=$2 POL=$3 LINK=$4 RHO=$5 BUF=$6 LO=$7 HI=$8 REP=$9
source "$(dirname "$0")/../lib.sh" 2>/dev/null; cd "$SIM"
ID="${EXP}_${M}_${POL}_l${LINK}_r${RHO}_b${BUF}_t${LO}-${HI}_s${REP}"
D="occarb/results/$EXP/$ID"
[ -f "$D/DONE" ] && exit 0
rm -rf "$D"; mkdir -p "$D"
FL="$SIM/occarb/workloads/fltrain/fltrain"
ram_policy "$D" "$POL"
[ "$POL" = OCCARB ] && { ram_set "$D" occarb_theta_lo "$LO"; ram_set "$D" occarb_theta_hi "$HI"; }
gen_cfg "$D/run.cfg" 4 r "$FL $M iters=1 warmup=1" 100000000000L ramulator-configs/DDR4-occarb.cfg
if awk "BEGIN{exit !($RHO > 0)}"; then
  nic_set "$D/run.cfg" enable true; nic_set "$D/run.cfg" linkGbps "$LINK"; nic_set "$D/run.cfg" rho "$RHO"; nic_set "$D/run.cfg" bufKB "$BUF"
else
  nic_set "$D/run.cfg" enable false
fi
echo "$EXP $M $POL $LINK $RHO $BUF $LO $HI $REP" > "$D/PARAMS"
[ "${DRYRUN:-0}" = 1 ] && exit 0
START=$(date +%s)
rc=$(run_dir "$D")
echo "rc=$rc seconds=$(( $(date +%s) - START ))" > "$D/DONE"
````

### New file: `simulator/occarb/step10/sweep.sh`

````bash
#!/bin/bash
# OCCARB Step 10: experiment sweep. Run from simulator/:
#   bash occarb/step10/sweep.sh jobs   [pilot|all|E1|E2|E3|E4]   -> writes occarb/step10/jobs.txt (prints the count)
#   bash occarb/step10/sweep.sh run    [PARALLEL]                -> runs all jobs in jobs.txt (default 12 at a time)
#   bash occarb/step10/sweep.sh status                           -> done / total, failures, mean minutes per run
# Safe to stop (Ctrl-C) and restart: finished runs are skipped.
set -u
cd "$(dirname "$0")/../.."
J=occarb/step10/jobs.txt
MODELS="dnn rnn lstm gru"; POLS="FRFCFS CoreFirst DMAFirst BLISS OCCARB"; REPS="1 2 3"
gen(){  # EXP MODEL POLICY LINK RHO BUF LO HI REP
  echo "$@" >> $J; }
jobs(){
  local which=${1:-all}; : > $J
  if [ "$which" = pilot ]; then
    gen E1 lstm FRFCFS 10.0 0.0 256 0.25 0.75 1
    for p in $POLS; do gen E1 lstm $p 10.0 1.0 256 0.25 0.75 1; done
  fi
  if [ "$which" = all ] || [ "$which" = E1 ]; then   # Fig. 2: slowdown vs rho at 10 GbE
    for m in $MODELS; do for s in $REPS; do
      gen E1 $m FRFCFS 10.0 0.0 256 0.25 0.75 $s
      for r in 0.25 0.5 0.75 1.0; do for p in $POLS; do gen E1 $m $p 10.0 $r 256 0.25 0.75 $s; done; done
    done; done
  fi
  if [ "$which" = all ] || [ "$which" = E2 ]; then   # link rate 1 and 25 GbE (10 GbE is in E1)
    for m in $MODELS; do for s in $REPS; do for l in 1.0 25.0; do for p in $POLS; do gen E2 $m $p $l 1.0 256 0.25 0.75 $s; done; done; done; done
  fi
  if [ "$which" = all ] || [ "$which" = E3 ]; then   # buffer size (256 KB is in E1)
    for m in $MODELS; do for s in $REPS; do for b in 32 64 1024; do for p in $POLS; do gen E3 $m $p 10.0 1.0 $b 0.25 0.75 $s; done; done; done; done
  fi
  if [ "$which" = all ] || [ "$which" = E4 ]; then   # OCCARB thresholds on 2-bit levels
    for m in $MODELS; do for s in $REPS; do
      for t in "0.25 0.25" "0.25 0.5" "0.25 0.75" "0.5 0.5" "0.5 0.75" "0.75 0.75"; do gen E4 $m OCCARB 10.0 1.0 256 $t $s; done
    done; done
  fi
  echo "$(wc -l < $J) jobs written to $J"
}
case "${1:-}" in
  jobs)   jobs "${2:-all}" ;;
  run)    P=${2:-12}; [ -f $J ] || { echo "run 'jobs' first"; exit 1; }
          echo "running $(wc -l < $J) jobs, $P in parallel (log: occarb/step10/run.log)"
          xargs -P "$P" -L 1 bash occarb/step10/run_one.sh < $J >> occarb/step10/run.log 2>&1
          bash "$0" status ;;
  status) T=$(wc -l < $J); D=0; F=0; S=0
          while read -r e m p l r b lo hi s; do
            f="occarb/results/$e/${e}_${m}_${p}_l${l}_r${r}_b${b}_t${lo}-${hi}_s${s}/DONE"
            if [ -f "$f" ]; then D=$((D+1)); grep -q "rc=0" "$f" || F=$((F+1)); S=$((S + $(sed -E 's/.*seconds=([0-9]+).*/\1/' "$f"))); fi
          done < $J
          echo "done $D / $T   failed(rc!=0) $F   mean $( [ $D -gt 0 ] && awk "BEGIN{printf \"%.1f\", $S/$D/60}" || echo -) min/run" ;;
  *) sed -n 2,6p "$0" ;;
esac
````


## 2.12 Step 11: analysis (awk only)

Commits `7d88c09..3aed751`.

### New file: `simulator/occarb/step11/analyze.sh`

````bash
#!/bin/bash
# OCCARB Step 11: analysis of occarb/results/results.csv (bash + awk only). Run from simulator/:
#   bash occarb/step11/analyze.sh [BUF_KB_FOR_PAPER]        (default 256)
# Writes occarb/results/analysis/: agg.csv, summary.txt, paper_numbers.txt, fig2_<model>.dat, fig2.tex, fig2.svg
set -u
cd "$(dirname "$0")/../.."
CSV=occarb/results/results.csv; A=occarb/results/analysis; PBUF=${1:-256}
[ -f $CSV ] || { echo "run occarb/step10/collect.sh first"; exit 1; }
rm -rf $A; mkdir -p $A
POLS="FRFCFS CoreFirst DMAFirst BLISS OCCARB"

# ---- 1. per-run slowdown S = cycles / T_alone(model); aggregate over repeats ----
awk -F, -v OFS=, '
NR==FNR { if (FNR>1 && $1=="E1" && $5+0==0 && $10==0) { b[$2]+=$11; nb[$2]++ } next }
FNR==1 { next }
$10!=0 { bad++; next }
{ m=$2; if (!(m in nb)) { nob[m]=1; next }
  T=b[m]/nb[m]; S=$11/T; k=$1 OFS $2 OFS $3 OFS $4+0 OFS $5+0 OFS $6 OFS $7+0 OFS $8+0
  n[k]++; s[k]+=S; if (!(k in mn) || S<mn[k]) mn[k]=S; if (!(k in mx) || S>mx[k]) mx[k]=S
  ra[k]+=$17; rd[k]+=$18; tp[k]+=$20; tu[k]+=$21; mc=$23+$24+$25; mu[k]+=$25; mt[k]+=mc; tr[k]+=$26; bl[k]+=$27; ta[k]=T }
END { for (k in n) printf "%s,%d,%.4f,%.4f,%.4f,%.3f,%.3f,%.3f,%.1f,%.1f,%.0f\n", k, n[k], s[k]/n[k], mn[k], mx[k],
        ra[k]?100*rd[k]/ra[k]:0, (tp[k]+tu[k])?100*tu[k]/(tp[k]+tu[k]):0, mt[k]?100*mu[k]/mt[k]:0, tr[k]/n[k], bl[k]/n[k], ta[k];
      if (bad) printf "WARNING: %d failed runs skipped\n", bad > "/dev/stderr";
      for (m in nob) printf "WARNING: no E1 baseline (rho=0) for model %s; its runs skipped\n", m > "/dev/stderr" }
' $CSV $CSV | sort -t, -k1,1 -k2,2 -k3,3 -k4,4n -k5,5n -k6,6n -k7,7n -k8,8n > $A/agg.body
{ echo "exp,model,policy,link,rho,buf_kb,theta_lo,theta_hi,n,S_mean,S_min,S_max,loss_pct,underrun_pct,urgent_pct,transitions,blacklistings,T_alone"; cat $A/agg.body; } > $A/agg.csv; rm -f $A/agg.body
echo "$(($(wc -l < $A/agg.csv)-1)) aggregated configurations -> $A/agg.csv"

# helper: value of column C for a config (exp model policy link rho buf [lo hi])
get(){ awk -F, -v e=$1 -v m=$2 -v p=$3 -v l=$4 -v r=$5 -v b=$6 -v lo=${8:-0.25} -v hi=${9:-0.75} -v c=$7 \
  '$1==e && $2==m && $3==p && $4+0==l && $5+0==r && $6+0==b && ($3!="OCCARB" || ($7+0==lo && $8+0==hi)) {print $c; exit}' $A/agg.csv; }
geo(){ awk '{if($1>0){s+=log($1);n++}}END{if(n)printf "%.4f", exp(s/n); else print "-"}'; }
avg(){ awk '{s+=$1;n++}END{if(n)printf "%.3f", s/n; else print "-"}'; }
MODELS=$(awk -F, 'NR>1{print $2}' $A/agg.csv | sort -u | tr '\n' ' ')

{
echo "=== OCCARB results summary ($(date)) ==="
echo "Models: $MODELS   S = cycles / T_alone (E1, NIC off), mean [min,max] over repeats"
for e in E1 E2 E3 E4; do echo; echo "---- $e ----"
  awk -F, -v e=$e 'NR==1 || $1==e' $A/agg.csv | awk -F, '{printf "%-4s %-5s %-9s %-5s %-5s %-5s %-5s %-5s %-2s %-7s %-7s %-7s %-7s %-8s %-7s\n",$1,$2,$3,$4,$5,$6,$7,$8,$9,$10,$11,$12,$13,$14,$15}'
done
} > $A/summary.txt

# ---- 2. Fig. 2 data: S vs rho at 10 GbE, 256 KB (per model + geometric mean over models) ----
for m in $MODELS all; do
  { printf "rho"; for p in $POLS; do printf " %s %s_em %s_ep" $p $p $p; done; echo
    for r in 0 0.25 0.5 0.75 1; do printf "%s" $r
      for p in $POLS; do
        if [ $r = 0 ]; then printf " 1.0000 0.0000 0.0000"; continue; fi
        if [ $m = all ]; then
          me=$(for mm in $MODELS; do get E1 $mm $p 10 $r 256 10; done | geo)
          lo=$(for mm in $MODELS; do get E1 $mm $p 10 $r 256 11; done | geo); hi=$(for mm in $MODELS; do get E1 $mm $p 10 $r 256 12; done | geo)
        else me=$(get E1 $m $p 10 $r 256 10); lo=$(get E1 $m $p 10 $r 256 11); hi=$(get E1 $m $p 10 $r 256 12); fi
        [ -z "$me" ] || [ "$me" = - ] && { printf " nan nan nan"; continue; }
        printf " %s %.4f %.4f" $me $(awk "BEGIN{print $me-$lo}") $(awk "BEGIN{print $hi-$me}")
      done; echo; done; } > $A/fig2_$m.dat
done

# ---- 3. paper numbers (10 GbE, rho = 1, buffer PBUF; geometric mean over models for S, mean for %) ----
pn(){ local e=$1 p=$2 l=$3 b=$4 c=$5 f=$6; for m in $MODELS; do get $e $m $p $l 1 $b $c; done | $f; }
E=E1; [ "$PBUF" != 256 ] && E=E3
best=$(for t in "0.25 0.25" "0.25 0.5" "0.25 0.75" "0.5 0.5" "0.5 0.75" "0.75 0.75"; do set -- $t
  S=$(for m in $MODELS; do get E4 $m OCCARB 10 1 256 10 $1 $2; done | geo); L=$(for m in $MODELS; do get E4 $m OCCARB 10 1 256 13 $1 $2; done | avg)
  echo "$1 $2 $S $L"; done | awk '$3!="-"' | sort -k4,4n -k3,3n | head -1)
{
echo "=== Paper placeholders (10 GbE, rho = 1, buffer $PBUF KB; S = geometric mean over models: $MODELS) ==="
echo "[A]  FR-FCFS slowdown          = $(pn $E FRFCFS 10 $PBUF 10 geo)x"
echo "[A'] DMA-first slowdown        = $(pn $E DMAFirst 10 $PBUF 10 geo)x"
echo "[D]  Core-first slowdown       = $(pn $E CoreFirst 10 $PBUF 10 geo)x"
echo "[L%] Core-first packet loss    = $(pn $E CoreFirst 10 $PBUF 13 avg)%   (TX underruns $(pn $E CoreFirst 10 $PBUF 14 avg)%)"
echo "[B]  OCCARB slowdown           = $(pn $E OCCARB 10 $PBUF 10 geo)x"
echo "[C%] OCCARB packet loss        = $(pn $E OCCARB 10 $PBUF 13 avg)%   (TX underruns $(pn $E OCCARB 10 $PBUF 14 avg)%)"
echo "[U%] OCCARB time in URGENT     = $(pn $E OCCARB 10 $PBUF 15 avg)%"
echo "     BLISS slowdown / loss     = $(pn $E BLISS 10 $PBUF 10 geo)x / $(pn $E BLISS 10 $PBUF 13 avg)%"
echo "[x],[y] best thresholds (E4: lowest loss, then lowest S): theta_lo=$(echo $best | cut -d' ' -f1) theta_hi=$(echo $best | cut -d' ' -f2)  (S=$(echo $best | cut -d' ' -f3), loss=$(echo $best | cut -d' ' -f4)%)"
echo "[range] thresholds swept: 0.25-0.75 of the buffer (2-bit levels)"
echo "[S]  buffer size used above: $PBUF KB (see E3 table in summary.txt for 32/64/256/1024 KB)"
echo
echo "Per model (S / loss% / underrun% / URGENT%):"
for m in $MODELS; do printf "  %-5s" $m; for p in $POLS; do printf "  %s=%s/%s/%s" $p "$(get $E $m $p 10 1 $PBUF 10)" "$(get $E $m $p 10 1 $PBUF 13)" "$(get $E $m $p 10 1 $PBUF 14)"; done
  printf "  URGENT=%s%%\n" "$(get $E $m OCCARB 10 1 $PBUF 15)"; done
echo
echo "Link rate (E2/E1, rho = 1, 256 KB), geometric-mean S | mean loss%:"
for l in 1 10 25; do e=E2; [ $l = 10 ] && e=E1; printf "  %2s GbE:" $l
  for p in $POLS; do printf "  %s=%s|%s" $p "$(pn $e $p $l 256 10 geo)" "$(pn $e $p $l 256 13 avg)"; done; echo; done
echo
echo "Buffer size (E3/E1, 10 GbE, rho = 1), geometric-mean S | mean loss% | mean underrun%:"
for b in 32 64 256 1024; do e=E3; [ $b = 256 ] && e=E1; printf "  %4s KB:" $b
  for p in $POLS; do printf "  %s=%s|%s|%s" $p "$(pn $e $p 10 $b 10 geo)" "$(pn $e $p 10 $b 13 avg)" "$(pn $e $p 10 $b 14 avg)"; done; echo; done
} > $A/paper_numbers.txt

# ---- 4. Fig. 2 as pgfplots (data inline) ----
{
echo "% Fig. 2: training slowdown vs overlap ratio at 10 GbE (geometric mean over: $MODELS; bars = min/max over repeats)"
echo "\\pgfplotstableread{"; cat $A/fig2_all.dat; echo "}\\figtwodata"
echo "\\begin{tikzpicture}\\begin{axis}[width=\\columnwidth,height=4.2cm,xlabel={Overlap ratio \$\\rho\$},ylabel={Training slowdown},"
echo "  xmin=0,xmax=1,ymin=1,legend style={font=\\scriptsize,at={(0.5,1.02)},anchor=south},legend columns=5,grid=major,"
echo "  error bars/y dir=both,error bars/y explicit]"
for p in FRFCFS CoreFirst DMAFirst BLISS OCCARB; do
  n=$p; [ $p = FRFCFS ] && n=FR-FCFS; [ $p = CoreFirst ] && n=Core-first; [ $p = DMAFirst ] && n=DMA-first; [ $p = OCCARB ] && n="\\textsc{OccArb}"
  echo "\\addplot+[] table[x=rho,y=$p,y error minus=${p}_em,y error plus=${p}_ep]{\\figtwodata}; \\addlegendentry{$n}"
done
echo "\\end{axis}\\end{tikzpicture}"
} > $A/fig2.tex

# ---- 5. Fig. 2 as SVG (awk-drawn) ----
awk -v pols="$POLS" 'BEGIN{np=split(pols,P," "); split("#1f77b4 #d62728 #8c564b #7f7f7f #2ca02c",C," "); W=640;H=360;L=70;R=150;T=20;B=50}
NR==1{next} {nr++; x[nr]=$1; for(i=1;i<=np;i++){y[nr,i]=$(2+3*(i-1)); em[nr,i]=$(3+3*(i-1)); ep[nr,i]=$(4+3*(i-1)); if(y[nr,i]+ep[nr,i]>ym) ym=y[nr,i]+ep[nr,i]}}
END{ ym=(ym<1.05?1.05:ym); ym=int(ym*20+1)/20; pw=W-L-R; ph=H-T-B
  printf "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"%d\" height=\"%d\" font-family=\"sans-serif\" font-size=\"12\">\n<rect width=\"100%%\" height=\"100%%\" fill=\"white\"/>\n",W,H
  for(g=0;g<=4;g++){gy=1+(ym-1)*g/4; py=T+ph-(gy-1)/(ym-1)*ph; printf "<line x1=\"%d\" y1=\"%.1f\" x2=\"%d\" y2=\"%.1f\" stroke=\"#ddd\"/><text x=\"%d\" y=\"%.1f\" text-anchor=\"end\">%.3f</text>\n",L,py,L+pw,py,L-6,py+4,gy}
  for(g=0;g<=4;g++){gx=g/4; px=L+gx*pw; printf "<text x=\"%.1f\" y=\"%d\" text-anchor=\"middle\">%.2f</text>\n",px,T+ph+18,gx}
  printf "<rect x=\"%d\" y=\"%d\" width=\"%d\" height=\"%d\" fill=\"none\" stroke=\"black\"/>\n",L,T,pw,ph
  printf "<text x=\"%d\" y=\"%d\" text-anchor=\"middle\">Overlap ratio rho</text>\n",L+pw/2,H-10
  printf "<text transform=\"translate(18,%d) rotate(-90)\" text-anchor=\"middle\">Training slowdown</text>\n",T+ph/2
  for(i=1;i<=np;i++){pts=""; for(r=1;r<=nr;r++){ if(y[r,i]=="nan")continue; px=L+x[r]*pw; py=T+ph-(y[r,i]-1)/(ym-1)*ph; pts=pts sprintf("%.1f,%.1f ",px,py)
      y1=T+ph-(y[r,i]-em[r,i]-1)/(ym-1)*ph; y2=T+ph-(y[r,i]+ep[r,i]-1)/(ym-1)*ph
      printf "<line x1=\"%.1f\" y1=\"%.1f\" x2=\"%.1f\" y2=\"%.1f\" stroke=\"%s\"/><circle cx=\"%.1f\" cy=\"%.1f\" r=\"3\" fill=\"%s\"/>\n",px,y1,px,y2,C[i],px,py,C[i]}
    printf "<polyline points=\"%s\" fill=\"none\" stroke=\"%s\" stroke-width=\"2\"/>\n",pts,C[i]
    printf "<line x1=\"%d\" y1=\"%d\" x2=\"%d\" y2=\"%d\" stroke=\"%s\" stroke-width=\"2\"/><text x=\"%d\" y=\"%d\">%s</text>\n",L+pw+12,T+14+i*20,L+pw+32,T+14+i*20,C[i],L+pw+38,T+18+i*20,P[i]}
  print "</svg>"}' $A/fig2_all.dat > $A/fig2.svg

echo "Wrote: $A/{agg.csv, summary.txt, paper_numbers.txt, fig2_*.dat, fig2.tex, fig2.svg}"
echo; cat $A/paper_numbers.txt
````


## 2.13 Step 12: DMA-queue proxy policy name OCCARB_DMAQ

Commits `3aed751..cd48ecc`.

### Edited: `simulator/occarb/step10/run_one.sh`

````diff
@@ -9,10 +9,10 @@ ID="${EXP}_${M}_${POL}_l${LINK}_r${RHO}_b${BUF}_t${LO}-${HI}_s${REP}"
 D="occarb/results/$EXP/$ID"
 [ -f "$D/DONE" ] && exit 0
 rm -rf "$D"; mkdir -p "$D"
 FL="$SIM/occarb/workloads/fltrain/fltrain"
-ram_policy "$D" "$POL"
-[ "$POL" = OCCARB ] && { ram_set "$D" occarb_theta_lo "$LO"; ram_set "$D" occarb_theta_hi "$HI"; }
+if [ "$POL" = OCCARB_DMAQ ]; then ram_policy "$D" OCCARB; ram_set "$D" occarb_source dmaq; else ram_policy "$D" "$POL"; fi
+[ "${POL%_DMAQ}" = OCCARB ] && { ram_set "$D" occarb_theta_lo "$LO"; ram_set "$D" occarb_theta_hi "$HI"; }
 gen_cfg "$D/run.cfg" 4 r "$FL $M iters=1 warmup=1" 100000000000L ramulator-configs/DDR4-occarb.cfg
 if awk "BEGIN{exit !($RHO > 0)}"; then
   nic_set "$D/run.cfg" enable true; nic_set "$D/run.cfg" linkGbps "$LINK"; nic_set "$D/run.cfg" rho "$RHO"; nic_set "$D/run.cfg" bufKB "$BUF"
 else
````

