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

## 6. Is C1-C4 good novelty? Assessment and how to strengthen it (22 Dec 2026)

**Honest verdict on C1-C4 alone: moderate, borderline for HPDC.** Each piece has a known parent:
C1 Ambit's subarray placement (Sec. 5.4.2) plus a fixed mapping; C2 client-side bit slicing is
software bitslicing; C3 fixed-point SecAgg with a chosen modulus is standard practice; C4 is
algorithm-based fault tolerance (Huang and Abraham, 1984). The combination is new (no FL server work
in PuD found), but a reviewer can list a parent for every part, and a model-only evaluation makes it
weaker. It also attacks a step that is not the bottleneck: the host adds 1.5 GB in about 3.3 ms,
while the same updates take about 30 ms to arrive at 400 Gb/s.

**The bottleneck that is real: mask regeneration.** In SecAgg (Bonawitz et al., CCS 2017) each
client adds a self mask PRG(b_k) and pairwise masks PRG(s_kv). The server must reconstruct and
expand b_k for every surviving client, every round, and s_kv for every pair of a dropped client.
LightSecAgg (arXiv 2109.14236) and Turbo-Aggregate (arXiv 2002.04156) both name this PRG step as
the dominant server cost of SecAgg. Estimate (ResNet-18, K = 32, no dropouts): 1.5 GB of PRG output;
at about 1.5 cycles/byte for vectorised ChaCha20 **[verify]** that is 0.94 core-seconds, 58 ms on 16
cores: 18x the addition, and longer than the network time (30 ms). So a SecAgg server needs many
cores fully busy just to keep up with its NIC. That is a systems problem worth an HPDC paper.

### C5. Mask regeneration in DRAM (new, strongest contribution)
Key observation: in the bit-plane layout, **rotation is free** (a 32-bit rotate only renames rows),
**XOR is native** (Ambit: 5 AAP + 2 AP per row), and addition is bit-serial. Those are exactly the
three operations of ARX ciphers (ChaCha, Speck). Also, every lane uses the same key (one seed per
vector), so key words are constants: XOR with a constant bit is a copy or a NOT, and adding a constant
is cheaper than a full add. So the server can expand the masks in DRAM, next to the accumulator, and
subtract them there; the CPU never touches the d-length vectors.

Estimated costs (row operations per output word per lane, from Ambit's xor and SIMDRAM's add):
| PRG | ops per word | state rows | K = 32 self masks, 768 banks (no power limit) |
|---|---|---|---|
| ChaCha20 | 9,898 | 512 | 3.6 ms |
| ChaCha8 | 4,114 | 512 | 1.5 ms |
| Speck64/128 (CTR) | 7,371 | 64 | 2.7 ms |
vs about 58 ms on 16 CPU cores. (Waves: 5,728 row-words of masks over 768 banks.)

Problem found and the protocol change that fixes it (C3 extended): a ChaCha block gives 16
consecutive words of the stream, but lane l of a row holds parameter g x 65,536 + l, so the 16 words
of one lane's block would belong to 16 different lanes. Fix by redefining the mask-to-parameter
order (**lane-major PRG ordering**): word i of the block computed in lane l masks parameter l of
layer i of the same subarray. Clients use the same order, at no cost to them. Speck (2-word blocks,
64 rows of state) fits a subarray more easily than ChaCha (16 words, 512 rows); Step 19 decides.
Security argument: CTR-mode PRG with a public, lane-dependent counter; reordering outputs does not
change PRG security. Speck has adoption concerns; ChaCha8 is the likely choice.

Literature check (22 Dec 2026, web search): no bitsliced ChaCha/AES PRG on processing-using-DRAM
found. Closest: AES and SHA-256 on UPMEM (near-memory, arXiv 2605.20047); CryptoSRAM (bitsliced AES
in SRAM, arXiv 2509.22986); DARTH-PUM (AES in hybrid analog/digital PUM, ASPLOS). Must re-check on
Scholar/DBLP.

### C4 revised: checksum as an extra masked coordinate
The C4 version above (clients send a checksum of the masked update) does not account for self masks
removed in DRAM, and a checksum of the plain update would leak a projection of it. Better: each
client appends one coordinate, c(x_k) = sum_j r_j x_kj mod 2^R, to its vector before masking. It is
masked and summed like every other coordinate, so the server learns only sum_k c(x_k) = c(sum_k x_k),
nothing per client. The server compares it with c(result), one pass over the result. This checks the
in-DRAM addition and the in-DRAM mask expansion together.

