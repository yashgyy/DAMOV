# Literature check: in-DRAM secure aggregation for FL (direction A, 22 Dec 2026)

Goal: is in-DRAM (processing-using-DRAM) aggregation of federated-learning updates, in particular
secure aggregation (masked integer sums mod 2^R), already published?

## Verdict
No paper found that does FL server aggregation (plain or secure) with processing-in-memory or
processing-using-DRAM. The building blocks exist separately (in-DRAM bit-serial arithmetic; secure
aggregation protocols; near-memory gradient updates). Novelty must be the FL mapping, not in-DRAM
addition itself. Searches were web-only (no ISCA/MICRO/HPCA full-text index); re-check with Google
Scholar / DBLP before submission.

## Closest prior work by group
In-DRAM computing (the substrate we would reuse; must cite):
- Ambit (MICRO 2017): bulk AND/OR/NOT via triple-row activation. RowClone (MICRO 2013): in-DRAM copy.
- SIMDRAM (ASPLOS 2021, arXiv 2012.11890): bit-serial SIMD in DRAM, vertical (transposed) layout,
  transposition unit in the memory controller; n-bit addition = n iterations, (8n+2) AP/AAPs.
  Operands must be in the same subarray.
- Proteus (arXiv 2501.17466): dynamic bit-precision, narrow values, bit-parallel carry-lookahead
  variants; carries moved across subarrays with LISA.
- MIMDRAM (arXiv 2402.19080), PipeDRAM (arXiv 2609.30998, transposition-free PUD), MVDRAM
  (arXiv 2503.23817, GeMV in unmodified DRAM), PUDTune (arXiv 2505.05266).
- DRISA, ComputeDRAM, ELP2IM (in bibliographies; not read).
- Ambit (MICRO 2017) read in full from the user's copy (22 Dec 2026): subarray-aligned placement of
  large bit vectors (Sec. 5.4.2) and vertical layout (BitWeaving-V, Sec. 8.2) are already there; see
  hpdc/DESIGN.md section 9.
Near-memory / PIM for training (not FL server aggregation):
- GradPIM (HPCA 2021, arXiv 2102.07511): weight-update logic at DDR4 bank-group I/O.
- PIM-Opt (PACT 2024, arXiv 2404.07164): distributed optimization on UPMEM; not FL.
- NEURON-Fabric (arXiv 2606.15045): low-bit (sign/ternary) gradient aggregation in a CXL memory
  controller using bitwise logic; distributed training, not in-DRAM, not FL, not secure.
PIM for cryptography (adjacent):
- FHEmem (arXiv 2311.16293), Anaheim (HPCA 2025), HE-PIM (arXiv 2605.12841), UPMEM HE study
  (arXiv 2309.06545), HULK (arXiv 2610.18391): homomorphic encryption, not masking-based secure aggregation.
FL server aggregation systems (not in memory):
- Smart-NIC/DPU aggregation (BlueField-2, arXiv 2307.06561): offload can be slower than the host.
- FedMECA (ACM, doi 10.1145/3786335.3813142): streaming-reduction aggregation in software.
- Serverless gradient sharding (arXiv 2604.22072).
FL with compute-in-memory on clients/keys only:
- FedUHD (arXiv 2508.12021): in-memory HDC on clients. Memristor CIM chip with PUF/TRNG for FL keys
  (Nature Electronics 2025, s41928-025-01390-6).
Secure aggregation protocols (workload source):
- Bonawitz et al. (SecAgg), SecAgg+, Turbo-Aggregate (arXiv 2002.04156), Aion (USENIX Sec 2025),
  CHRONOS (arXiv 2604.19053, TrustZone for masks), sparsified SecAgg (arXiv 2112.12872).
  Server cost: masked sums mod 2^R plus mask removal for dropped users (PRG expansion).
signSGD majority vote (ICLR 2019, arXiv 1810.05291): no in-DRAM implementation found.

## What would be novel (to verify by design and evaluation)
1. Server-side secure aggregation in DRAM: masked updates are integers mod 2^R, so bit-serial
   in-DRAM addition is exact (the carry out of bit R-1 is simply dropped: wraparound is free).
2. Subarray-aligned arrival layout (Eq. 2 at subarray granularity): chunk c of every client must be
   written (transposed) into the subarray holding accumulator c; otherwise the add cannot run.
   Here placement is a correctness requirement, not a 3% optimisation.
3. Streaming accumulation as clients arrive: a subarray cannot hold K x R rows (K = 32, R = 32 needs
   1024 rows > a typical 512-row subarray), so keep one R-row accumulator plus one incoming slot and
   add each client on arrival, overlapping compute with the network receive.
4. Dropout handling: host expands masks of dropped clients (PRG), in-DRAM subtract.
5. Optional: in-DRAM majority vote for signSGD-style 1-bit updates (Ambit MAJ3 / multi-row MAJ).

## Rough feasibility (my arithmetic, not measured)
SIMDRAM-style 32-bit add: 8*32+2 = 258 AAPs; at about 49 ns per AAP (Ambit, DDR3) about 12.6 us per
add over a full row (an 8 kB row = 65,536 one-bit columns = 65,536 values per add). ResNet-18,
11.7 M parameters = about 179 such row groups. If those groups run in parallel in different banks
(enough banks in an HMC-class stack), K = 32 clients need 31 adds, about 0.4 ms per round, against
about 13.7 ms for ALIGNAGG at the rated clock (32.96 M cycles at 2.4 GHz). Optimistic: ignores
transposition, arrival writes, bank power limits (tFAW) and refresh; must be modelled properly.

## Re-check before CAL submission: server-side FL aggregation on near-memory processing (21 Dec 2026)
Web searches (FL/FedAvg aggregation with PIM, NDP, UPMEM, HBM-PIM, CXL; arXiv 2024-2026). arxiv.org
itself is not reachable from this container, so abstracts were read through search snippets.
- No work found that evaluates FL *server* aggregation on PIM/NDP. The letter's "we are not aware"
  sentence stands.
- GradsSharding (A. Barrak, arXiv 2604.22072, Apr 2026): shards FL server aggregation along the
  parameter axis across serverless functions (AWS Lambda), bit-identical to tree aggregation. Software
  precedent for per-index-range FL aggregation -> now cited in related work.
- NEURON-Fabric (arXiv 2606.15045, Jun 2026, authors anonymous in the snippets): a CXL memory
  controller aggregates low-bit (sign / ternary) gradients as cache lines pass, for data-parallel
  training, cycle-level timing study. Near-memory aggregation, but not FL and not full-precision
  averaging. Not cited (no author list); worth a look if a reviewer raises CXL.
- FedUHD (arXiv 2508.12021): in-memory computing on the FL *clients* (PCM HDC). Consistent with
  "FL work on processing in memory targets the clients".
- FL server offload to a SmartNIC/DPU (BlueField-2, CANDARW 2023), FedMECA (CAIS 2026, streaming
  aggregation in software): not near-memory.
Recommendation: one more check on Google Scholar / DBLP (not reachable here) right before submitting.
