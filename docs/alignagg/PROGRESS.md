# ALIGNAGG on DAMOV-SIM: Progress

Tracks where the implementation stands. The code and tests for each step are in
[`IMPLEMENTATION_GUIDE.md`](IMPLEMENTATION_GUIDE.md). Reference copies of all code are on
this branch under `workloads/fedavg/`, identical to the guide.

**Status key:** Not started · Waiting for you · Done

## Current status (22 Dec 2026)

- **CAL letter** (`paper/cal/main.tex`, `paper/cal/main.pdf`, 4 pages, 23 references): sent for
  internal review. Title "ALIGNAGG: Unit-Local Near-Data Aggregation for Federated Averaging".
  Every number and its source: PAPER_NUMBERS.md, section "Final CAL letter".
- **Main design in the letter:** AlignAgg = aligned client-major buffers + per-unit traversal (runs
  `ndp_cmv`, layout 2). AlignAgg-I = Eq. 2 placement (runs `ndp_aa`, layout 1), used for
  fold-on-arrival, the in-order runs and Table III. Sparse = AlignAgg (buckets), the `ndp_aa` sparse runs.
- **Code:** unchanged since Step 15 (`workloads/fedavg/fedavg.c`, `Makefile`, `test_cmv.c`,
  `simulator/scripts/alignagg_configs.sh`). Step 16 code was written and reverted, never run.