### New lead story
"Under secure aggregation, an FL server is bound not by adding updates but by regenerating the
masks: tens of core-milliseconds per round, more than the network time. We move both into the DRAM
that holds the updates." Order of contributions in the paper: C5 (mask regeneration in DRAM, with
lane-major PRG ordering), C1+C2 (updates arrive already aligned and bit-sliced), C3 (FL equation:
integer pre-scaled FedAvg, narrow modulus), C4 (exactness check as a masked coordinate).

### Other ways to strengthen the paper
1. **Cycle-level DRAM evaluation:** add AAP/AP commands to the Ramulator in this repository (DAMOV),
   with Ambit's timings, so tFAW, refresh and interference with host traffic are simulated, not
   estimated. Biggest credibility gain; about a week.
2. **Real-chip evidence:** cite measured PuD on commodity DDR4 (ComputeDRAM, MICRO 2019; functionally
   complete Boolean logic and many-row activation in real DRAM chips, HPCA 2024 / DSN 2024
   **[verify titles]**) for error rates in C4 and for feasibility.
3. **Many-row majority:** majority of 5 or more rows (if real chips support it) could cut the adder
   cost; optional, if the literature gives numbers.
4. **Accuracy without Python:** a small C training check (logistic regression or a 2-layer MLP on a
   synthetic or MNIST-sized set) with b-bit quantised, integer FedAvg vs float FedAvg.
5. **Compare against LightSecAgg**, which lowers server cost by reconstructing one aggregate mask;
   our in-DRAM PRG helps SecAgg and SecAgg+ (used in practice); show where each wins.

## 7. Do the FL-equation changes help overall, or only the in-DRAM path? (22 Dec 2026)

| Change | Helps in-DRAM | Helps the whole system | Cost / risk | Verdict |
|---|---|---|---|---|
| Integer updates, server only adds | yes (no multiply in DRAM) | neutral: every SecAgg deployment already quantises to integers | quantisation error (same as any SecAgg) | keep, but fix the weights (below) |
| Pre-scaling by alpha_k = n_k / sum n | yes | **breaks with dropouts**: sum n is not known before the round ends | wrong average if a client drops | replace: clients send n_k x u_k plus n_k as one more coordinate; server divides by the summed n once at the end (O(d)); costs log2(n_max) extra bits of R |
| Narrow modulus R = b + log2 K_max + guard | yes, cost linear in R | **yes, most of the gain is here, and not DRAM-specific**: 2.4x fewer bytes on the network (30 -> 12 ms at 400 Gb/s, ResNet-18, K = 32), in memory, and of PRG output | b-bit quantisation accuracy (QSGD/FedPAQ say 8 bits is usually close to float; we must measure); overflow if more than K_max clients | keep; the fair host baseline must get the same quantisation |
| Lane-major PRG ordering | yes (needed for C5) | neutral: a renaming, no cost or security change | clients must know the lane width (fixed per deployment) | keep |
| Checksum as an extra masked coordinate | yes (replaces ECC for the PuD region) | yes: also catches host-side memory or compute errors; reveals only c(sum), a function of the sum the server learns anyway | one extra coordinate, one pass per client, one pass by the server | keep |

**Fairness consequence.** If the host gets the same quantisation, it works at 16-bit granularity
(it cannot do 13-bit arithmetic efficiently), so it gains 2x from the narrow modulus too. The
in-DRAM-only advantage of the narrow modulus is then the bit granularity: 16 / 13 = 1.23x, not 2.4x.
The paper must report both: total gain of the co-design, and the part that needs PuD.

**PRG output width.** ChaCha gives 32-bit words; with R = 13 each word can mask two parameters
(26 bits used), halving the PRG work for host and DRAM alike. Same fairness rule applies.

**Overall answer.** The changes help the whole system mainly by shrinking the data (network,
memory, PRG), which any server benefits from; the parts specific to in-DRAM aggregation are lane-major
ordering, the bit-granular modulus and the in-DRAM checksum. They cost accuracy only through
quantisation, which SecAgg already requires; that must be measured (Step 21), and one change (alpha_k
pre-scaling) must be replaced by end-of-round normalisation to survive dropouts.

## 8. RowClone (Seshadri et al., MICRO 2013): where it fits (22 Dec 2026)

