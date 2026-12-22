# Combining the CAL idea with Ambit: novelty for the HPDC paper (draft, 22 Dec 2026)

Separate from `DESIGN.md` (which describes the design itself). This file records where the novelty
comes from, what is already in prior work, which changes to the FL equation we make, and what the
first estimates say. All estimates are back-of-envelope; parameters marked **[verify]** are not yet
checked against a source.

Double-blind rule: the paper must cite the CAL letter in the third person ("prior work [x] showed
..."). Do not call the new design ALIGNAGG; the working name here is **PLANESUM**.

## 1. The two ideas being combined

**CAL letter (ALIGNAGG).** When near-data units share one interleaved address space, the address
interleaving itself partitions every arriving update among the units. With client buffers aligned to
the interleave stride, unit p holds slice p of every client and of the accumulator, so it adds them
with no copies, no knowledge of K, and no remote accesses.

**Ambit (MICRO 2017).** DRAM can compute bulk bitwise operations (majority via triple-row
activation, AND/OR, NOT) on whole rows (8 KB, 65,536 bits) inside a subarray. Constraints: operands
must sit in the same subarray, row-aligned; Ambit relies on a driver that places related bit vectors
in the same subarray (Sec. 5.4.2). Arithmetic needs a vertical (bit-sliced) layout (BitWeaving-V,
Sec. 8.2; SIMDRAM builds adders on this).

**The gap between them.** Ambit assumes data placed once, by software that knows what will be
combined. An FL server's operands are rewritten every round by the NIC, one client at a time, K is
not known in advance, clients drop out, and the result must be exact mod 2^R (secure aggregation).
Prior in-DRAM work also transposes data centrally (SIMDRAM's transposition unit in the memory
controller), a serial step on the arrival path. CAL solved the "placement must cost nothing on
arrival" problem for logic-layer cores; nobody has solved it for in-DRAM computing.

## 2. Candidate contributions

### C1. Arrival-aligned bit-plane layout (the CAL idea at subarray and bit granularity)
Reserve a PuD region of memory and give it a fixed physical-address-to-DRAM mapping. From low to
high address bits:

```
[ column (row bytes) ][ bank, all channels/ranks/banks ][ bit i (log2 R) ][ slot s ][ subarray ]
```

So the row index inside a bank is (subarray, slot, bit): slot s of a subarray is R consecutive rows,
one per bit plane. Consequences:
- Lane group g = (bank, subarray, column range) is the same for every slot. Bit i of parameter j of
  client k and bit i of parameter j of the accumulator are in the same subarray, at row-aligned
  positions, by address arithmetic alone. This is exactly CAL's "aligned buffers + interleaving =
  free partition", one level down.
- A client's update in slot s is R bit-plane segments of d/8 bytes each, at a fixed stride. The NIC
  writes them with an R-entry scatter-gather list (R = 32 or less), the same for every client and
  every round: no per-round placement, no copies, no knowledge of K.
- Slots form a ring of S + 1 (accumulator + S incoming); a 1,024-row subarray (1,006 data rows,
  Ambit Fig. 7) holds 31 slots of 32 rows, or 77 of 13 rows.
- Example, DDR, 8 KB rows, 768 banks (12 channels x 2 ranks x 32 banks **[verify DDR5 row size and
  bank count]**): slot stride 192 MB; ResNet-18 bit-plane segment 1.39 MB; 179 lane groups.
- Requirement: the memory controller must not XOR-hash bank bits with row bits inside the region
  (common in Intel controllers), or the alignment breaks. One fixed mapping for one region is a small
  controller change; it is the hardware cost we must state.

What is new vs Ambit Sec. 5.4.2: Ambit's driver places bit vectors once by allocation; here the
mapping itself guarantees alignment for data that a NIC writes every round, for any number of
clients. Honest risk: a reviewer may call C1 "Ambit's placement plus a mapping". The answer is the
arrival path (C2) and exactness (C3, C4), so C1 must not be sold alone.

### C2. Unit-local transposition on the write path
Bit-serial addition needs vertical data; updates arrive horizontal (one 32-bit word per value).
Three options, all evaluated:
1. **Client bit-plane encoding.** Clients mask, then transpose, and send bit planes. Server cost
   zero; transposition is a permutation of bits, so the masked modular sum is unchanged. Clients must
   know the lane width (part of the round's configuration). Default.
2. **Per-unit transposers (CAL principle).** On HMC, the interleaving already sends block b to vault
   b mod 32. Each vault's logic layer buffers the blocks that arrive for it (one bank row = 2,048
   bits **[verify HMC row size]** needs 32 blocks of 256 B, 8 KB of SRAM per active client stream),
   transposes them, and writes bit-plane rows into its own banks. Each update is written to DRAM once,
   already vertical; no cross-vault traffic; transposers work in parallel. For DDR the same idea puts
   one transposer per channel, fed by the channel interleaving.
3. **Central transposer** (SIMDRAM): baseline, shows the serial bottleneck.

### C3. Changing the FL equation to fit in-DRAM arithmetic
FedAvg: w_{t+1} = sum_k alpha_k w_k, alpha_k = n_k / sum n. We change it in three ways, each exact
under secure aggregation:
1. **Integer FedAvg, pre-scaled by clients.** Client k sends q_k = round(alpha_k u_k / Delta) as an
   integer mod 2^R (u_k = model delta). The server adds only; one scale by Delta at the end (O(d),
   once, not O(Kd)). No multiply in DRAM. (Standard in fixed-point SecAgg; the novelty is using it to
   remove every non-additive step from the in-DRAM path.)
2. **Minimal, non-power-of-two modulus.** Masked values are uniform R-bit numbers, so in-DRAM cost
   is linear in R (SIMDRAM: 8R + 2 row operations per add), while a CPU pays in whole bytes. Choose
   R = b + ceil(log2 K_max) + guard bits, with b-bit quantized updates. Example b = 8, K <= 32:
   R = 13 instead of 32, 2.4x fewer row operations, and 2.4x fewer bytes on the network and in DRAM.
   SecAgg allows any modulus; the bit-plane layout makes 13-bit numbers natural (13 rows per slot).
   Accuracy cost: b-bit stochastic quantization of updates (QSGD/FedPAQ-style; Step 21 measures).
3. **Dropouts as one more subtraction.** The host expands the masks of dropped clients' pairs into
   a correction vector, written like an update, subtracted in DRAM (add of the two's complement).
4. *(Optional)* **Sign aggregation by majority.** For signSGD-style FL, Ambit's triple-row activation
   is a native 3-input majority; an exact K-input majority still needs a counter (log2 K-bit adds).

### C4. Exactness without ECC: a linear checksum (ABFT)
Ambit cannot run under SECDED ECC (Sec. 5.4.5), and its triple-row activation fails at 0.29% under
+-10% process variation (Table 2). A wrong bit silently corrupts the global model, and secure
aggregation hides the inputs, so nobody can check them later. Use algorithm-based fault tolerance:
- Each round has a public seed; r_j are odd pseudo-random integers mod 2^R.
- Client k sends one extra scalar c_k = sum_j r_j y_kj mod 2^R of its masked update y_k.
- Linearity: sum_k c_k = c(sum_k y_k) mod 2^R, and the masks cancel in both sides.
- After the round the server computes c(result) once (one pass over d words: 1/(K+1) of the host
  aggregation traffic; on HMC done by the per-vault cores, unit-local) and compares.
- A single wrong word is always detected (r_j odd, so r_j e != 0 mod 2^R); several wrong words
  escape with probability about 2^-R (to prove). On a mismatch, redo the round's adds from the slots,
  if kept, or ask clients to resend.
- This protects hardware faults only, not malicious clients (they can already send garbage).

## 3. First estimates (unmeasured; ResNet-18, d = 11.7 M, K = 32, AAP = 49 ns from Ambit's DDR3)

| Substrate | R | Layout | Time for K adds | Note |
|---|---|---|---|---|
| Host, 12-ch DDR5 | 32 | - | >= 3.3 ms | streaming bound (CAL letter) |
| Logic-layer NDP on HMC (CAL) | 32 | aligned | 14.6 ms | simulated, rated clock |
| PuD in DDR, 768 banks | 32 | C1 | 0.40 ms | 179 of 768 banks busy; before tFAW/power |
| PuD in DDR | 13 | C1 + C3 | 0.17 ms | same |
| PuD in HMC (Ambit-3D, 256 banks, 2,048-bit rows **[verify]**) | 32 | C1 + C2 | 9.3 ms | small rows: 23 row layers per bank |
| PuD in HMC | 13 | C1 + C2 + C3 | 3.8 ms | 3.8x faster than the NDP cores |

Reading: in DDR the gain comes from wide rows; in HMC rows are short, so PuD beats logic-layer NDP
only with the narrow modulus. Neither number includes the activation power limit (tFAW), refresh,
arrival writes or the final scale and checksum pass; Step 19 adds them.

## 4. What remains to check before claiming novelty
- Literature: "processing-using-DRAM" + "secure aggregation" / "federated"; "bit-plane" + "PIM" +
  "gradient"; "ABFT" + "processing-in-memory" (checksums for PIM likely exist: cite, and claim only
  the masked-aggregation use); in-DRAM address mapping for PuD (e.g. work on PuD-aware allocation).
- DDR5 parameters: row (page) size per sub-channel, banks per rank, tRAS, tRP, tFAW.
- HMC 2.0 bank row size, and whether Ambit-3D assumed the same.
- SIMDRAM's 8n + 2 count for n-bit addition, and how it adds an n-bit operand to an n-bit
  accumulator in place (scratch rows needed per slot).

## 5. Proposed paper story (one paragraph)
In-DRAM computing can add secure-aggregation updates where the NIC writes them, but only if every
arriving update lands in the right subarray, in bit-plane form, at no cost per round. We show that a
fixed address mapping makes the placement free (C1), that transposition can be removed from the
server or made unit-local (C2), that a narrow, non-power-of-two SecAgg modulus with client-side
scaling turns FedAvg into pure in-DRAM addition and cuts its cost by up to 2.4x (C3), and that a
linear checksum restores exactness without ECC (C4). We compare against a DDR5 host and against
logic-layer NDP aggregation on HMC.
