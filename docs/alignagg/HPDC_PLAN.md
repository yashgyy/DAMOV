# HPDC extension plan (after the CAL retitle, 22 Dec 2026)

## How the CAL letter changed the HPDC story
CAL now says: on logic-layer NDP cores, FL aggregation needs only alignment of the client buffers to
the unit stride plus a per-unit traversal; the index-interleaved placement (Eq. 2) adds about 6%.
HPDC takes the opposite regime: processing-using-DRAM (PuD), where the DRAM arrays themselves add.
There, alignment to the vault stride is not enough:
- operands of one operation must be in the same subarray, row-aligned (Ambit, SIMDRAM);
- bit-serial arithmetic needs a vertical (transposed) layout: bit i of 65,536 values in one row;
- a subarray cannot hold K x 32 rows (K = 32 needs 1,024 rows), so clients must be added as they arrive.
So placement becomes a correctness requirement again, at subarray and bit granularity. The CAL
letter is the motivation and the near-data baseline, cited, not repeated.

## Proposed contributions
1. Secure aggregation in DRAM: masked updates are integers mod 2^32, so bit-serial addition is exact
   and the wraparound is free (drop the last carry). Clients pre-scale by alpha_k (fixed point), so
   the server only adds; no multiply in DRAM.
2. Subarray-aligned arrival layout (Eq. 2 at subarray granularity): chunk c of every client lands in
   the subarray of accumulator c, transposed.
3. Who transposes: a SIMDRAM-style unit at the memory controller, or the clients send bit-sliced
   updates (no server cost; compare both).
4. Streaming accumulation: one 32-row accumulator + one incoming slot per subarray; overlap the adds
   with the network receive; dropouts handled by a host-expanded mask and an in-DRAM subtract.
5. Optional: 1-bit majority vote (signSGD) with Ambit MAJ.
6. Systems angle for HPDC: several concurrent FL tasks, host memory bandwidth freed, NIC/RDMA path.

## Baselines
Host with 12-channel DDR5 (the CAL bound: ResNet-18, K = 32, 1.5 GB, 3.3 ms at peak), host on HMC,
CAL's logic-layer NDP (AlignAgg and AlignAgg-C), and in-DRAM aggregation.

## Model to build (Step 15 onward)
C model of PuD timing and energy: AAP/AP counts per 32-bit add (SIMDRAM: 8n+2), tRAS/tRP per AAP,
tFAW / power limit on concurrent activations, refresh, transposition cost, arrival writes;
data movement from our Ramulator traces. Rough estimate (unmeasured): about 0.4 ms per round for
ResNet-18, K = 32, if enough banks work in parallel.

## Open questions
- Literature re-check on Google Scholar / DBLP (in-DRAM FL or secure aggregation).
- HPDC 2027 call (read via search, hpdc.sci.utah.edu/2027, 22 Dec 2026): Atlanta, part of FCRC 2027, June 7-10.
  Abstract registration Jan 11, 2027; paper submission Jan 18, 2027 (firm); notification Mar 30.
  At most 11 pages excluding references, ACM sigconf template, double-blind (cite the CAL letter in
  the third person), optional 2-page AD/AE appendix. About 4 weeks from today.
- Accuracy: fixed-point pre-scaling and quantization error of FedAvg (needs a small training check).

## Schedule (decided 22 Dec 2026: direction A, in-DRAM secure aggregation)
| Step | What | Target date |
|---|---|---|
| 18 | Design spec `hpdc/DESIGN.md`: layout, protocol, model scope, open decisions | Dec 23 |
| 19 | C model of PuD timing and energy (`workloads/pud/`), unit tests vs hand calculations | Dec 27 |
| 20 | Arrival path: transposition, arrival writes, network overlap, dropouts; check vs a published SIMDRAM number | Dec 30 |
| 21 | Fixed-point accuracy analysis in C | Jan 2 |
| 22 | Baselines and sensitivity (K, d, banks, power limit, ports, concurrent tasks, dropouts) | Jan 6 |
| 23 | Abstract and title; register on the HPDC site | Jan 11 (deadline) |
| 24 | Paper draft, ACM sigconf, 11 pages, figures | Jan 15 |
| 25 | Proofread, double-blind check, artifact appendix decision; submit | Jan 18 (firm) |

## Novelty (22 Dec 2026)
Combination of the CAL idea with Ambit, and changes to the FL equation: see `hpdc/NOVELTY.md`
(contributions C1-C4, first estimates, checks before claiming novelty). Working name PLANESUM
(not ALIGNAGG, for double-blind review).

## Status after the go/no-go (22 Dec 2026)
Plan = hpdc/NOVELTY.md section 9 (unchanged). Go/no-go passed on the user's EPYC server (section 12).
Title stays PLANESUM (working); the lead (speed vs energy/freed cores) is decided after Step 19.
Step 19 is split:
- 19a: source the model's parameters (DDR5 row size, banks, tRCD/tRAS/tRP/tFAW/tRFC; SIMDRAM's adder
  command count; RowClone FPM/PSM and LISA latencies; Ambit energies). Output: hpdc/PARAMS.md.
- 19b: `workloads/pud/pud_model.c` (C): one round = arrival writes + adds + mask regeneration +
  checksum pass, per bank, with tFAW and refresh; unit tests against hand calculations.
- 19c: first results: ResNet-18 K = 32 vs the measured host; aligned vs RowClone/LISA placement.