RowClone copies or initialises whole DRAM rows inside DRAM. FPM (fast parallel mode): source and
destination in the same subarray, two back-to-back ACTIVATEs, about 80 ns per row (number quoted in
Ambit Sec. 3.4). PSM (pipelined serial mode): between banks over the chip's internal bus, much slower
than FPM **[verify RowClone's PSM latency]**. Between subarrays of one bank: LISA (HPCA 2016).

**Not a new contribution on its own:** Ambit already uses RowClone-FPM for every operand copy into its
designated rows, so it is inside our 8R + 2 operation count. It does help in five places:

1. **Argument for C1.** FPM works only inside a subarray. Without the arrival-aligned mapping, every
   arriving update (1.5 GB per round for ResNet-18, K = 32) would first need PSM or LISA copies into
   the right subarray. C1 is what keeps every copy on the fast path; this quantifies C1's value
   (Step 19: the same round with updates in random subarrays plus PSM/LISA copies).
2. **Free accumulator start.** Instead of zeroing the accumulator and adding K updates, clone the
   first arriving update into it (R row copies per lane group) and add K - 1. Saves one of K adds
   (3% at K = 32); zeroing would cost about 5,728 row copies x 80 ns / 768 banks = 0.6 us anyway.
3. **Cheap checkpoints for C4.** Before each batch of adds, clone the accumulator into a spare slot
   (R copies per lane group, about 0.6 us per checkpoint). On a checksum mismatch the server rolls back
   to the last checkpoint and redoes only the adds since then, without asking clients to resend.
   Needs the incoming slots kept until the checkpoint after them: S grows by the batch size.
4. **PRG state set-up for C5.** A ChaCha/Speck state is constants, key and counter. Constant and key
   bits are the same in every lane, so each state row is a clone of the all-0 or all-1 control row
   (Ambit's C0/C1). The counter differs per lane: keep "lane index" rows stored once and clone them.
   So state initialisation costs one FPM per state row instead of a write over the channel.
5. **Dropout correction and recovery slots** reuse the same ring slots; RowClone moves nothing between
   banks in the normal path.

**Where RowClone does not help:** returning the new global model to clients (it is in bit planes;
clients can read bit planes, symmetric with C2), and the transposition itself (a permutation of bits
across rows, which RowClone cannot do).

**For the paper:** a short paragraph and one experiment (point 1: aligned arrival vs RowClone-PSM/LISA
placement), plus the checkpoint mechanism as part of C4.

## 9. Recommended novelty for HPDC: CAL + Ambit + RowClone (22 Dec 2026)

**Thesis (one sentence).** In-DRAM computing pays off for an FL server only if every update the NIC
writes lands where the DRAM can compute on it, at no cost per round; we get that from the address
mapping (the CAL insight, one level down), and then run the whole expensive part of secure
aggregation (mask regeneration, summation, verification) inside the DRAM that holds the updates.

**Why the three papers fit together.** Ambit and RowClone are fast only inside one subarray
(triple-row activation, RowClone-FPM); across subarrays or banks they fall back to LISA or
RowClone-PSM. Both assume data placed once by software. CAL showed that address interleaving can
place data that is rewritten every round, for free and without knowing K. Combining them removes
the assumption that limits Ambit/RowClone for streaming data.

Working title: "PLANESUM: Placement-Free In-DRAM Secure Aggregation for Federated Learning".

**Three contributions (the paper's structure):**
1. **Arrival-aligned bit-plane mapping** (C1 + C2). A fixed mapping of a reserved region (row =
   subarray | slot | bit) so a client's update, written by the NIC as at most R bit-plane segments,
   lands with every lane in the subarray and row position of its accumulator. Every later Ambit and
   RowClone operation is then the fast in-subarray kind. Clients send bit planes (no server
   transposition). Evaluated against the alternative: normal placement + RowClone-PSM/LISA copies.
2. **In-DRAM SecAgg pipeline** (C5 + RowClone uses). The first update is cloned into the accumulator;
   the others are added bit-serially; self masks (and dropped clients' pair masks) are regenerated in
   DRAM with an ARX PRG (rotation free in bit planes, XOR native, key constant per row so its state
   rows are RowClone copies of Ambit's all-0/all-1 rows, lane-major output order) and subtracted in
   place. The CPU only reconstructs seeds (Shamir, scalar work) and makes one final pass.
3. **Protocol co-design for exactness** (C3 + C4). n_k-scaled integer FedAvg with one normalisation at
   the end (survives dropouts), a bit-granular modulus R = b + log2 K_max + guard, and a checksum
   carried as one extra masked coordinate, with RowClone checkpoints so a mismatch rolls back a few
   adds instead of the round (exactness without ECC).

**Evaluation plan.**
- DDR5 server memory as the main target; HMC (Ambit-3D) as the secondary one, to compare directly
  with logic-layer NDP aggregation (the CAL letter, cited in the third person).
- Ramulator with AAP/AP and RowClone commands (tFAW, refresh, host-traffic interference); an analytic
  model as the fallback if the Ramulator change does not finish in time.
- Fair host: same quantisation (16-bit), ChaCha speed measured on this machine in C, not assumed.
- Experiments: round time and energy vs host for ResNet-18/50 and MobileNetV2, K = 8-128; breakdown
  (arrival, adds, PRG, checksum); aligned vs PSM/LISA placement; dropout rate sweep; power limit
  sweep; bits R sweep; accuracy of integer FedAvg (small C training check).

**Dropped or deferred:** signSGD majority vote; central transposer (baseline only); HMC-specific
per-vault transposers (mention, do not build).

**Risks and answers.**
| Risk | Answer |
|---|---|
| "Ambit hardware does not exist" | cite measured PuD on commodity DDR4 chips; state the DRAM changes (Ambit: about 1% area) |
| "SecAgg+ / LightSecAgg reduce the server's PRG work" | SecAgg+ cuts pair masks to O(log K) neighbours but every survivor's self mask is still expanded; compare with LightSecAgg explicitly |
| "Each part has a parent" | the claim is the arrival path for rewritten data and the full SecAgg pipeline in DRAM; no prior FL server work in PuD found |
| Model-only results | Ramulator commands, measured host PRG speed, sensitivity sweeps |
| 4 weeks left | Ramulator change is the critical path; analytic fallback keeps the deadline |

## 10. Is the section 9 plan good novelty? Honest assessment (22 Dec 2026)

**Novelty: good as a whole, moderate per part.** No prior work found on FL secure aggregation in
processing-using-DRAM, nor on an ARX PRG (ChaCha/Speck) in PuD. The "SecAgg servers are bound by
mask regeneration" premise is supported by LightSecAgg and Turbo-Aggregate. Each part alone has a
parent (Ambit placement, bitslicing, fixed-point SecAgg, ABFT), so the paper must sell the pipeline.

**The bigger threats are not novelty:**
1. **The premise depends on the host's PRG speed, which is not measured.** Deployed SecAgg often uses
   AES-CTR with AES-NI, around 0.5 cycles/byte **[verify]** instead of the 1.5 assumed for ChaCha:
   that cuts the host mask time from about 58 ms to about 20 ms on 16 cores, still 6x the addition
   but below the network time. The story survives, weaker. Measure before building anything.
2. **Hypothetical hardware, model-only results.** Ambit is not a product; reviewers discount that.
   Ramulator-level commands and measured host numbers are the mitigation.
3. **Venue fit.** HPDC is a systems venue; a PuD-heavy paper reads like an architecture paper (MICRO,
   HPCA, ISCA). Frame it as an FL-server system problem: keeping up with the NIC, freeing cores and
   memory bandwidth, several concurrent FL tasks.

**Go/no-go check (1 day, before Step 19):** measure on this machine, in C, AES-128-CTR (AES-NI) and
ChaCha20 throughput per core for 1.5 GB of mask output, and the 16-bit integer add pass. Proceed if
the in-DRAM round (masks + adds) is at least about 5x faster, or uses clearly less energy, than a
host using the faster PRG with the same quantisation. Otherwise lead with energy and freed cores, or
move the PuD-heavy version to an architecture venue.

## 11. Go/no-go result: host mask cost measured (22 Dec 2026)

Program: `workloads/secagg_bench/maskbench.c` (C, OpenSSL EVP: AES-NI and AVX-512 code paths;
chunk-outer loop so the accumulator stays in cache; one update buffer per client so the add pass
streams from DRAM; self-check that the thread split gives the same result). Raw output:
`results/maskbench_local.txt`. Machine: this cloud container, Xeon @ 2.8 GHz, 4 vCPUs (likely 2
cores with hyper-threading), 22 GB/s memory: compute numbers are usable, memory numbers are not
(a server socket has about 20x the bandwidth). Run-to-run variation 20-40%.

**Measured, per core, ResNet-18, K = 32 (1.5 GB of mask output):**
| PRG | raw keystream | unmask (expand + subtract), 1 thread |
|---|---|---|
| AES-128-CTR (AES-NI) | 0.59-0.72 cycles/byte | 0.36-0.41 core-s |
| ChaCha20 (AVX-512) | 0.74-1.14 cycles/byte | 0.47-0.98 core-s |
My earlier assumption (1.5 cycles/byte, 58 ms on 16 cores) was about 2x too pessimistic.

**Projected server round** (2.4 GHz cores, scaling the 1-thread AES number, adds at the DDR5 peak):
| | masks | adds | round |
|---|---|---|---|
| Host, 16 cores, AES | 26-30 ms | 3.3 ms | about 30-33 ms |
| Host, 64 cores, AES | 6.6-7.5 ms | 3.3 ms | about 10-11 ms |
| In DRAM (estimate, ChaCha8, no power limit) | 1.5 ms | 0.4 ms | about 1.9 ms (perhaps 3-4 ms with tFAW) |

**Reading.**
- Masks are 8-9x the addition on a 16-core host and 2x on a 64-core host: the premise holds
  (mask regeneration, not addition, dominates the SecAgg server), but less strongly than assumed.
- In DRAM vs host: about 8-17x vs 16 cores, about 3-6x vs 64 cores, before the power limit is
  modelled. The 5x threshold passes against a 16-core host and is borderline against 64 cores.
- On a 16-core host, mask work alone (26-30 ms) is about the network time per round (30 ms at
  400 Gb/s, 12 ms with a 13-bit modulus): the host keeps up only by keeping all 16 cores busy.
- Fairness note: in DRAM must use an ARX PRG (ChaCha8), since AES S-boxes do not map to PuD. If the
  protocol fixes ChaCha8, the host also uses ChaCha8 (about 2.5x cheaper than ChaCha20, so close to
  the AES numbers above). Measure ChaCha8 on the host in Step 22 (OpenSSL has no ChaCha8; needs our
  own vectorised C).

**Decision left to the user:** proceed with speed vs a 16-core host plus freed cores and energy as
the lead, or treat the in-DRAM gain as energy and freed cores only. Re-run on a real server
(`make run` in `workloads/secagg_bench`) before using these numbers in the paper.

## 12. Go/no-go on the user's server: AMD EPYC 7473X (22 Dec 2026)

Raw output: `results/maskbench_epyc.txt` (2 sockets x 24 cores x 2 SMT, OpenSSL 1.1.1, all runs
PASSED). Clock given as 2.8 GHz (base); single-core boost is up to 3.7 GHz, so cycles/byte at the
real clock are about 30% higher than printed.

**Masks (ResNet-18, K = 32, 1.5 GB):**
| threads | AES-128-CTR | ChaCha20 |
|---|---|---|
| 1 | 210.7 ms (0.29 cycles/byte printed) | 448.2 ms (0.74) |
| 24 (one socket's worth) | 17.3 ms | 24.1 ms |
| 48 (all cores) | **13.1 ms** | 16.2 ms |
| 96 (SMT) | 15.1 ms | 17.7 ms |
ResNet-50, 48 threads: AES 23.0 ms, ChaCha20 36.6 ms.
- AES is about 2x faster per core than in the cloud container (Zen 3 AES units).
- Scaling is sublinear: 12x at 24 threads, 16x at 48; SMT does not help. A 48-core host does not
  reach my earlier 64-core projection (7 ms).

**Add pass: not valid yet.** 16-19 GB/s at any thread count, far below this server's memory
(16 channels of DDR4-3200, about 410 GB/s peak **[verify channel count]**). Likely cause: all buffers
are first touched by the main thread, so they sit on one NUMA node. Needs a NUMA-aware rerun (each
thread first-touches its own range). Until then use the peak bound: 1.5 GB / 410 GB/s = 3.7 ms.

**Decision numbers (in-DRAM still an estimate: about 1.9 ms, maybe 3-4 ms with the power limit):**
| host | masks + adds | in-DRAM advantage |
|---|---|---|
| 24 cores, AES | 17.3 + 3.7 = 21 ms | 5-11x |
| 48 cores, AES | 13.1 + 3.7 = 17 ms | 4-9x |
- Masks are 3.5-4.7x the addition on this host: mask regeneration dominates, as claimed.
- Cores needed to keep up with a 400 Gb/s NIC (30 ms of data per round): 0.41 core-s per round at
  24 threads = about 14 cores busy all the time, on masks alone; 7 cores at perfect single-core
  efficiency.
- The 5x threshold passes against one socket's worth of cores, borderline against the whole server.

**Addendum (NUMA diagnosis, 22 Dec 2026).** On the user's server the default run put 99.7% of the
pages on node 0 although threads are pinned and first-touch their own ranges, and 14 of 16 nodes had
6-7.5 GB free; the cause is not found (numa_balancing = 1 is a suspect). With `numactl
--interleave=all` the add pass rises from 19 to 55.6 GB/s (26.9 ms for 1.5 GB, 32-bit), still far
from the 410 GB/s peak (cross-socket traffic under interleaving is the likely limit). Decision: stop
debugging the host add pass; it is not the critical number. For the host baseline use the measured
masks plus the DRAM peak bound for the adds (3.7 ms), which favours the host; report the 55.6 GB/s
measurement as what this server achieved. Decision numbers of section 12 stand: in-DRAM advantage
about 5-11x vs 24 cores, 4-9x vs 48 cores, before the in-DRAM power limit is modelled.

## 13. Title options by lead (22 Dec 2026, not decided)
The working title names the mechanism and fits either lead:
- "PLANESUM: Placement-Free In-DRAM Secure Aggregation for Federated Learning" (current)
Lead = speed:
- "PLANESUM: Fast Secure Aggregation for Federated Learning Inside DRAM"
Lead = freed cores and energy:
- "PLANESUM: Offloading Secure Aggregation into DRAM to Keep FL Servers at Line Rate"
- "Freeing the Federated Learning Server: Secure Aggregation Inside DRAM"
Rules: no ALIGNAGG (double-blind); keep "secure aggregation", "federated learning" and "DRAM" for
search; decide after the Step 19 model gives the energy and power-limit numbers.

## 14. First model results (Steps 19b/19c, 22 Dec 2026)

Model: `workloads/pud/pud_model.c` (28 unit checks PASSED). Output: `results/pud_model_19c.txt`.
DDR5-4800, 1,536 banks, x4 DIMMs (65,536 lanes), K = 32, R = 32 unless stated.

**Finding 1: my earlier 1.5 ms estimate was wrong.** It spread the mask work of a group over all
banks. But a group's accumulator sits in one subarray, so with no spreading every client's mask work
for that group runs in one bank, one after another: ResNet-18 uses 179 of 1,536 banks, masks are 95%
of each bank's work, and the round takes 8.2 ms (ChaCha8; 18.4 ms with ChaCha20).

**Finding 2 (new design element, part of C5): mask work is location-free.** Updates must be added
where they arrive, but masks can be generated in any bank. Spreading a group's mask work over P banks
and copying the P - 1 partial sums home (RowClone-PSM) brings ResNet-18 to 3.39 ms with P = 4, where
the tFAW power limit binds (socket floor about 3.36 ms). Auto P = the smallest P within 5% of the
fastest; more banks only add copy energy.

| Round (K = 32, ChaCha8, auto P) | in DRAM | limit | host (measured masks + DRAM-peak adds) |
|---|---|---|---|
| MobileNetV2 | 1.72 ms (P = 9) | banks | - |
| ResNet-18 | 3.39 ms (P = 4) | tFAW | 17.3 + 3.7 = 21 ms (24 cores, AES); 14.5 + 3.7 = 18 ms (48 cores) |
| ResNet-50 | 7.66 ms (P = 2) | tFAW | 23.0 + 8.1 = 31 ms (48 cores, AES) |
| ResNet-18, R = 16 | 1.70 ms | tFAW | host with 16-bit: about half the host numbers above |
| ResNet-18, 1 dropout | 6.39 ms | tFAW | (pair masks of the dropped client: twice the PRG work) |

So: about 5-6x faster than the host for ResNet-18 and 4x for ResNet-50, power-limited, and well under
the network time (30 / 65 ms at 400 Gb/s): the DRAM keeps up with line rate using no CPU cores.

**Energy (DRAM ops only):** ResNet-18 full round 130 mJ (P = 4), 91 mJ without spreading. Host mask
work alone is 0.39-0.41 core-seconds; at roughly 10 W per core (TDP-based, **to measure**) that is
about 4 J, so in-DRAM is plausibly 30x lower. Lead option 2 (energy and freed cores) looks stronger
than speed.

**C1 experiment (aligned vs copies), ResNet-18, adds only:** aligned 0.44 ms / 4.9 mJ; misplaced
with PSM copies 1.66 ms / 417 mJ (3.8x time, 85x energy); with LISA copies 0.57 ms / 6.1 mJ (only
possible if the update landed in the right bank, which random placement does not give).

**Limits of these numbers:** analytic bounds, not a cycle simulation; tFAW counts commands
(w_tra = 1); x8 DIMMs double the groups (357), same time without spreading; refresh as a 7.6% tax.
