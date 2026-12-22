# In-DRAM secure aggregation for FL: design spec (Step 18, draft 22 Dec 2026)

Target: HPDC 2027 (abstract Jan 11, paper Jan 18, 11 pages + refs, ACM sigconf, double-blind).
Everything marked **[verify]** is a parameter taken from memory or a paper snippet and must be
checked against the source before it goes into a figure.

## 1. Problem
An FL server with secure aggregation (SecAgg, Bonawitz et al.) receives K masked updates per round.
Masked updates are vectors of R-bit integers (R = 32); the server only needs their sum mod 2^R, the
pairwise masks cancel in the sum. The host reads (K+1)·d·4 bytes per round from DRAM: for ResNet-18,
K = 32, 1.5 GB, at least 3.3 ms on a 12-channel DDR5-4800 socket at peak, and it spends that
bandwidth and energy for one integer add per word.

## 2. Why in-DRAM (processing-using-DRAM, PuD)
- The sum is integer mod 2^R: bit-serial addition in DRAM is exact, and the wraparound is free (drop
  the final carry). No multiply: clients pre-scale by alpha_k in fixed point before masking.
- The operands are written into DRAM by the NIC anyway; adding them where they land removes the
  read-back over the memory channel.
- Unlike logic-layer NDP (the CAL letter, cited in the third person), PuD runs in commodity DRAM
  (DDR5 DIMMs of the server itself), with SIMDRAM-style bulk bit-serial operations.

## 3. What changes vs. near-data processing (why placement is a correctness issue again)
- Operands of one operation must be in the **same subarray**, row-aligned.
- Bit-serial arithmetic needs a **vertical layout**: bit i of 65,536 values in one rank-wide row
  (8 chips x 8 kb rows = 65,536 bits **[verify for DDR5 x4/x8 parts]**).
- A subarray cannot hold K·R rows (K = 32: 1,024 rows of 512 **[verify]**), so clients must be
  **added as they arrive** into a 32-row accumulator.

## 4. Design
D1. **Lane groups.** Split the d parameters into G = ceil(d / 65,536) lane groups (ResNet-18: 179).
    Group g owns parameters [65,536·g, 65,536·(g+1)) and one home subarray s(g).
D2. **Subarray-aligned arrival layout** (Eq. 2 of the CAL letter at subarray and bit granularity):
    chunk g of every client is written, transposed, into an incoming slot of subarray s(g).
    Each home subarray holds: accumulator (R rows), incoming slots S·R rows (S = 1 or 2), scratch
    rows for the adder (carry, temporaries) **[count from SIMDRAM]**.
D3. **Who transposes.** (a) a SIMDRAM-style transposition unit in the memory controller, on the NIC
    write path; (b) clients send bit-sliced updates (transpose after masking; no server cost; the
    server still never sees plaintext). Evaluate both; (b) is the default.
D4. **Streaming accumulation.** When chunk g of client k has landed, issue acc_g += in_g
    (one R-bit add, 8R+2 AAP/AP **[verify: SIMDRAM]**), then free the slot. Adds overlap with the
    network receive of the next client.
D5. **Dropouts.** SecAgg's recovery yields the masks of dropped clients' pairs; the host expands them
    (PRG) and writes them like an update; the DRAM subtracts (or adds the two's complement).
    Cost = one extra "client" per dropped client plus host PRG work.
D6. **Placement of groups.** Spread the G home subarrays over all channels x ranks x banks so that the
    adds of different groups run in parallel; respect tFAW / power limits on concurrent activations.
D7. **Optional.** signSGD majority vote with Ambit MAJ (1-bit updates).

## 5. Model (Steps 19-20, C, no Python)
Inputs: DRAM organisation (channels, ranks, banks, subarrays, row bits), timings (tRCD, tRAS, tRP,
tRRD, tFAW, tRFC/tREFI), PuD op costs (AAP/AP per R-bit add, per subtract), energy per ACT/PRE and per
column access, network rate (400 Gb/s per port, ports), K, d, R, S, dropout count, transposition mode.
Outputs per round: time (adds, arrival writes, transposition, refresh), the critical path with the
network overlapped, energy, host DRAM bandwidth used.
Checks: hand-computed cases; reproduce one published SIMDRAM addition throughput **[verify]**.

## 6. Baselines
- Host, 12-channel DDR5-4800: streaming bound 3.3 ms (ResNet-18, K = 32) and DRAM energy at
  25 pJ/bit (Larimi et al.); integer adds are as memory-bound as float FMAs.
- Logic-layer NDP (the CAL letter's AlignAgg): its simulated time and energy, cited.
- PuD without the arrival layout (operands in different subarrays: RowClone/LISA copies first).

## 7. Accuracy (Step 21, C only)
Fixed-point pre-scaling: alpha_k · u_k quantized to F fractional bits in R = 32. Measure the
aggregate error vs float over update distributions (Gaussian with layer-wise scales, heavy tails),
K = 8-128; report the F that keeps relative error below 1e-6 and the overflow margin
(log2 K bits). Training accuracy is argued from the error bound plus prior fixed-point SecAgg use,
not from new training runs.

## 8. Open decisions for you
1. Memory target: DDR5 DIMMs of the server (default) and/or HBM.
2. Transposition: client bit-slicing as the default (D3b)?
3. Scope: include the optional majority vote (D7), or leave it out for length?
4. NDP baseline: cite the CAL numbers only, or also run an integer (masked) kernel on the NDP
   cores in DAMOV (3-9 extra runs)?
