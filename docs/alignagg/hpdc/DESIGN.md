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

## 9. What Ambit (Seshadri et al., MICRO 2017, doi 10.1145/3123939.3124544) gives us (read 22 Dec 2026)
The PDF was uploaded by the user; not committed (copyright). Page numbers are the proceedings pages.

**Parameters now sourced (replace the [verify] marks above):**
| Parameter | Ambit value | Where | Use in our model |
|---|---|---|---|
| Row width | 8 KB across a rank = 65,536 bits | Sec. 2, p. 276 | lane group size (D1) confirmed |
| Rows per subarray | 512 or 1,024; with 1,024: 1,006 data rows (D-group), 8 designated rows T0-T3, DCC0, DCC1 (B-group), 2 control rows C0/C1 | Sec. 5.1, Fig. 7, p. 279 | accumulator 32 + slots S x 32 + scratch fits; K x 32 = 1,024 does not (D2, D4) |
| AAP latency | 2 tRAS + tRP = 80 ns naive; 49 ns with the split row decoder (DDR3-1600 8-8-8) | Sec. 5.3, p. 280 | our 50 ns is Ambit's DDR3 value; DDR5 must be derived the same way: tRAS + 4 ns + tRP |
| Primitives | TRA = bitwise majority (AB + BC + CA); AND/OR via C0/C1; NOT via dual-contact cells; AAP and AP | Sec. 3-5 | the adder is built from these (Step 19) |
| Op sequences | and/or: 4 AAP; nand/nor: 5 AAP; xor/xnor: 5 AAP + 2 AP | Fig. 8, p. 280 | cost model inputs |
| Energy | +22% activation energy per extra wordline raised; and/or 3.2, nand 4.0, xor 5.5 nJ/KB vs 137.9 nJ/KB over the DDR3 interface (25-60x less) | Sec. 7, Table 3, p. 282-283 (Rambus model, DDR3-1333) | energy per AAP for our model |
| Bank parallelism | throughput scales with banks; evaluated with 8 banks (DDR3 module) and 256 banks (Ambit-3D on HMC 2.0) | Sec. 7, p. 282 | Ambit-3D is the in-DRAM point on the same HMC our CAL letter uses |
| Reliability | TRA: 0% failures at +-5% process variation, 0.29% at +-10%, 6.01% at +-15% | Table 2, p. 282 | limitations; motivates exactness checks |

**Adder cost.** Ambit does not give an adder. Its majority operation is the carry of a full adder
(carry = MAJ(a, b, c)), and SIMDRAM's 8n + 2 AAP/AP count for an n-bit add comes from building
the sum with MAJ and NOT as well. Built only from Ambit's Fig. 8 AND/OR/XOR sequences, a full adder
costs roughly twice as much. Step 19 derives the per-bit command sequence from Ambit's B-group
addresses (Table 1) and checks it against SIMDRAM's count.

**What Ambit already does (novelty boundary, must be stated in the paper):**
- Sec. 5.4.2: a driver interleaves a large bit vector across subarrays "such that the corresponding
  portions of each bitvector are in the same subarray". This is subarray-aligned placement in
  general (our D2 at subarray granularity). Our contribution cannot be that idea; it is applying it to
  operands that are rewritten by the NIC every round, arrive one client at a time, in unknown number
  (K), with dropouts, and must be summed exactly mod 2^32 (D2 + D4 + D5).
- Sec. 8.2: BitWeaving-V, a vertical (bit-sliced) column layout, accelerated by Ambit. Bit-serial
  vertical layout in Ambit-style DRAM has precedent; cite it.

**New problems the spec missed:**
1. **ECC.** Sec. 5.4.5: Ambit does not work with SECDED ECC or with data scrambling, because the
   DRAM modifies data in place; only triple modular redundancy is homomorphic. Server DRAM uses ECC
   (DDR5 also has on-die ECC). This is the main deployment objection; the paper needs a position:
   the PuD region is a separate non-ECC (or TMR) region holding masked, integrity-checked data; a
   bit flip corrupts one round's sum, which SecAgg cannot detect, so integrity needs a check
   (for example clients send a checksum of their masked update; the sum of checksums must match).
2. **Coherence with the NIC path.** Sec. 5.4.4: source rows must be flushed from on-chip caches
   and destination rows invalidated before an operation. NIC writes on Intel servers go into the
   LLC (DDIO), so an arriving update must be written back to DRAM before the add. This cost must be
   in the arrival model (Step 20); disabling DDIO for the PuD region is the alternative.
3. **Power limit.** Ambit's throughput assumes banks run in parallel; the pages read do not model
   tFAW or a power cap. Our model must (D6), with the +22% per extra wordline energy.

**Decision this suggests (for the user):** two substrates instead of one: (a) Ambit-style PuD in
DDR DIMMs of the server; (b) Ambit-3D in HMC, which lets us compare directly with the CAL letter's
logic-layer NDP on the same memory (32 vaults, 256 banks) using our existing DAMOV numbers.
