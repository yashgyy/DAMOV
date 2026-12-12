# ALIGNAGG on DAMOV-SIM: Progress

Tracks where the implementation stands. The code and tests for each step are in
[`IMPLEMENTATION_GUIDE.md`](IMPLEMENTATION_GUIDE.md). Reference copies of all code are on
this branch under `workloads/fedavg/`, identical to the guide.

**Status key:** Not started · Waiting for you · Done

## Steps

| # | Step | Status | Tests | Done on |
|---|---|---|---|---|
| 1 | Dense FedAvg workload: client-major and ALIGNAGG layouts | Done | 411 checks + end-to-end | 2026-12-12 |
| 2 | Choose ALIGNAGG work by the core a thread runs on (`getcpu`) | Done | 411 + 392 checks + end-to-end | 2026-12-12 |
| 3 | Ramulator local/remote vault counters + first ZSim smoke test | Waiting for you | Ramulator unit test (3 runs) + ZSim smoke test (S1–S5) | — |
| 4 | Extensions: fold-on-arrival and sparse top-k | Not started | — | — |
| 5 | Register the workload with DAMOV-SIM (command file, configs) | Not started | — | — |
| 6 | 64-core NDP mapping in the hop model | Not started | — | — |
| 7 | Run the sweep | Not started | — | — |
| 8 | Extract metrics and energy, fill in the paper | Not started | — | — |

The plan was renumbered on 2026-12-12: Step 2 ("verify mapping and pinning") was split into
Step 2 (fix thread-to-core assignment in the workload) and Step 3 (Ramulator counters and
the first simulation that checks both), after reading ZSim's scheduler showed thread t is
not guaranteed to run on core t.

## Step log

### Step 1: Dense FedAvg workload (Done)

- **Prepared:** 2026-12-10. Verified in the cloud session: `411 checks passed, 0 failed`,
  end-to-end checksums match. Planted bugs caught (wrong vault: 4 checks fail; skipped
  units when T < 32: 90 checks fail).
- **Your run (2026-12-12, inside container `damov_neardata_fedavg`):**

  ```
  411 checks passed, 0 failed
  STEP 1 TESTS PASSED
  END-TO-END: checksums match
  ```

- **Changes made:**
  - Added `workloads/fedavg/fedavg.c`
  - Added `workloads/fedavg/test_step1.c`
  - Added `workloads/fedavg/Makefile`
- **Issue hit:** VS Code could not save files (`EACCES`), because the Docker container runs
  as root and had created root-owned files. Fixed with `sudo chown -R` on the host. See
  "Working environment" in the guide.

### Step 2: Choose work by core id (Done)

- **Prepared:** 2026-12-12. Verified in the cloud session: Step 1 tests still
  `411 passed`, Step 2 `392 checks passed, 0 failed`, both end-to-end checks pass, no
  compiler warnings. Planted bug caught (unit chosen by thread id in core-id mode:
  103 checks fail).
- **Your run (2026-12-12, inside the container):**

  ```
  411 checks passed, 0 failed
  STEP 1 TESTS PASSED
  392 checks passed, 0 failed
  STEP 2 TESTS PASSED
  END-TO-END: checksums match
  END-TO-END: thread-id affinity OK
  ```

- **Changes:**
  - Replaced `workloads/fedavg/fedavg.c` (`AFFINITY` argument, `getcpu`, affinity report)
  - Added `workloads/fedavg/test_step2.c`
  - Replaced `workloads/fedavg/Makefile` (runs all tests)

### Step 3: Vault counters and first simulation (Waiting for you)