- **Not done, by decision:** Step 16 (bank-stagger test of AlignAgg-I's gain), in-order runs for
  AlignAgg, a co-running experiment for the freed host bandwidth.
- **Before external submission (yours):** CAL review mode (single/double blind) and page rules,
  the "Manuscript received XX" line, an artifact link, and a last Scholar/DBLP check of the
  "not aware of" claim (LITERATURE_INDRAM.md).
- **Next venue:** HPDC 2027 extension on in-DRAM secure aggregation (HPDC_PLAN.md), not started.

## Steps

| # | Step | Status | Tests | Done on |
|---|---|---|---|---|
| 1 | Dense FedAvg workload: client-major and ALIGNAGG layouts | Done | 411 checks + end-to-end | 2026-12-12 |
| 2 | Choose ALIGNAGG work by the core a thread runs on (`getcpu`) | Done | 411 + 392 checks + end-to-end | 2026-12-12 |
| 3 | Ramulator local/remote vault counters + first ZSim smoke test | Done | Ramulator unit test (3 runs) + ZSim smoke test (S1–S5) | 2026-12-12 |
| 4 | Extensions: fold-on-arrival and sparse top-k | Done | 411 + 392 + 919 checks + 4 end-to-end; 2 ZSim smoke runs | 2026-12-12 |
| 5 | Register the workload with DAMOV-SIM (config generator, runner, checker) | Done | 38 unit checks (bash); 8-run ZSim mini-sweep (C1–C5); prefetcher fix at 4/16/32/64 cores; DDR4 host smoke run | 2026-12-12 |
| 6 | Remote-vault penalty actually applied; correct for 64 NDP cores | Done | Ramulator test (6 runs, T1–T6) + ZSim runs at 4/32/64 cores | 2026-12-12 |
| 7 | Run the sweep | Done (main 576/576, aav2 144/144) | checker C1–C5 on every batch | — |
| 8 | Extract metrics and energy, fill in the paper | Done (see Steps 10 and 13) | 26 checks + run on `cal` | — |
| 9 | Kernel v2 for ALIGNAGG (vault interleaving, fold accumulator placement) | Done (v2 final; aav2 144/144) | 1152 checks + 9 end-to-end; v1 tests unchanged | — |
| 10 | Final results and energy (DAMOV energy model) | Done | 14 energy checks; 576/576 runs, 0 missing | 2026-12-14 |
| 11 | Extra experiments for the ESL letter (repeats, host on HMC, in-order NDP, arrival writes) | Done | repeats 24, hosthmc 72, hosthmc2 24, in-order 72, arrival 12 runs | 2026-12-16 |
| 12 | Rated memory clock switch (`sys.mem.ratedMemClock`) and rated-clock runs | Done | clock test (off 35.1 GB/s, on 17.5 GB/s); 30 runs, all log "rated memory clock: on" | 2026-12-16 |
| 13 | ESL letter (4 pages, 786 configurations) | Done; not submitted (superseded by the CAL letter) | all claims checked against `results/`; 4 pages, no overfull lines, all 23 references cited | 2026-12-21 |
| 14 | Aligned client-major baseline `ndp_cmv` (CAL review issue 1) | Done (30 runs) | 27 checks + end-to-end; planted bug caught; 30/30 runs | 2026-12-22 |
| 15 | CAL open items: AlignAgg energy, DDR5 bound, what limits NDP | Done (no new runs) | energy for 30 runs; Ramulator stats of 7 runs | 2026-12-22 |
| 16 | Bank-stagger test of AlignAgg-I's gain (`ndp_cmo`) | Dropped (code reverted) | `make testodd` passed before revert | — |
| 17 | CAL letter (4 pages, 816 configurations) | Sent for internal review | all numbers checked against `results/`; 4 pages, no overfull lines, 23 references in first-citation order | 2026-12-22 |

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

### Step 3: Vault counters and first simulation (Done)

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
- **Your run 3a, attempt 2 (2026-12-12): PASSED** (after moving Edit 3 into the PIM branch):

  ```
  ./test_step3_ramulator 32 pim   ->  5 checks passed, 0 failed
  ./test_step3_ramulator 64 pim   ->  5 checks passed, 0 failed
  ./test_step3_ramulator 4 host   ->  4 checks passed, 0 failed
  STEP 3 RAMULATOR TESTS PASSED
  ```

- **Your run 3b (ZSim smoke test, 2026-12-12): PASSED.**

  | Run | `remote_vault_fraction` |
  |---|---|
  | ALIGNAGG, work by core id (`aa_core`) | **0.007154** |
  | client-major (`cm`) | 0.968404 (ideal 31/32 = 0.969) |
  | ALIGNAGG, work by thread id (`aa_thread`, diagnostic) | 0.968867 |

  ```
  PASS  S1 ROI reached in all runs
  PASS  S2 ALIGNAGG prints 'affinity: OK' (each thread on its own core, no migration)
  PASS  S3 checksums match: ALIGNAGG checksum=499500.027068 / client-major checksum=499500.027068
  PASS  S4 ALIGNAGG remote_vault_fraction < 0.10 (got 0.007154)
  PASS  S5 client-major remote_vault_fraction > 0.85 (got 0.968404, ideal 31/32 = 0.97)
  aa_core slot map (thread:slot): 0:0 1:20 2:22 3:21 4:23 5:25 6:11 7:24 8:31 9:28 10:8 11:16
    12:1 13:7 14:9 15:18 16:19 17:13 18:30 19:14 20:12 21:4 22:10 23:17 24:29 25:5 26:26
    27:15 28:27 29:3 30:6 31:2
  STEP 3 SMOKE TEST PASSED
  ```

  **Findings:** (1) Step 1's vault mapping and Step 2's core-id work split are confirmed
  inside the simulator: ALIGNAGG reads 99.3 % of its data from the local vault.
  (2) ZSim scheduled threads onto scrambled cores (slot map above). Splitting by thread id
  instead of core id makes ALIGNAGG exactly as remote as the baseline (0.969), so Step 2
  was essential.
- **Note:** `scons` reported ZSim "up to date" after the Ramulator change; ZSim loads
  `libramulator.so` at run time, so rebuilding Ramulator (`compile.sh r`) was enough.
- **Changes:**
  - Edited `simulator/ramulator/HMC_Memory.h` (4 additions: declare, initialise, count,
    summarise `local_vault_requests`, `remote_vault_requests`, `remote_vault_fraction`)
  - Added `simulator/tests/alignagg/test_step3_ramulator.cpp`
  - Added `simulator/tests/alignagg/Makefile`
  - Added `simulator/tests/alignagg/smoke_step3.sh`

### Step 4: Fold-on-arrival and sparse top-k (Done)

- **Prepared:** 2026-12-12. Verified in the cloud session: Step 1/2/4 tests 411 + 392 + 919
  checks pass, 4 end-to-end checks pass, no warnings. Planted bugs caught: fold never
  refilling (72 checks fail), refill with the wrong client (72), sparse buckets ignoring
  the row split for T > 32 (13), arena in the wrong vault (4), off-by-one in
  `gen_block` (73). Smoke-script changes checked with the fake ZSim for V = 0, 1, 2.
- **Your run 4a, attempt 1 (2026-12-12): build FAILED**: `'AFFINITY_CORE_ID' undeclared`.
  Cause: Edit 2 replaced the `AFFINITY` enum line instead of adding the `VARIANT` line
  after it. Fix: restore `enum { AFFINITY_THREAD_ID = 0, AFFINITY_CORE_ID = 1 };`. Guide
  updated with a `grep` check.
- **Your run 4a, attempt 2 (2026-12-12): PASSED**: 411 / 392 / 919 checks, all 4
  end-to-end lines OK.
- **Your run 4b (ZSim, fold: `V=1 PARAM=2`): PASSED**: remote fraction aa_core 0.001363,
  cm 0.968632, aa_thread 0.968753 (slot map scrambled). Checksum 499500.027068 in all three.
- **Your run 4b (ZSim, sparse: `V=2 PARAM=1`): PASSED**: aa_core 0.045183, cm 0.969099,
  aa_thread 0.045308. Checksum 4995.000275.
  - In this run ZSim happened to place thread t on core t (identity slot map), so
    aa_thread was also local: the thread-id diagnostic is only informative when the map
    is scrambled. ZSim's placement varies between runs, which is why Step 2 is needed.
  - The 4.5% remote in sparse ALIGNAGG comes from fixed costs (bucket headers, stack,
    OpenMP runtime) that are large relative to the tiny 1% workload; expected to shrink
    at real model sizes (checked in Step 7).
- **Changes:**
  - Edited `workloads/fedavg/fedavg.c` (usage comment; `VARIANT` enum; extension code
    above `main`; new `main` with `VARIANT`/`PARAM` and a `footprint:` line)
  - Edited `workloads/fedavg/Makefile` (`test_step4`; fold and sparse end-to-end checks)
  - Edited `simulator/tests/alignagg/smoke_step3.sh` (`V` and `PARAM` settings)
  - Added `workloads/fedavg/test_step4.c`

## Decisions

| Date | Decision | Reason |
|---|---|---|
| 2026-12-10 | Keep DAMOV's default address mapping (`RoCoBaVa`) and build ALIGNAGG's unit regions from 256 B blocks with vault bits = p | needs no simulator change and leaves the baselines exactly as DAMOV defines them |
| 2026-12-10 | Use DAMOV's existing NoC hop model (`sim.networkOverhead`) as the remote-access penalty | ~~it already exists; no new penalty code~~ **Corrected in Step 6:** DAMOV computes the hops but never applies them; Step 6 applies them |
| 2026-12-10 | Compile with `-march=x86-64` (SSE2 only) | the Pin version ZSim uses may not decode AVX |
| 2026-12-12 | Under ZSim, choose ALIGNAGG work by the core a thread runs on (raw `getcpu` system call), not by OpenMP thread id | ZSim assigns cores in wake-up order; it intercepts `getcpu` and returns the simulated core |
| 2026-12-12 | Client-major baseline keeps the plain OpenMP split | it represents the natural layout without any placement awareness |
| 2026-12-12 | Home vault of PIM core c is `c % 32`; count local/remote per core in Ramulator's PIM path, for accepted requests only | matches the work split in `fedavg.c` for up to 64 cores; refused requests are retried and would be double-counted |
| 2026-12-12 | Existing files are described as edits (find this, add that), never sent as whole files; new files in full | your preference |
| 2026-12-12 | Fold-on-arrival: ring of S client slots in the same placement as Step 1 (K replaced by S); refill writes inside the ROI | models arrivals without a network model; reported as including one write per word |
| 2026-12-12 | Sparse ALIGNAGG: max(T, 32) buckets, bucket = the slot owning the index's block; each bucket in a per-vault arena | every pair and every `w` update local; no barriers; same ownership as dense |
| 2026-12-12 | Sparse client-major: split each client's list, barrier per client | natural baseline that stays race-free without atomics |
| 2026-12-12 | Test Ramulator through `RamulatorWrapper` in a standalone C++ program | checks the counters and the vault mapping without needing ZSim |
| 2026-12-12 | Own config generator (`alignagg_configs.sh`) instead of DAMOV's `generate_config_files.py` | DAMOV's needs Python, has fixed core counts, and cannot set layout, affinity or NDP options per run |
| 2026-12-12 | NDP configs set `networkOverhead = true`; instruction limits raised to 2·10¹¹ | remote vault accesses must pay the hop latency; the templates' 10⁹ cuts large runs short |
| 2026-12-12 | Step 5 tools in bash + sed + POSIX awk, no Python | Python cannot be used on the host or in the container |
| 2026-12-12 | Fix the prefetcher race in ZSim (accept a GETS fill that is invalidated at once; keep it out of the filter cache) rather than drop `host_pref` or change the workload | the host+prefetcher baseline is in the paper; the fix matches what hardware does and changes nothing for designs without a prefetcher |
| 2026-12-12 | Host memory DDR4-2400 (DAMOV's `DDR4-config.cfg`), NDP memory HMC; generator default `--host-mem ddr4` | your decision: follow the paper's Table I |
| 2026-12-12 | Expected ALIGNAGG remote fraction is `1 − min(T, 32)/32`, not 0, for T < 32 NDP cores | with fewer cores than vaults, cores must also process vaults that have no core |
| 2026-12-12 | Fix the prefetcher's stale `wbAcc.reqCycle` (use it only when the record is valid) | a bug, not a model choice: the value was uninitialised stack data; keeps DAMOV's prefetcher model otherwise unchanged |
| 2026-12-12 | Turn off DAMOV's locality monitor (`locality.h` max_instructions = 0) | it used 15–30 GB per 1-core run; its spatial/temporal locality stats are not used here and do not affect timing |
| 2026-12-12 | Run the sweep with a memory-budget runner (68 GB) instead of fixed job counts | your limit of 65–70 GB; run sizes range from 0.1 to 13 GB, so only a memory-aware scheduler can keep the total under a cap while using it fully |
| 2026-12-13 | Fix the ALIGNAGG kernel as a separate binary `fedavg_v2` (compile flag), keep v1 running | the sweep is ~80% done and its host/client-major runs are unaffected; v1 vs v2 can be compared directly; no mixing of binaries inside one sweep |

### Step 5: Register the workload with DAMOV-SIM (Done)

- **Prepared:** 2026-12-12. Four new files, no existing file changed:
  `simulator/scripts/alignagg_configs.sh`, `simulator/scripts/alignagg_run.sh`,
  `simulator/tests/alignagg/check_step5.sh`, `simulator/tests/alignagg/test_step5_configs.sh`.
- Verified in the cloud session: 28/28 unit checks pass (Python 3). Runner tested with a
  fake ZSim running the real `fedavg` over 24 configs (2 jobs): all done; rerun skipped
  all 24; checker PASSED; a forced crash makes the runner exit 1 and the checker report C1/C2.
  Found and fixed: `SIM` not exported to parallel workers (blank log path in the failure message).
  Python 2.7 not tested (not available in the cloud session).
- **Revision 1 (2026-12-12):** Python cannot be used in the container. Generator and checker now
  run on the host: run-list and manifest paths are relative to `simulator/`, and the new
  `--repo-path /DAMOV` option makes the commands use the container's path. 3 new checks (31 total).
  Host/container split tested with a second path to the repo: 8/8 done, check PASSED.
- **Revision 2 (2026-12-12):** Python cannot be used anywhere. Generator, checker and tests
  rewritten in bash + sed + awk: `alignagg_configs.sh`, `check_step5.sh`,
  `test_step5_configs.sh` (the `.py` files are removed; `alignagg_run.sh` unchanged apart from
  a comment). Everything runs in the container again. Verified: output byte-identical to the
  Python generator for 3 option sets (576, 544, 48 configs); 38/38 checks with `mawk`; 10 planted
  bugs all caught; end to end with fake ZSim (24 configs) PASSED, forced crash reported.
- **Your run 5a (unit tests):** _pending_
- **Your run 5b, attempt 1 (2026-12-12): 7 of 8 PASSED, `host_pref`/32 crashed.**
  | design | 4 cores | 32 cores |
  |---|---|---|
  | host | 0.0000 | 0.0000 |
  | host_pref | 0.0000 | crash |
  | ndp_cm | 0.9688 | 0.9687 |
  | ndp_aa | 0.8748 (expected 0.875) | 0.0072 |
  All checksums 499500.027068. The crash happens every time (2 of 2 runs). It is in ZSim, not in our
  configs: `Failed assertion coherence_ctrls.cpp:125 '*state == S || *state == E'` in the L1 on a
  GETS, then a segfault. Cause (from the source): `StreamPrefetcher::access` (`prefetcher.cpp:169`)
  sends its prefetches with the L1's `childLock`, and the L2 releases that lock while it handles
  them (`coherence_ctrls.h:324`). Another core can then invalidate the line the L1 has just
  filled, and the L1 finds it in state I. This needs a line that many cores share; with 32
  threads the likely one is the OpenMP barrier, which threads spin on.
- **Your run 5b, attempt 2 (2026-12-12):** `OMP_WAIT_POLICY=PASSIVE` still crashes at 32 cores;
  `host_pref` also crashes at 16 and 64 cores (same assertion). Not 4 cores: with d = 1M each
  thread's share of `w` ends on a cache-line boundary only at T = 4, so the crash needs threads
  that share a line (false sharing at chunk edges).
- **Fix prepared (Step 5 part 2):** 4 edits in ZSim (`coherence_ctrls.h` ×2, `coherence_ctrls.cpp`,
  `filter_cache.h`). Accept state I after a GETS fill, count it (`GETSInvRace`), and do not put a
  line that is already gone into the filter cache. No effect without a prefetcher. Syntax-checked here;
  ZSim cannot be built in the cloud session (SConstruct needs Python 2).
- **Your run 5b, attempt 3 (after the fix, 2026-12-12): PASSED.** 8 of 8 and 2 of 2 runs done,
  `STEP 5 RUN CHECK PASSED`.
  | design | 4 cores | 32 cores |
  |---|---|---|
  | host | 0.0000 | 0.0000 |
  | host_pref | 0.0000 | 0.0000 |
  | ndp_cm | 0.9688 | 0.9686 |
  | ndp_aa | 0.8748 | 0.0091 |
  All checksums 499500.027068. `GETSInvRace`: 0 for host, ndp_cm and ndp_aa (no prefetcher, as
  expected); host_pref 0 at 4 cores, 1 at 16, 10 at 32, 1 at 64. The race is rare, so the fix
  does not noticeably change timing.
- **Part 3 (2026-12-12): host memory DDR4-2400** (your decision: follow the paper). Generator
  default `--host-mem ddr4`; tests updated (38/38; reverting the default fails T2).
- **Your run, part 3 (2026-12-12): PASSED.** 38/38 checks; all 4 configs use `DDR4-config.cfg`;
  4 of 4 runs done (host 14 s / 25 s, host_pref 14 s / 26 s for 4 / 32 cores); check PASSED,
  remote `-`, checksum 499500.027068. (Rerun of smoke5 + pf with the prefetcher fix also again
  8/8 + 2/2 and PASSED.)

### Step 6: Remote-vault penalty, 64 NDP cores (Done)

- **Found:** DAMOV's `HMC_Memory::send` computes hops (6×6 mesh, 6 cycles/hop read, 5 write) into
  `req.hops`, but nothing reads it: `networkOverhead = true` had no effect, remote accesses cost
  the same as local ones. Also the mesh origin was the core id, so cores ≥ 32 were outside the
  mesh. (Step 5's NDP results are therefore "no penalty" results.)
- **Prepared:** 2026-12-12. 7 edits in `simulator/ramulator/HMC_Memory.h` (origin = home vault
  c % 32; responses held back `hops` cycles in a per-request queue; stats `network_delay_cycles`,
  `remote_penalty_ns_avg`); new `tests/alignagg/test_step6_ramulator.cpp`; Makefile target `test6`.
- Verified in the cloud session: all 6 runs pass; average remote penalty 18.2 / 18.0 / 19.0 ns
  (64 / 32 / 4 cores); host latencies identical with the flag on/off; Step 3 tests still pass.
  5 planted bugs caught (original DAMOV code, old origin, head-of-line delivery, off-by-one
  delay, missing stat).
- **Your run 6a, attempt 1 (2026-12-12):** edits all in place (position check OK), library rebuilt
  after the edits; `4 pim on` passes 6/6, but `64 pim on` hangs after Ramulator starts (here it
  takes 0.1 s). No gdb in the container. Test updated: the send-retry loop now stops after
  1,000,000 cycles with a `STUCK:` line, and phase progress is printed.
- **Your run 6a, attempt 2:** `STUCK: core 16 -> vault 16` at 64 and 32 cores, with the stuck request
  already answered. Cause: Edit 6's new code was added next to the old `receive` check instead
  of replacing it, so every NDP request was put in the vault queue twice and `send()` reported
  "refused" while a copy had been accepted. Fix: delete the second `receive` check (and a
  leftover Step 3 comment in the host branch). Guide: Edit 6 now has a `grep -c "receive(req)"` = 1 check.
- **Your run 6a, attempt 3 (2026-12-12): PASSED.** `STEP 6 RAMULATOR TESTS PASSED` (64 on/off, 32 on,
  4 on: 6/6 each; average remote penalty 18.225 / 17.978 / 19.025 ns; host fingerprints identical)
  and `STEP 3 RAMULATOR TESTS PASSED`. Cycle counts now match the cloud session exactly.
- **Your run 6b (2026-12-12): PASSED.** 6 of 6 runs, `STEP 5 RUN CHECK PASSED`, all checksums 499500.027068.
  | run (tiny, K = 8, dense) | remote | cycles, no penalty (Step 5) | cycles, with penalty | penalty ns |
  |---|---|---|---|---|
  | ndp_cm, 4 cores | 0.9688 | 6,067,715 | 9,928,643 (+64%) | 19.40 |
  | ndp_aa, 4 cores | 0.8747 | 6,787,888 | 9,948,883 (+47%) | 20.51 |
  | ndp_cm, 32 cores | 0.9689 | 918,404 | 1,488,866 (+62%) | 18.13 |
  | ndp_aa, 32 cores | 0.0079 | 888,032 | 898,070 (+1%) | 21.12 |
  | ndp_cm, 64 cores | 0.9689 | — | 789,309 | 18.12 |
  | ndp_aa, 64 cores | 0.0124 | — | 648,182 | 20.07 |
  - The penalty now costs time: client-major +62% at 32 cores, ALIGNAGG +1%.
  - ALIGNAGG vs client-major (same core count): 1.66× faster at 32 cores, 1.22× at 64, equal at 4
    (with T < 32 cores ALIGNAGG is mostly remote too, 1 − T/32).
  - 64 cores: ALIGNAGG stays local (0.0124), so the core-c-at-vault-c%32 mapping works.
  - Cycles = largest per-core `cycles` in `zsim.out`; the tiny model is small, so fixed costs
    weigh more than at real sizes.

### Step 7: Run the sweep (Waiting for you)

- **Server (container view, 2026-12-12):** 96 CPUs, 125 GB RAM (119 GB available), 1 GB swap.
- **Plan:** 7a calibration batch (MobileNetV2, K = 8, dense, all 4 designs × 1/4/16/64 cores,
  16 runs, 8 at a time) to measure real run times and memory; then pick the number of parallel
  jobs and the order of the full sweep (main-figure configs first), and decide whether the
  largest configs (ResNet-50, K = 128 dense, 13 GB) are run or capped with `--max-gb`.
- **Your run 7a (2026-12-12): PASSED.** 16/16 in 3 min 29 s (8 parallel), check PASSED, ALIGNAGG
  remote 0.97 / 0.87 / 0.50 / 0.006 at 1/4/16/64 cores; peak memory 6 GB; disk 8.3 MB. Run times
  29–139 s. 1-core cycles: host 59.2M, host_pref 52.4M, ndp_cm 143.7M, ndp_aa 146.7M (1 NDP core
  is about 2.5× slower than 1 host core). Disk free on /DAMOV: 39 GB; shmmax unlimited.
- **Plan 7b:** full sweep (576), split by footprint with new `scripts/alignagg_split.sh`: 32 runs
  > 4 GB (ResNet-18/50, K = 128, dense) 5 at a time, 544 others 10 at a time, both longest first,
  in the background. Estimate ~10 h wall, ~2–3 GB disk.
- **Your run 7b (2026-12-12): STOPPED.** Two failures within a minute: `host_pref/1`
  ResNet-18 and ResNet-50 K = 128 (exit 112), 0 runs done; memory at 104/125 GB used, 18 GB
  available with 15 runs in parallel, so the sweep was stopped.
  - Failures were not memory: `ooo_core_recorder.cpp:249` assertion `respCycle >= tr.respCycle`.
    Cause: in DAMOV's `StreamPrefetcher::access`, `wbAcc.clear()` only resets `startEvent`, so
    `wbAcc.reqCycle` is stale stack data when the demand hit in the L2; a huge stale value made the
    returned cycle huge, the L1 truncated it in a 32-bit latency, and the core's response came out
    earlier than the timing record's. Fix (guide 7c): use `wbAcc.reqCycle` only when
    `wbAcc.isValid()`; assertion now prints the values. Syntax-checked here.
  - Memory per big run to be measured (7c-2) before the sweep restarts with fewer parallel runs.
- **Your run 7c (2026-12-12): PASSED.** Failing config ran 5 min without assertion. `cal`
  host_pref cycles before → after: 1 core identical (52419344); 4/16/64 cores within 0.23%
  (14.73M → 14.71M, 9.61M → 9.59M, 9.73M → 9.72M). Earlier conclusions stand.
  - Memory: the 1-core ResNet-18 K = 128 run used 6 GB after 30 s (its footprint), then grew
    ~1.6 GB/min (11.7 GB at 4.5 min). Cause: DAMOV's locality monitor (`locality.*`) records
    every address in 1-core runs (up to 2·10⁸, vector + maps; 15–30 GB). 1-core runs are first in
    both lists, which explains 104 GB in run 7b. Fix (guide 7d): `max_instructions = 0` in
    `locality.h` (locality stats unused; no effect on timing).
  - Restart plan (replaced, see 7e): one runner for the whole manifest under a memory budget.
- **Prepared 7e (2026-12-12), your limit 65–70 GB:** new `scripts/alignagg_run_budget.sh` runs
  the whole manifest in `ranked.txt` order and starts a run only if (charges of running runs +
  its charge) ≤ budget (default 68 GB; charge = footprint + 1 GB), measured use since start +
  charge ≤ budget, and ≥ 10 GB stays available. Strict order (no starvation); over-budget run
  runs alone. `tests/alignagg/test_step7_budget.sh`: 8 checks with a fake ZSim, all pass;
  3 planted bugs caught.
- **Your run 7d + 7e-1 (2026-12-12): PASSED.** After the `locality.h` fix the 1-core ResNet-18
  K = 128 run stays flat at 6.0 GB (available 113.6 → 113.9 GB over 3 min; 119.6 GB after exit),
  i.e. its footprint and nothing more (before: +1.6 GB/min). Budget-runner tests 8/8 pass.
- **Your run 7e-2 (sweep under 68 GB): running.** Started 2026-12-12; after ~2.5 h: 5 done, 16 running, 555 waiting, no failures; ~53–56 GB used. 1-core host ResNet-18 K = 128 fold2 took 57 min. Multi-core runs are not faster to simulate than 1-core (calibration: host 63 s at 1 core, 34–83 s at 4–64), so the split script's 1-core ×3 weight underestimates them; revised total estimate ~12–20 h.
  - Load average 25 on 96 CPUs, 82 GB available: the 16-at-once limit was the bottleneck.
    Prepared 7f: the runner adopts simulations already running (charged, not restarted, waited
    for), so it can be restarted with a higher limit (40) without duplicating runs; test T9;
    handover checked here with a fake ZSim. Also corrected the guide: stop only the runner's main
    process (`pkill -o -f`), since plain `pkill -f` also kills the helpers that write `.done`.
- **Your run 7f (2026-12-12): PASSED.** New runner adopted all 16 running simulations (charged 56 GB) and started 4 more (20 running, charged 66 GB of 68); available 71 GB, load 28 on 96 CPUs; 5 done, no failures. Memory budget is now the limit while the big runs go; more run at once when the small configs come.
- **Partial metrics on `main` (2026-12-13, 133 of 576 runs), ResNet-50 K = 128:**
  - Dense: ALIGNAGG 64 cores 154.4M cycles vs client-major 294.9M (1.91×), host 871.2M (5.64×),
    host+prefetcher 1103.1M (7.1×); 40.3× over 1-core host. Remote 0.0008 vs 0.969. 16 cores:
    833M vs 1068M (1.28×), remote 0.500; 4 cores 3640M vs 5342M (1.47×).
  - Fold2: ALIGNAGG is **slower** than client-major at 4/16/64 cores (11.63G vs 9.69G, 2.84G vs
    2.05G, 716M vs 642M) despite remote ≈ 0. To be explained before reporting (diagnostics asked:
    instructions, per-core imbalance, Ramulator row hits/conflicts, latencies).
  - Host+prefetcher slower than host at 16/64 cores (dense 1435M vs 1054M, 1103M vs 871M).
  - Bug found: `words_moved` printed as 2147483647 (the container's mawk clamps `%d` at 2³¹−1);
    fixed to `%.0f` in `alignagg_metrics.sh`; new test T9 (29 checks). Energy was not affected
    (computed in floating point).

### Step 8: Metrics and energy (Waiting for you)

- **Prepared:** 2026-12-12. `scripts/alignagg_metrics.sh` (results.csv per manifest: cycles,
  time, speedup vs 1-core host, instrs, DRAM requests, words moved, remote fraction, penalty,
  hops, energy split core / array / movement) and `tests/alignagg/test_step8_metrics.sh`
  (26 checks; 6 planted bugs caught).
- **Energy parameters are placeholders** (see the guide); values and sources to be decided.
- **Your run 8a (2026-12-12): PASSED.** 26/26 checks; metrics on `cal` (MobileNetV2, K = 8,
  dense): 16 runs, 0 without results. Highlights (cycles; energy uses placeholder parameters):
  - 64 cores: ALIGNAGG 1.818M vs client-major 2.819M (1.55× faster), vs host 9.671M (5.3×),
    vs host+prefetcher 9.721M (5.3×). Speedup over 1-core host: 32.5× (ALIGNAGG), 21.0× (CM),
    6.1× (host). Host saturates from 16 cores (1-channel DDR4).
  - Words moved at 64 cores: ALIGNAGG 0.20M vs CM 34.0M and host 35.0M (−99.4%); remote
    fraction 0.0057 vs 0.969.
  - 16 cores: ALIGNAGG 8.34M vs CM 10.05M (1.21×), remote 0.50 (expected 1 − 16/32).
  - 1 NDP core is 2.4× slower than 1 host core (no L2/L3), so NDP gains need many cores.
  - Energy (placeholders): ALIGNAGG 5768 µJ vs CM 7445 µJ (−22%) vs host 22798 µJ at 64 cores;
    not reportable until the energy parameters are chosen.


### Step 9: Kernel v2 for ALIGNAGG (In progress)

- **Prepared:** 2026-12-13. Diagnosis of the fold result (16 cores, ResNet-50 K = 128): ALIGNAGG
  had 2.15× the row conflicts of client-major (400M vs 186M) and 1.8× the queueing (16.2 vs
  9.0 ns); instructions +7.7%; cores balanced. Causes in the v1 ALIGNAGG kernels: (1) with
  T < 32 a slot finished one vault before the next (only T vaults busy); (2) fold accumulator
  in a separate array, so each step alternated between two regions of the vault.
- `fedavg_v2` = same `fedavg.c` with `-DFEDAVG_V2`: interleaved vaults (dense/fold block by
  block, sparse every 32 pairs) and fold accumulator stored next to its ring slots. Bit-identical
  results. The sweep's `fedavg` binary is untouched; `make test9` builds `fedavg_v1check` instead.
- Tests: `test_step9.c` 1152 checks + 9 end-to-end (v2 = v1 checksums); v1 `make test` still
  passes; 4 planted bugs caught.
- **Your run 9a (make test9):** passed (1152 checks; V2 END-TO-END v2 = v1 checksums).
- **Your run 9b/9c (A/B, MobileNetV2 K = 32; v1 and client-major rerun as tag `v1ab` with the sweep binary):**

  | cores | variant | client-major | ALIGNAGG v1 | ALIGNAGG v2 | v2 vs client-major |
  |---|---|---|---|---|---|
  | 4 | dense | 167.2M | 127.9M | 125.5M | 1.33x faster |
  | 16 | dense | 37.4M | 29.4M | 28.8M | 1.30x faster |
  | 64 | dense | 10.19M | 5.88M | 5.75M | 1.77x faster |
  | 4 | fold2 | 326.1M | 387.9M | 341.1M | 4.6% slower (v1 19%) |
  | 16 | fold2 | 69.7M | 94.7M | 84.4M | 21% slower (v1 36%) |
  | 64 | fold2 | 20.6M | 23.9M | 23.8M | 15.5% slower (v1 16%) |

  v2 halves fold row conflicts at 4/16 cores (14.0M -> 5.2M, 13.4M -> 7.3M); no change at 64
  (one vault per core already). Fold diagnostic: reads/writes equal in all layouts (~14.0M /
  13.6M); at 16 cores ALIGNAGG is 50% remote (a core owns 2 vaults, sits at 1; inherent for
  T < 32, dense too); at 64 cores ALIGNAGG is local (0.0002 vs 0.97) but has +48% read and
  +41% write row conflicts. Hypothesis (not proven): the read-modify-write accumulator, the
  refill and cache write-backs all hit the core's own vault and close the open DRAM row.
- **Decision (2026-12-13, agreed):** adopt v2 for all ALIGNAGG (`ndp_aa`) runs; report fold as
  a measured limitation with the diagnostic above. Before rerunning: sparse A/B (9d, tags
  `v2sp` / `v1sp`, sparse1 + sparse10, 4/16/64 cores). Rerun `ndp_aa` with `fedavg_v2` after
  the main sweep.
- **Your run 9d (sparse A/B, MobileNetV2 K = 32, cycles):** v2 bucket interleaving 0-6% slower than
  v1 (e.g. 64 cores sparse10 10.95M vs 10.49M). ALIGNAGG sparse (v1) slower than client-major:
  4 cores 1.92x (sparse1) / 1.55x (sparse10), 16 cores 1.69x / 1.31x, 64 cores 1.54x / 1.05x,
  although its DRAM queueing is lower (e.g. 2.4 vs 6.9 ns).
- **9e:** bucket interleaving removed from v2 (sparse loop order as in v1); 1116 checks.
- **Your run 9e-1 (sparse diagnostic):** ALIGNAGG ran about 2x the instructions (4 cores: 22.0M vs
  11.2M sparse1, 217M vs 105M sparse10); cores balanced (max ~ min core cycles); local at 64 cores
  (0.0042 / 0.0006 remote). Cause: `bucket_pair()` computed every pair's address.
- **9f:** v2 sparse computes the address once per 256 B block (32 pairs) and walks a pointer.
  Bit-identical; 1116 checks; planted off-by-one caught (64 failures). Native instruction count
  (callgrind, 1 thread, d = 350487, K = 32, sparse10, kernel only): client-major 10.09M,
  ALIGNAGG v1 21.32M, ALIGNAGG v2 10.94M.
- **Your run 9f (A/B, tag `v2sp2`, MobileNetV2 K = 32, cycles):**

  | cores | variant | client-major | ALIGNAGG v1 | ALIGNAGG v2 | v2 vs client-major |
  |---|---|---|---|---|---|
  | 4 | sparse1 | 14.01M | 26.95M | 14.98M | 7% slower |
  | 4 | sparse10 | 99.6M | 154.2M | 111.4M | 12% slower |
  | 16 | sparse1 | 3.77M | 6.36M | 3.63M | 1.04x faster |
  | 16 | sparse10 | 28.3M | 37.0M | 27.3M | 1.04x faster |
  | 64 | sparse1 | 1.160M | 1.789M | 1.230M | 6% slower |
  | 64 | sparse10 | 9.95M | 10.49M | 7.78M | 1.28x faster |

  v2 is 26-44% faster than v1 everywhere. With fewer instructions the cores now wait on memory
  (queueing up, e.g. 64 cores sparse10 38.3 ns). Sparse 1% is close to parity; ALIGNAGG gains
  with density and core count. Decision: keep the v2 sparse kernel.
- **Next (9g):** rerun all 144 `ndp_aa` runs with `fedavg_v2` (tag `aav2`, budget runner).
- **Plan:** after the main sweep, rerun all `ndp_aa` runs (dense, fold, sparse) with `fedavg_v2`.

## Environment

- Server `moore`, repo at `/home/neardata_fedavg/DAMOV`, mounted at `/DAMOV` in Docker
  container `damov_neardata_fedavg`. Edit on the host (VS Code), build and run in the
  container.
- No Python anywhere (host or container): all tools are bash, sed, awk, C.
- After running anything in the container, run
  `sudo chown -R neardata_fedavg:"$(id -gn neardata_fedavg)" /home/neardata_fedavg/DAMOV`
  on the host if VS Code reports permission errors.

## Open issues

- Fold timings include the arrival writes (dense does not); a write-only calibration run may be needed when comparing times (Step 8).
- 64 NDP cores with 32 vaults: handled in Step 6 (core c at vault c % 32); verified (ALIGNAGG 0.0124 remote at 64 cores).
- Paper text: the remote penalty is hop-dependent (4.8 ns/hop read, 4.0 ns/hop write, ≈ 18 ns average), not a constant [t]; report the formula and `remote_penalty_ns_avg`.
- ResNet-50 with K = 128 needs about 13 GB; configurations will be scaled down (Step 7).
- DAMOV prints no energy directly; an energy model is needed (Step 8).
- Host DDR4 is DAMOV's 1-channel, 4 GB config; Table I gives no channel count (state it in the paper). Footprints above 4 GB wrap around in Ramulator (only the largest configs).
- ~~ZSim stream prefetcher race~~ fixed in Step 5 part 2 (verified at 4/16/32/64 cores).
- ~~ZSim stream prefetcher stale timing record~~ fixed in 7c (verified; `cal` host_pref cycles unchanged at 1 core, within 0.23% otherwise).
- Without the penalty ALIGNAGG at 4 cores was 12% slower than client-major (6.79M vs 6.07M cycles); with it they are equal. Look at this at real sizes in Step 7.
- Sparse ALIGNAGG showed 4.5% remote at the tiny size; recheck at real model sizes (Step 7).

### Step 10: Final results (Done except energy)

- `main` 576/576 and `aav2` 144/144 done; merged into `config_files/final/manifest.csv`;
  results in `docs/alignagg/results/final_results.csv`. All placeholders except energy filled in
  `docs/alignagg/PAPER_NUMBERS.md` (abstract 5.5x over 16-core host; ALIGNAGG 7.5x at 16 cores,
  37.9x at 64; client-major 20.6x, 96.9% remote; top-k 1% 17.3x; fold memory 43x).
- Energy: reduction 55-92% depending on parameters; waiting for verified values.
- **10b energy:** DAMOV energy model taken from the DAMOV paper (Table 1; NoC numbers from its
  Section 4). `alignagg_energy.sh` + 14-check test (2 planted bugs caught). Expected (rough
  estimate from DRAM requests): about 35-40% lower than the 16-core host for dense, because the
  model charges the host only 12 pJ/bit (HMC links) instead of DDR4 energy (conservative).
  _Waiting for your run._
- **Your run 10b:** test 14/14; energy for 576 runs (`results/final_energy.csv`). ResNet-18 K = 32
  dense: 35.3% below the 16-core host, 8.2% below client-major. Dense 32.6-35.8%. Outlier:
  MobileNetV2 sparse 1% uses 2.5-4.9x the host energy (host L3 captures the reuse). [Y%] = 35%.
  All paper placeholders filled (`PAPER_NUMBERS.md`).

### Review response (ESL letter)

- **Repeats (tags rep1_cm/rep1_aa/rep2_cm/rep2_aa, MobileNetV2 K = 32, 4/64 cores, dense/fold2/sparse1):**
  3 runs each (main + 2 repeats), `docs/alignagg/results/repeats.csv`. ALIGNAGG varies <= 1.4%,
  client-major <= 3.4%, except client-major fold at 4 cores: main sweep 267.1M vs 326.9M / 327.1M
  (and the pilot's 326.1M), so the main-sweep run is an 18% fast outlier. Table III now uses medians;
  "fold up to 28% slower at 4 cores" removed (was the outlier).
- **Host on HMC (tag hosthmc, 72 runs, host/host_pref, 4/16/64 cores, K = 32):** running.
- **Host on HMC done (72/72):** ALIGNAGG 64 cores is 2.4-2.6x faster than the best HMC host for
  dense (was 5.4-5.5x vs DDR4), 1.9x for fold, 2.9-3.3x for sparse10, 3.1x for ResNet sparse1;
  MobileNetV2 sparse1: the HMC host is 2.4x faster. Energy unchanged. See PAPER_NUMBERS.md.
- **ESL letter rewritten after the review:** headline vs the host on the same HMC (2.4-2.6x dense,
  K = 32); DDR4 host kept as a second baseline; 545x moved out of the abstract and defined; placement
  as contiguous 8 kB chunks (P * B); sparse: no atomics, bucketing cost, CM needs per-client barriers;
  related work (parameter server, reduce-scatter, SwitchML, ATP, LIFL); capacity limitation for
  K = 128 (6.0 / 13.2 GB > 4 GB cube); latency-only penalty favours client-major; core energy and
  OOO NDP cores stated. Pending: Table II HMC-host column for K = 8 / 128 (tag hosthmc2, 24 runs).
- **hosthmc2 done (24/24):** Table II HMC-host column filled; dense 1.9-2.9x vs the HMC host, energy 32-36%.
- **In-order NDP done (72/72):** template_pim_inorder.cfg got the networkOverhead line; ALIGNAGG dense 2.0-2.2x vs the OOO host on HMC; new Section IV-E in the letter (744 configurations).
- **Second review addressed (letter still 4 pages):** speed stays the headline, framed as throughput:
  the best host on HMC keeps up with 0.50-0.66 Tb/s of incoming dense updates (< two 400 Gb/s ports),
  ALIGNAGG with 0.94-1.63 Tb/s. Added: server-side bucketing cost (34-46 instr/pair vs 9-10 for
  aggregation, `workloads/fedavg/analysis/bucket_cost.c`) so clients bucket; skew analysis (most
  loaded unit <= 3.2% above average, `analysis/skew.c`); bandwidth use (host 84 GB/s = 26%, ALIGNAGG
  201 GB/s = 63% of 320 GB/s); gains grow with K (ALIGNAGG time/word -22% K=8->128, others within 6%);
  related work on TensorDIMM, RecNMP, PID-Comm, HBM-PIM; generality of Eq. 2, dropouts, partial
  updates; 744 breakdown; same SSE2 binary; Dense 64 v1 vs final within run-to-run variation; K=128
  rows marked as exceeding one cube; Fig. 3 energy bars replaced by text (Fig. 4 -> Fig. 3).
  Open: an AVX2 host-on-HMC check for the host-tuning concern.
- **Third review addressed (still 4 pages):** Flagger (ISCA 2024) cited and novelty narrowed to
  near-memory processing; Tb/s removed from abstract and conclusion, text now gives the rate without
  NIC writes and the bandwidth-bound estimate with them (about half: 0.47-0.82 Tb/s; not simulated).
  Fold throughput was not used: the fold kernel generates arriving data on the cores and does an
  accumulator read-modify-write per client (ResNet-18 K=32: about 0.36 Tb/s), so it understates a NIC
  path. Partial-model sentence dropped; dropouts get alpha_k = 0. Client bucketing: the server
  broadcasts P, B and cores per unit. Smaller fixes: 744 arithmetic, run count, energy wording,
  K trend (ALIGNAGG instructions per word fall 25% K=8->128, client-major 5%), SSE2 because ZSim's
  decoder emits no micro-ops for AVX, Fig. 3 labels/legend, references in citation order.
- **Arrival-write runs done (12/12):** measured, not estimated: ALIGNAGG absorbs 0.78-0.80 Tb/s
  (= two 400 Gb/s ports) at 202-206 GB/s; the best host on HMC falls to 0.25-0.32 Tb/s, so the lead
  grows to 2.4-3.2x (vs 2.4-2.6x without writes); vs client-major 1.18-1.34x. Letter: throughput back
  in abstract (K = 32 qualifier) and conclusion, 756 configurations, limitation: writes issued by cores.
- **Memory clock finding (reviewer: DDR4 host at 36 GB/s > 19.2 GB/s peak):** DAMOV's ZSim-Ramulator
  wrapper ticks Ramulator once per 2.4 GHz core cycle (clock divider commented out in
  `src/ramulator_mem_ctrl.cpp`), so DDR4-2400 (tCK 0.833 ns) and HMC (tCK 0.8 ns) run 2.0x / 1.92x
  above rated in all designs, and the 6/5-memory-cycle hop penalty is 2.5/2.1 ns, not 4.8/4.0 ns.
  Added `sys.mem.ratedMemClock` (default off). Test (host DDR4, 16 cores, tiny, K = 8):
  off 2.67 M cycles, 35.1 GB/s; on 5.35 M cycles, 17.5 GB/s (91% of 19.2). In the container,
  configs get the switch with
  `sed -i 's/^\([[:space:]]*\)ramulatorConfig = \(.*\)$/&\n\1ratedMemClock = true;/' <cfg>`.
  Running 30 rated-clock configs (dense, K = 32, 64 cores): tags r_hmc_host, r_ndp, r_ddr4,
  r_arr_host, r_arr_ndp.
- **Rated-clock runs done (30/30) and letter updated (still 4 pages):** at the rated clock ALIGNAGG is
  2.55-2.83x vs the best host on HMC, 6.1-6.4x vs DDR4 (host at 94% of 19.2 GB/s), 1.80-1.93x vs
  client-major; energy unchanged; with arrival writes 0.41-0.42 Tb/s (one 400 Gb/s port), 2.8-3.4x
  the host. Letter: methodology states DAMOV's clocking and the rated-clock repeat; hop penalty as
  6/5 memory cycles (4.8/4.0 ns at rated clock); bandwidth shares 14% (host) / 33% (ALIGNAGG) of the
  cube's internal bandwidth at DAMOV's clock; two-ports claim replaced by one port at rated clock;
  786 configurations (footnote). Review text fixes: Eq. 1 indexed 0..K-1, Table III headers,
  545x removed, abstract notes fold trails client-major, network-binding sentence, secure
  aggregation sentence, HBM-PIM named as target, thermal pointer to in-order results.
  Cut to fit: fold host-cache explanation, "layer above 8 kB spreads over all units" clause,
  shorter figure heights, shorter in-order top-k wording.
- **Fifth review (ChatGPT) addressed, still 4 pages:** novelty reframed (layout gives the dense
  gains, rules keep it from losing elsewhere); network motivation tied to dense updates of many
  concurrent tasks (not async); abstract: "matches the rate of a 400 Gb/s port", client-major
  faster for fold and small sparse updates (in-order dropped from abstract); K needed at round
  start; sparse path for deployments without secure aggregation; DDR4 host called a low-end
  reference; HMC chosen because DAMOV-SIM models it; no contention favors client-major; core and
  static energy argument (64 NDP cores use 15-20% fewer core-seconds than the 16-core host: 508 vs
  621 core-ms for ResNet-18); host MLP in limitations. Cuts: O(Kd)->O(Sd) sentence, NIC-reads-model
  clause, remote % at 4/16 cores, private-memory clause in II-A, Table III row "Top-k 10%, 16"
  (1.03x, not discussed), shorter conclusion (sparse/streaming summary removed), DAMOV reference
  as "et al." (8 authors, IEEE style), shorter Table III caption, Fig. 3 height 3.0 cm.
  Table III row "Top-k 10%, 16" (1.03x) restored at the user's request; still 4 pages.
- ESL letter, sixth review: II-A "Eq. 2 depends only on P and B" -> "The unit of each block depends
  only on P and B" (Eq. 2 contains K); IV-A remote % restored (87.5% at 4 cores, 50% at 16);
  host-wins case in abstract and conclusion (host faster for sparse updates that fit in its
  caches); CM defined in Table III caption; IV-D 64-core dense gap stated as run-to-run variation;
  venue sentence in introduction (aggregation as memory-system design for the embedded cores of
  such memories). Cuts to stay at 4 pages: "instructions per word fall by 25%" (IV-A), "energy
  differs by under 1% between 16 and 64 cores" (IV-B), "14.0 M to 5.2 M" row conflicts (IV-D),
  "2.8-3.4x the host's rate" in the conclusion (still in abstract and IV-A).
- Restored in IV-B: host energy differs by under 1% between 16 and 64 cores (justifies the 16-core
  energy baseline). To stay at 4 pages, IV-A now says "at 16 cores it only matches the HMC host".
- Ratios below 2x now in percent: IV-A rated clock (80-93% faster than CM; 20-35% above CM's rate),
  IV-C fold at 16 cores (17% slower than CM), IV-D sparse (35% -> 11% slower at 4 cores, 5% slower
  -> 28% faster at 64), IV-E in-order (65-71% faster than CM; fold 7-9% faster than host), Table III
  last column "vs. CM" in percent (+30, +74, -4, -17, -6, -11, +3, +28). Ranges reaching 2x or more
  (e.g. 1.2-2.1x, 1.9-2.9x) and Table II stay in x.
- Reverted the percent change (user chose option 1): every speed comparison between designs now in x,
  percent only for energy, bandwidth, remote-access shares and a design's change against itself.
  Converted: 26-34% -> 1.26-1.34x, 23-38% -> 1.23-1.38x, 15-27% -> 1.15-1.27x, CM 5-15% faster ->
  1.05-1.15x, CM 6-15% faster (fold) -> 1.06-1.15x, "within 4%" -> 0.96x, IV-D sparse now
  0.65x -> 0.89x (4 cores) and 0.95x -> 1.28x (64 cores), same direction as Table III. Table III
  column renamed "vs. CM", caption: "Speedup of ALIGNAGG over CM, >1x Means Faster".
- Baselines made explicit: methodology defines "the host" in comparisons as its fastest configuration
  (4/16/64 cores, with or without prefetcher) for speed and the 16-core host for energy; Table II
  caption now says speedup over the fastest host and CM, energy vs the 16-core host and CM.
- Abstract: "less energy than that host" (the 64-core host on HMC named just before). Checked: the
  fastest HMC host is the 64-core one in all 9 dense cases, and ALIGNAGG's energy reduction vs the
  64-core host is 32.9-35.9%, within the stated 32-36%. Final checks: 4 pages, no overfull boxes,
  no undefined references, all 23 references cited.
- Abstract energy sentence now "than the host on that memory" (matches Table II, 16-core HMC host;
  vs the 64-core host the range would be 33-36%).
- Retargeted to IEEE Computer Architecture Letters (CAL): `paper/cal/main.tex` / `main.pdf` (4 pages).
  Changes from `paper/esl/`: CAL template packages (algorithmic, algorithm, verbatim, bm), running
  header "IEEE Computer Architecture Letters", ESL venue-fit sentence removed from the introduction.
  Content and numbers otherwise identical. The ESL version is kept unchanged in `paper/esl/`.
  Plan: CAL letter first, extended version (with in-DRAM aggregation ideas) to HPDC, citing the letter.

### CAL review (reviewer-style critique, 21 Dec)

- **Issue 1 confirmed in our code:** client-major buffers are 8 kB-aligned and padded, so they are
  already vault-aligned; client-major's 96.9% remote comes from its contiguous work split. ALIGNAGG
  vs client-major mixes work assignment and Eq. 2's intra-vault order. Step 14 adds `ndp_cmv`
  (layout 2: client-major buffers, ALIGNAGG traversal) to separate them. Outcome decides framing:
  if ALIGNAGG beats `ndp_cmv`, the contribution is Eq. 2's intra-vault order (show row-buffer stats);
  if they tie, the contribution is vault-aware work assignment plus the rules.
- **Bandwidth bound (issue 2), ResNet-18, K = 32, about 1.55 GB per round:** the host's link ceiling
  is 4 x 16 lanes x 30 Gb/s = 240 GB/s per direction (about 6.4 ms); ALIGNAGG reaches about 113 GB/s
  at the rated clock (35% of 320 GB/s). Both are latency/MLP-bound, not bandwidth-bound; the letter
  must say so. Planned: host MSHR sweep (Step 15).
- Other review items (motivation, rated-clock headline, fold framing, receive path, K = 128 rows,
  fewer numbers, Fig. 3, S definition, novelty wording, footnote, artifact link): text, after Step 14.
- **Step 14a-14e done in the container (22 Dec):** fedavg.c layout 2, Makefile targets, test_cmv.c,
  alignagg_configs.sh `ndp_cmv` (the user's copy also lacked the in-order header comment and design
  list from d927958; both added). `test_cmv`: 27 checks, 0 failed; all 12 checksums (1/4/16/64
  threads x layouts 0/1/2) equal 499500.027068; layout 2 with fold rejected. Next: 14f, 30 runs.
- **Step 14f/14g (22 Dec):** configs checked (28 / 4 manifest lines; rated clock on in 3 r_cmv and 0
  cmv configs; hop penalty on in 30; 30 commands use fedavg_cmv, layout 2, core-id affinity).
  Running: `cmv.log` (27, 33 GB) and `r_cmv.log` (3, 33 GB), no failures at start.
- **Step 14h results (22 Dec):** 30/30 runs (`results/cmv_raw.txt`, row stats in
  `results/cmv_rowstats.txt`; table in PAPER_NUMBERS.md). CMV remote fraction equals ALIGNAGG's
  (87.5% / 50% / 0.1-0.7%). Geomean CM/CMV 1.27 / 1.28 / 1.60 (4/16/64 cores); CMV/AA 1.017 / 1.024 /
  1.057 (64-core range 0.93-1.25); rated clock CMV/AA 1.06-1.09. About 90% of ALIGNAGG's gain over
  client-major (log scale) comes from vault-aware work assignment on aligned buffers; Eq. 2's order
  adds a few percent, mostly at 64 cores. Row-buffer hit rates of CMV and AA are equal (about 74-75%;
  CM 24-50%), so Eq. 2's 64-core gain is not row locality. **Reviewer issue 1 holds.** Framing for
  CAL: contribution = vault-aware aggregation (aligned per-client buffers + traversal by vault) and
  its rules (traversal for T < P, fold accumulator placement, per-vault sparse buckets); Eq. 2 is an
  optional layout with a modest extra gain at 64 cores. Next: Step 15 (host MSHR sweep).
- **Direction A chosen (22 Dec):** CAL letter becomes in-DRAM (processing-using-DRAM) secure
  aggregation; HMC near-data results become the baselines. Literature check in
  `LITERATURE_INDRAM.md`: no prior FL server aggregation in PIM/PUD found; novelty = FL mapping
  (mod 2^R masked sums, subarray-aligned arrival layout, streaming accumulation, dropout subtract).
- **CAL letter, minimal honest fix (22 Dec):** the `ndp_cmv` results stay out of the letter, but the
  sentences they contradict were reworded (no numbers changed): abstract (97% remote is due to
  contiguous ranges, not the per-client layout; ALIGNAGG = placement + each core aggregates only its
  unit's blocks; baseline "client-major NDP with contiguous ranges"), Section I (natural layout +
  contiguous split; "This layout alone yields the dense gains" replaced by placement + per-unit
  traversal), contribution (i), Section III baseline (iii) defined, Table III v1 "Without the
  Rules", conclusion. 4 pages, no overfull lines. Other review items not done (user's choice).
- **CAL letter, cuts + honest minimum (22 Dec, after the sixth review):** abstract cut to three
  numbers (1.9-2.9x vs host on HMC, 1.2-2.1x vs contiguous client-major, 32-36% energy) + "most of
  the gain is per-unit assignment, which also works with aligned per-client buffers" + "sparse and
  streaming mixed"; 400 Gb/s removed from abstract/intro/conclusion (one sentence in IV-A).
  Motivation now energy and host memory bandwidth freed. New baseline (iv) CM-aligned (= ndp_cmv) and a
  "Traversal versus placement" paragraph in IV-A (1.32-1.99x over CM; Eq. 2 adds 0.93-1.25x, geomean
  1.06x, rated 1.06-1.09x; row-hit 74-75% both, CM 44%). Configurations 816 (setup only; dropped
  from contributions). DDR5 bound in Limitations (12 ch DDR5-4800, 461 GB/s, 1.5 GB in 3.3 ms vs
  13.7 ms ALIGNAGG rated). In-order subsection folded into Limitations. Sparse/fold subsection
  shortened. Text fixes: server-side novelty wording, 240 GB/s per direction, S defined in II-C,
  contribution (i) grammar, T multiple of P, Fig. 1 numbered from 0, physical contiguity/huge pages,
  scatter-gather DMA (12.5k entries ResNet-50), XOR-hashed mappings, sparse privacy wording, skew
  distributions named, Table III v1 dense 64 = 5.74-5.88, Fig. 2 bigger markers, Fig. 3 value labels
  removed, Table II caption says ranges hold without the dagger rows. Venue names abbreviated in the
  references to keep 4 pages. Not done: issue 3 (what limits ALIGNAGG), McPAT core power, ndp_cmv fold.
  The ESL version (paper/esl) is not updated.
- **CAL letter, option 1 (22 Dec, after the seventh review):** retitled "AlignAgg: Unit-Local
  Near-Data Aggregation for Federated Averaging". Main design = client buffers aligned to the unit
  stride + per-unit traversal (AlignAgg-C); Eq. 2 is an optional index-interleaved placement
  (results use it unless marked -C; fold accumulator builds on it; sparse claim removed). Abstract
  and conclusion lead with energy and the alignment insight. Table II gains a C column (speedup of
  interleaved over -C: 0.93/1.08/1.25, 1.02/1.00/0.99, 1.01/1.15/1.13); Fig. 2 gains an AlignAgg-C
  line (1.71/7.42/38.05x at 4/16/64 cores); -C vs best HMC host 2.0-2.5x at 64 cores. "keep from
  losing" -> "reduce its losses"; in-order back in IV-A; throughput sentence cut; top-k 17.3/17.5x
  and fold 28.2x (CM 31.1x) restored; freed bandwidth: 50 GB/s = about 11% of a 12-ch DDR5 socket.
  35.3% kept (unrounded 35.25%). 4 pages, no overfull lines. HPDC plan in `HPDC_PLAN.md`.
- **Step 15 started (22 Dec):** 15a energy of AlignAgg-C (energy script on cmv / r_cmv manifests),
  15b what limits NDP (Ramulator latency / queue / bandwidth + core instrs, uops, load stalls; 7 runs),
  15c DDR5 energy estimate done without runs: host 206.3 mJ at 12 pJ/bit, 371.6 mJ at 25 pJ/bit
  (Salami et al. DATE 2021) vs ALIGNAGG 133.6 mJ: 35-64% less. Waiting for 15a/15b output.
- **CAL letter, names swapped (22 Dec, eighth review):** AlignAgg = aligned per-client buffers +
  per-unit traversal (was AlignAgg-C, the ndp_cmv runs); AlignAgg-I = Eq. 2 interleaved placement
  (was AlignAgg, the ndp_aa runs; used for fold, in-order, energy until 15a). Headline speed now
  AlignAgg: 2.0-2.4x vs HMC host, 4.5-5.5x vs DDR4 host, 1.3-1.8x vs CM (without dagger rows; exact
  CM/C 1.320-1.843, host/C 1.99-2.40); rated 2.40-2.59x / 5.7-6.0x / 1.68-1.81x; Table II speed columns
  recomputed for AlignAgg, column I = speedup of -I over AlignAgg, energy columns labelled -I.
  AlignAgg advantages stated: one DMA transfer per client, no K needed. Sparse noted as independent
  of the dense placement (bucket_of in fedavg.c). MobileNetV2 trend (0.93/1.08/1.25) given as a
  possible cause, ResNet-18 flat. DDR energy: 25 pJ/bit (Salami et al., DATE 2021) -> host 371.6 mJ,
  -I 64% less. 133.56 / 206.29 mJ written unrounded. 11% per 400 Gb/s port, grows with ports/tasks.
  DDR5 bound now vs AlignAgg 14.6 ms (rated, ResNet-18 K=32). **Red [15a] placeholders** in the
  abstract and conclusion for AlignAgg's energy: fill after Step 15a. 4 pages, no overfull lines.
- **CAL letter, simplicity framing (22 Dec):** abstract adds "with no copies, one DMA transfer per
  client and no need to know the number of clients in advance"; contributions rewritten: (i)
  deliberately simple unit-local aggregation, "the non-obvious parts are" (ii) round-robin rule for
  T < P + fold accumulator placement and (iii) client-built sparse buckets, (iv) evaluation that
  separates traversal from placement and reports where AlignAgg loses; conclusion adds "no
  reorganization, no copies, one DMA transfer per client and no need to know K". Intro's duplicate
  passage shortened to one sentence. 4 pages, no overfull lines. [15a] placeholders still open.
- **Step 15a done (22 Dec):** energy of AlignAgg (ndp_cmv) for 27 + 3 runs (`results/cmv_energy.csv`).
  64 cores: 32.5-35.8% less than the 16-core HMC host, 6.3-8.5% less than CM; within 0.5% of
  AlignAgg-I. Letter: [15a] placeholders replaced by "32-36%", Table II energy columns now
  AlignAgg's, IV-B energy sentences now AlignAgg (133.71 mJ, 64% less at 25 pJ/bit). 4 pages.
  Next: Step 15b (what limits NDP).
- **Step 15b done (22 Dec):** `results/limits_15b.txt`. AlignAgg's vault controllers hold about 50
  requests (0.8 per core, 1.6 per vault of 8 banks), 2.8 cycles queueing (client-major 12.7, host
  103 requests / 100 cycles, read latency 217 cycles). NDP is bound by the cores' memory-level
  parallelism, not the cube. Ramulator's read_bandwidth stat is unusable (counts 256 B per request,
  uses the rated tCK). Core stats did not print (awk keys); not needed. Letter: one sentence in IV-A;
  trims (host 14% duplicate in Limitations, a Table III sentence, Fig. 2 height). 4 pages. Step 15 done.
- **CAL letter proofread (22 Dec):** 16-core sentence now AlignAgg's 7.4x (was AlignAgg-I's 7.5x):
  4% slower than the HMC host (7.8x); "Its vault controllers" -> "AlignAgg's"; Limitations: AlignAgg
  "beats the host only with at least one core per unit". 4 pages. Remaining before submission:
  CAL review mode / page rules, "Manuscript received XX" line, artifact link decision.
- **CAL letter, final review fixes (22 Dec):** host queue numbers (103 requests, 100 cycles) removed
  from the MLP sentence: they imply host contention inside the cube that we have not analysed
  (host row stats not collected). Table II MobileNetV2 K=128 HMC host 2.4 checked (2.3523 -> 2.4).
  [22] wording: "the 25 pJ/bit that [22] gives for DDRx DRAM" (Salami et al. background: about 7 pJ/bit
  HBM vs 25 DDRx); static power caveat (AlignAgg runs 4.4x longer than the DDR5 bound). Run-to-run
  variation labelled AlignAgg-I; IV-B uses AlignAgg only (0.2% of requests remote, 133.7 / 206.3 mJ);
  in-order sentence says it was run for AlignAgg-I; "(iv) the same client buffers, aligned";
  "The non-obvious parts are" -> "Beyond this". 4 pages, no overfull lines. Ready to submit
  after the venue checks (review mode, page rules, "Manuscript received" line, artifact link).
- **CAL review round 2 (21 Dec 2026), text fixes:** in-order sentence names AlignAgg-I ("we ran ...
  only with AlignAgg-I"); Table III column "Rules" (caption: AlignAgg-I for dense and fold), dense
  64-core row dropped (at T >= P the v1 and rules traversals are the same code path, so 5.74-5.88 vs
  5.91 was noise), v1 note "matters only with fewer cores than units"; footnote lists the 30 AlignAgg
  runs (dense, 4-64 cores, 27; rated, 3). Novelty: abstract leads with "when NDP units share one
  interleaved address space, partitioning this work costs nothing"; contribution (i) drops
  "deliberately simple"; related work adds PIM-Opt (averages across UPMEM DPUs within one training
  job, through the host) and the private-memory contrast (UPMEM host must split every update, one
  more copy per round). Static power bound replaces "runs 4.4x longer": with no static power charged
  to the hosts, the saving holds up to 100 mW per NDP core vs the 16-core HMC host (range 102-152 mW
  over the 9 configs) and 250 mW vs the DDR estimate at DDR5 speed ((371.6-134.2) mJ / (64 x 14.6 ms)).
  Cuts to stay at 4 pages: "Our hosts run SSE2 code" (in Section III already), the AlignAgg-I clause
  at the end of related work. 4 pages, no overfull lines.
- **Step 16 (dropped, code reverted):** AlignAgg-I's gain explained as bank parallelism (see guide Step 16):
  MobileNetV2 and ResNet-50 client strides are multiples of 8 slots, so all K copies of a block share
  one bank; ResNet-18 uses two. Layout 3 / `ndp_cmo` (odd stride) tests it. Code, `make testodd` and
  `make testcmv` pass here. Open: co-running experiment for the freed-bandwidth claim (not started).
- **CAL round 2, item 2 (21 Dec 2026):** "we have not isolated its source" removed. The paragraph now
  says AlignAgg-I is what makes fold-on-arrival possible (accumulator next to the ring slots), gives
  its dense effect (0.93-1.25x, mean 1.06x) as model- and K-dependent, and says why the letter reports
  AlignAgg (AlignAgg-I needs a scatter-gather list and K in advance). Contribution (i) and the
  conclusion: "an index-interleaved placement serves fold-on-arrival". Step 16 runs not done; code
  reverted (fedavg.c, Makefile, .gitignore, alignagg_configs.sh back to Step 15). Co-run experiment
  deferred. 4 pages.
- **CAL review round 3 (21 Dec 2026):**
  1. Static power: one runtime (rated clock, K = 32) for both limits: 73 / 78 / 75 mW per NDP core vs
     the 16-core host (MobileNetV2 / ResNet-18 / ResNet-50), letter gives the worst, 73 mW; DDR
     estimate (371.6 - 134.2) / (64 x 14.58 ms) = 254 mW. (Earlier 100 mW mixed DAMOV-clock runtime.)
     Not run: K = 8 at the rated clock (DAMOV-clock K = 8 is the smallest margin, 102 mW; scaled by
     the K = 32 rated/DAMOV time ratio 1.75 it would be about 58 mW).
  2. Fold: both NDP layouts keep S ring slots (fold_slots), so the (K+1)/(S+1) saving is shared;
     AlignAgg-I fold uses 6.4-7.3% less energy than client-major fold (final_energy.csv, 64 cores,
     9 cases) while CM is 1.06-1.15x faster; network modelled without contention. Sentence added that
     NDP cores, not a NIC, write the arriving updates. Conclusion updated.
  3. "its speedup over AlignAgg is 0.93-1.25x".
  4. Contributions: (i) unit-local aggregation; (ii) rules (round-robin, AlignAgg-I accumulator
     placement, sparse buckets); (iii) evaluation. "Beyond this" removed.
  5. Fig. 2: AlignAgg has no 1-core point (the 1-core point is AlignAgg-I); caption says AlignAgg was
     run with 4-64 cores.
  Open items: "PB-aligned in physical memory, which huge pages provide without contiguity across
  pages"; secure aggregation (masked fixed-point integers summed mod 2^32 by the dense path); "3.5-5x
  (34-46 instructions per pair vs 9-10)" from bucket_cost.c; energy breakdown (host: same 127.2 mJ
  DRAM + 25.4 mJ links + 53.7 mJ caches); [22] first author Larimi (arXiv 2101.00969); "block rows"
  defined. Freed bandwidth still unmeasured (co-run deferred).
  Cuts for 4 pages: skew list, 87.5%/50% remote, rated range of AlignAgg-I, 3.9 hops, 16-vs-64-core
  host energy clause, "37.9x" for AlignAgg-I, Table III and Fig. 3 captions, Fig. 2/3 heights.
- **CAL proofread of compiled PDF v8 (21 Dec 2026):** Figs. 2 and 3 had become too flat to read after
  the round-3 cuts: heights back up to 3.0 cm and 2.7 cm. Abstract: "and an optional
  index-interleaved placement" dropped (AlignAgg-I is now one of the fold rules, already covered by
  "rules for ... streaming (fold-on-arrival)"). Limitations: "its saving" -> "AlignAgg's saving"
  (the antecedent was the rated clock). Still 4 pages, no overfull lines.
- **CAL review round 4 (21 Dec 2026):** references renumbered by first citation (Larimi et al. moved
  from [22] to [24], after ZSim and Ramulator, first cited in Section III). Fig. 2: 4.2 cm high,
  distinct line and marker styles per design. Fig. 3: now the speedup over the fastest host per
  update type (bars: client-major and AlignAgg, values printed, dashed line at 1): dense 1.29 / 2.38,
  top-k 1% 2.45 / 3.09, top-k 10% 2.38 / 3.18, fold 2.09 / 1.89 (from 20.6, 38.1 / 16.0; 13.7, 17.3 /
  5.6; 13.1, 17.5 / 5.5; 31.1, 28.2 / 14.9). Prose numbers moved out of IV-A to IV-C (they are in
  Tables II and III and Fig. 3): absolute speedups 20.6x / 38.1x, Table II ranges in IV-A, the rated
  clock ranges except 2.40-2.59x, the 397 M / 386 M / 398 M words, top-k 17.3x / 17.5x, fold 28.2x
  / 31.1x. 4 pages, no overfull lines.
  In-order open: in-order runs exist only for AlignAgg-I; the suggested ±7% carry-over does not hold
  (AlignAgg-I / AlignAgg at K = 32, 64 OoO cores: 1.08 / 1.00 / 1.15). Options: 3 in-order AlignAgg
  runs (dense, K = 32, 64 cores) or a bound sentence.
- **Limitations rewritten by the user (21 Dec 2026):** the user's paragraph replaces the DDR5 /
  bandwidth / static-power sentences verbatim ("Against a well-provisioned host, the case for
  AlignAgg is energy and the memory bandwidth it frees, not speed. ..."). Kept around it: "AlignAgg
  beats the host only with at least one core per unit" and the K = 128 cube sentence (Table II's
  dagger points to it). In-order AlignAgg runs: not doing (user's decision). 4 pages.
- **CAL polish (21 Dec 2026):** IV-C fold sentence split after "row conflicts" ("In exchange,
  AlignAgg-I uses 6.4-7.3% less energy"); Fig. 3 fold group labelled "Fold (AlignAgg-I)" on the x
  axis (caption note removed); abstract adds "and an index-interleaved variant for streaming". 4 pages.
- **CAL round 5 (21 Dec 2026): novelty and variant naming.** Literature re-check (LITERATURE_INDRAM.md):
  claim stands; GradsSharding (arXiv 2604.22072) cited as the software precedent for sharding FL
  aggregation by parameter range. New sentence in related work: prior near-memory reductions work on
  data laid out once (embedding tables); an FL server's operands are rewritten every round, so the
  partitioning must cost nothing on arrival, without copies or knowledge of K. Variants: sparse is
  "AlignAgg (buckets)" in Section III, IV-C and Fig. 3 tick labels; Fig. 3 fold tick "Fold
  (AlignAgg-I)"; Table III text says its dense rows use AlignAgg-I, which shares AlignAgg's traversal;
  Fig. 1b now cited for AlignAgg's placement (not for Eq. 2's adjacency); Fig. 1 caption defines u_k^p
  as the blocks with b mod P = p (strided). Cuts: refs pimprimer and pimml (each cited next to a
  stronger reference), SSE2 sentence, variance sentence merged, contribution (ii) shorter, Fig. 2
  3.8 cm, Fig. 3 3.0 cm. 23 references in first-citation order. 4 pages.
- **CAL proofread of compiled PDF v11 (21 Dec 2026):** related work "switches [11],[12]; LIFL ..."
  (was two "and"s in one sentence); abstract "an index-interleaved variant for fold-on-arrival"
  (was "streaming" twice); Section III "(v) AlignAgg-I, whose sparse runs use the per-unit buckets,
  AlignAgg (buckets)" (ties the bucket runs to the footnote's (v) count); Fig. 3 bars 8 pt and value
  labels with less padding (2.09 / 1.89 no longer touch). 4 pages.

## HPDC 2027: in-DRAM secure aggregation (started 22 Dec 2026)
Plan and schedule: HPDC_PLAN.md. Deadlines: abstract Jan 11, paper Jan 18, 2027.
- **Step 18 (design spec):** draft in `hpdc/DESIGN.md`. Rough check: ResNet-18 needs 179 lane groups of
  65,536; 258 AAPs per 32-bit add at about 50 ns each gives 12.9 us per add, 0.41 ms for K = 32 if
  all groups run in parallel (768 banks in a 12-channel x 2-rank DDR5 socket), before power limits;
  vs the 3.3 ms host streaming bound. Activation rate needed is about one ACT per 3.3 ns per rank,
  above a tFAW limit of roughly one per 4-5 ns, so the power limit matters (to model). Waiting for
  your answers to the open decisions (DESIGN.md section 8).
- **Ambit read (22 Dec 2026):** confirms row width (65,536 bits), 1,024-row subarrays with 1,006 data
  rows, AAP 49 ns (DDR3-1600, split decoder), energy per op (Table 3). Finds: subarray-aligned
  placement and vertical layout are already in Ambit, so the novelty is the per-round arrival path
  (NIC writes, unknown K, dropouts, exact mod 2^32); ECC and DDIO coherence are new problems for the
  design. Details: hpdc/DESIGN.md section 9.
- **Novelty draft (22 Dec 2026):** `hpdc/NOVELTY.md`. C1 arrival-aligned bit-plane address mapping
  (CAL alignment at subarray x bit granularity); C2 client bit-plane encoding or per-unit transposers;
  C3 FL equation: integer FedAvg pre-scaled by clients, minimal modulus R = b + log2 K (R = 13: 2.4x
  fewer row operations), dropouts as one subtraction; C4 linear checksum (ABFT) instead of ECC.
  Estimates: DDR PuD 0.40 ms (R = 32), 0.17 ms (R = 13); HMC PuD 9.3 / 3.8 ms vs 14.6 ms for the NDP
  cores; before power limits.
- **Novelty assessment (22 Dec 2026):** C1-C4 alone judged moderate (every part has a known parent;
  addition is not the bottleneck: 3.3 ms vs 30 ms network). Added C5: SecAgg mask regeneration in
  DRAM (bit-plane layout makes rotations free; ARX PRGs; K = 32 self masks 1.5-3.6 ms in DRAM vs
  about 58 ms on 16 cores), lane-major PRG ordering, and checksum as an extra masked coordinate.
  New lead story: the SecAgg server is bound by mask regeneration. hpdc/NOVELTY.md section 6.
- **FL-equation changes, overall effect (22 Dec 2026):** NOVELTY.md section 7. Narrow modulus helps
  everything (2.4x fewer bytes; network 30 -> 12 ms) but mostly not DRAM-specific: a fair 16-bit host
  gets 2x, leaving 1.23x for PuD. alpha_k pre-scaling breaks with dropouts: replaced by n_k scaling
  plus a summed-n coordinate, normalised at the end.
- **RowClone (22 Dec 2026):** NOVELTY.md section 8. Not a contribution alone (already inside Ambit's
  op count); uses: quantifies C1 (misaligned arrival would need slow PSM/LISA copies), first update
  cloned into the accumulator, 0.6 us checkpoints for checksum rollback, cheap PRG state set-up.
- **Recommended novelty (22 Dec 2026):** NOVELTY.md section 9. Thesis: placement-free in-DRAM secure
  aggregation. Three contributions: arrival-aligned bit-plane mapping; in-DRAM SecAgg pipeline (adds +
  ARX mask regeneration + RowClone); protocol co-design for exactness (n_k scaling, narrow modulus,
  checksum coordinate + RowClone checkpoints). Main target DDR5, HMC secondary.
- **Novelty assessment of the plan (22 Dec 2026):** NOVELTY.md section 10. Good as a whole, moderate
  per part; main threats are an unmeasured host PRG speed (AES-NI may cut the host mask time about
  3x), hypothetical hardware, and HPDC fit. Proposed a 1-day go/no-go measurement before Step 19.
- **Go/no-go measurement (22 Dec 2026):** `workloads/secagg_bench/maskbench.c`, output
  `results/maskbench_local.txt`, self-check PASSED. AES-128-CTR 0.59-0.72 cycles/byte, ChaCha20
  0.74-1.14; unmasking ResNet-18 K = 32 costs 0.36-0.41 core-s (AES). Projected: host masks 26-30 ms
  on 16 cores (8-9x the adds), 7 ms on 64 cores; in DRAM about 1.9 ms estimated. 5x threshold passes
  vs 16 cores, borderline vs 64. Decision pending. NOVELTY.md section 11.
- **maskbench on the user's EPYC 7473X server (22 Dec 2026):** `results/maskbench_epyc.txt`, all PASSED.
  AES masks for ResNet-18 K = 32: 210.7 ms on 1 core, 17.3 ms on 24, 13.1 ms on 48 (best).
  Add pass invalid (16-19 GB/s; NUMA first-touch suspected); NUMA-aware rerun next.
  In-DRAM advantage 5-11x vs 24 cores, 4-9x vs 48 cores; about 14 cores busy on masks at 400 Gb/s.
  NOVELTY.md section 12.
- **NUMA fix (22 Dec 2026):** the user's server has 16 NUMA nodes (2 sockets x 8, 3 cores each), so main-thread
  first touch put every buffer on node 0 (about one memory channel: matches 16-19 GB/s). maskbench now pins
  thread i to CPU i and first-touches each thread's range in parallel (MODE_INIT). Rerun pending.
- **NUMA rerun (22 Dec 2026):** `results/maskbench_epyc_numa.txt`, PASSED. Masks unchanged (AES 16.1 ms at 24,
  14.5 ms at 48 threads). Add pass still 19-22 GB/s at any thread count: not first touch. Suspect the
  container's memory is limited to one node (Mems_allowed) or memory sits on few nodes; diagnostics next.
- **Memory check (22 Dec 2026):** container may use all 16 nodes (Mems_allowed 0-15); each node has 8 GB
  (16 x 8 GB, likely one DIMM per channel, about 410 GB/s peak). So neither limit explains 19-22 GB/s;
  next: read /proc/<pid>/numa_maps during a run to see where the pages really are.
- **Page location (22 Dec 2026):** /proc/<pid>/numa_maps during a 48-thread run: 559,508 of 561,007 pages on
  node 0, no bind/interleave policy, despite pinned threads and parallel first touch. That explains the
  one-channel add bandwidth. Cause not yet known; next: free memory per node and kernel NUMA settings.
- **NUMA diagnosis closed (22 Dec 2026):** numactl --interleave=all lifts the add pass to 55.6 GB/s (26.9 ms);
  cause of node-0 placement not found. Host baseline = measured masks + 3.7 ms DRAM peak bound for adds
  (favours the host). Go/no-go numbers unchanged; decision on the paper's lead is with the user.
- **Step 19a (22 Dec 2026):** parameters with sources in `hpdc/PARAMS.md`. DDR5-4800: tRCD = tRP = 16 ns,
  tRAS 32, tFAW 13.31 ns (1 KB page); AAP 52 ns, 32-bit add 12.9 us; RowClone FPM 90 ns, PSM 551 ns per 4 KB.
  Finding: tFAW lets only about 9 of 32 banks per rank add at once (about 430 of 1,536 per socket),
  so the power limit binds for ResNet-50 and mask regeneration. Open: tRFC, page size, SIMDRAM 8n+1/8n+2, LISA ns.
- **Steps 19b/19c (22 Dec 2026):** `workloads/pud/pud_model.c`, 28 checks PASSED; output
  `results/pud_model_19c.txt`. Without spreading the mask work, ResNet-18 K = 32 takes 8.2 ms (my 1.5 ms estimate
  was wrong). New: masks can be generated in any bank, so spreading over P = 4 banks gives 3.39 ms (tFAW-bound),
  5-6x the host; ResNet-50 7.7 ms (4x). Energy 130 mJ vs roughly 4 J of host core energy (to measure).
  Aligned vs PSM copies: 3.8x time, 85x energy. NOVELTY.md section 14.
- **Step 19 reproduced on the user's server (22 Dec 2026):** pud_model 28 checks PASSED; Step 19c tables
  byte-identical (md5 da2398b47b974ed9d84c2d28bbbe5c6a). Step 19 done.
- **CAL letter edit (30 Dec 2026):** Contributions paragraph rewritten, shorter: (i) placement for free,
  (ii) rules for the remaining cases, (iii) evaluation with the headline numbers. 4 pages, no overfull lines.
- **CAL letter, user's edits synced (30 Dec 2026):** abstract split into shorter sentences ("is free"; "streaming" variant;
  dropped "Results for sparse and streaming updates are mixed"); Section I reworded ("memory-bound"; LIFL/GradsSharding;
  new "The obstacle is placement" paragraph ending "We observe ... ALIGNAGG builds on this"); contribution (iii) no longer
  says "we report where it loses". Still 4 pages, no overfull lines.
- **CAL letter v14 synced (30 Dec 2026):** repo main.tex = the author's v14 source plus fixes: [?] cite (prim -> hbmpim),
  full stop after contribution (iii), Section~\mbox{II-C}, Table II header (ALIGNAGG-I outside the speedup span, two-line
  host headers, fixes the 26.7 pt overfull box) and dagger note (now explains the cube folding, as the Limitations sentence
  was commented out). PrIM reference dropped; 22 refs; 4 pages; no overfull boxes.