- **Prepared:** 2026-12-12.
- **Verified in the cloud session:**
  - Patched Ramulator builds; unit test passes for 32 PIM cores (5 checks), 64 PIM cores
    (5 checks) and host mode (4 checks).
  - The test confirms the Step 1 assumption inside Ramulator: an address with
    `(addr >> 8) & 31 = v` goes to vault v.
  - Fails as it should on unmodified Ramulator (counters missing) and on a planted bug
    (home vault = `coreid` instead of `coreid % 32`: 64-core case fails).
  - Smoke-test script checked with a fake ZSim: passes a correct run; fails on high
    ALIGNAGG remote fraction, low baseline fraction, missing stats, `affinity: BROKEN`,
    missing ZSim. Found and fixed: stale results from an earlier run were being read.
  - ZSim itself could not be run in the cloud session (needs the container's Pin and
    compiler).
- **Your run 3a, attempt 1 (2026-12-12): FAILED.** T1 and T2 passed; T3/T4 failed with
  local = remote = 0 for every core (32 PIM cores). Diagnosis: the counters exist and are
  printed, but the counting code (Edit 3) never runs on the PIM path, most likely because
  it was inserted into the host (non-PIM) copy of the same lines. Guide updated with a
  `grep` check of Edit 3's position.
  Confirmed from your file: the block was inside the host branch
  (`else{ Packet packet = form_request_packet(req); ...}`). Fix: move it into the
  `if(pim_mode_enabled){` block, after `++mem_req_count;`, before `return true;`.
- **Your run 3a, attempt 2:** _pending_
- **Your run 3b (ZSim smoke test):** _pending_
- **Changes:**
  - Edited `simulator/ramulator/HMC_Memory.h` (4 additions: declare, initialise, count,
    summarise `local_vault_requests`, `remote_vault_requests`, `remote_vault_fraction`)
  - Added `simulator/tests/alignagg/test_step3_ramulator.cpp`
  - Added `simulator/tests/alignagg/Makefile`
  - Added `simulator/tests/alignagg/smoke_step3.sh`

## Decisions

| Date | Decision | Reason |
|---|---|---|
| 2026-12-10 | Keep DAMOV's default address mapping (`RoCoBaVa`) and build ALIGNAGG's unit regions from 256 B blocks with vault bits = p | needs no simulator change and leaves the baselines exactly as DAMOV defines them |
| 2026-12-10 | Use DAMOV's existing NoC hop model (`sim.networkOverhead`) as the remote-access penalty | it already exists; no new penalty code |
| 2026-12-10 | Compile with `-march=x86-64` (SSE2 only) | the Pin version ZSim uses may not decode AVX |
| 2026-12-12 | Under ZSim, choose ALIGNAGG work by the core a thread runs on (raw `getcpu` system call), not by OpenMP thread id | ZSim assigns cores in wake-up order; it intercepts `getcpu` and returns the simulated core |
| 2026-12-12 | Client-major baseline keeps the plain OpenMP split | it represents the natural layout without any placement awareness |
| 2026-12-12 | Home vault of PIM core c is `c % 32`; count local/remote per core in Ramulator's PIM path, for accepted requests only | matches the work split in `fedavg.c` for up to 64 cores; refused requests are retried and would be double-counted |
| 2026-12-12 | Existing files are described as edits (find this, add that), never sent as whole files; new files in full | your preference |
| 2026-12-12 | Test Ramulator through `RamulatorWrapper` in a standalone C++ program | checks the counters and the vault mapping without needing ZSim |

## Environment

- Server `moore`, repo at `/home/neardata_fedavg/DAMOV`, mounted at `/DAMOV` in Docker
  container `damov_neardata_fedavg`. Edit on the host (VS Code), build and run in the
  container.
- After running anything in the container, run
  `sudo chown -R neardata_fedavg:"$(id -gn neardata_fedavg)" /home/neardata_fedavg/DAMOV`
  on the host if VS Code reports permission errors.

## Open issues

- Inside ZSim: confirm `affinity: OK` and near-zero remote accesses for ALIGNAGG (Step 3, waiting for your run).
- 64 NDP cores with 32 vaults: the hop model assumes one core per vault (Step 6).
- ResNet-50 with K = 128 needs about 13 GB; configurations will be scaled down (Step 7).
- DAMOV prints no energy directly; an energy model is needed (Step 8).
