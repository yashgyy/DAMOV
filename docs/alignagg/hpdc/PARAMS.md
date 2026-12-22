# Step 19a: parameters for the in-DRAM model, with sources (22 Dec 2026)

Status per row: **sourced** (read in a primary or datasheet-level source), **secondary** (a later paper
or summary quotes it), **derived** (computed here from sourced numbers; formula given), **assumed**
(no source yet; used with a sensitivity sweep). Nothing in the model may use a number not listed here.

## 1. DDR5-4800 device and system

| Parameter | Value | Status | Source |
|---|---|---|---|
| tCK | 0.416 ns | sourced | Transcend DDR5-4800 SO-DIMM datasheet, JEDEC speed-bin table [D1] |
| tRCD, tRP | 16 ns each | sourced | [D1] |
| tRAS (min) | 32 ns | sourced | [D1] |
| tRC | 48 ns | sourced | [D1] |
| tRRD_S (1 KB page) | 8 nCK = 3.33 ns | sourced / derived | [D1] |
| tFAW, 1 KB page | max(32 nCK, 13.312 ns) = 13.31 ns | sourced | [D1], [D2] |
| tFAW, 2 KB page | max(40 nCK, 16.640 ns) | secondary | [D2] |
| tREFI | 3.9 us (0-85 C) | secondary | [D2] |
| tRFC (16 Gb, normal refresh) | 295 ns | assumed (from memory) | verify in a vendor datasheet; refresh share = tRFC/tREFI = 7.6% |
| Banks per device (16 Gb, x4/x8) | 32 (8 bank groups x 4) | secondary | DDR5 SDRAM, Wikipedia [D3] |
| Page (row) size per device | x4: 1 KB, x8: 1 KB, x16: 2 KB | assumed (JEDEC) | check JESD79-5 copy [D4] |
| Sub-channel | 32 data bits (+ ECC); 2 independent sub-channels per DIMM | secondary | [D3] |
| Row width seen by PuD (one rank of one sub-channel) | x4 parts: 8 chips x 1 KB = 8 KB = 65,536 lanes; x8 parts: 4 x 1 KB = 4 KB = 32,768 lanes | derived | from page size and sub-channel width |
| Server socket | 12 channels x 2 sub-channels x 2 ranks x 32 banks = 1,536 banks | derived / assumed config | 2 ranks per DIMM, 1 DIMM per channel |
| Rows per subarray | 1,024 (sweep 512) | assumed | Ambit Sec. 2 ("512 or 1024") [A1] |

## 2. Processing-using-DRAM operations

| Parameter | Value | Status | Source |
|---|---|---|---|
| AAP latency | tRAS + 4 ns + tRP (split row decoder); DDR3-1600: 49 ns | sourced (rule and DDR3 value) | Ambit Sec. 5.3 [A1] |
| AAP latency, DDR5-4800 | 32 + 4 + 16 = 52 ns | derived | rule above |
| AP latency, DDR5-4800 | tRAS + tRP = 48 ns | derived | Ambit AP = ACTIVATE; PRECHARGE |
| Reserved rows per subarray | 8 B-group (T0-T3, DCC0/1 with their n-wordlines) + 2 C-group (all-0, all-1); 1,006 data rows of 1,024 | sourced | Ambit Sec. 5.1, Fig. 7 [A1] |
| n-bit addition | per bit 5 AAP + 3 AP (full adder in MAJ/NOT); total 8n + 2 | secondary | MIMDRAM quoting SIMDRAM [S1]; Proteus gives 8n + 1 [S2]; use 8n + 2 |
| 32-bit add, DDR5 | 32 x (5 x 52 + 3 x 48) = 12.9 us per subarray | derived | |
| Activations per bit of addition | 5 AAP x 2 + 3 AP x 1 = 13 ACT, of which 3 are triple-row | derived | |
| Bitwise op sequences | and/or 4 AAP; nand/nor 5 AAP; xor/xnor 5 AAP + 2 AP | sourced | Ambit Fig. 8 [A1] |
| Extra activation energy per additional raised wordline | +22% | sourced | Ambit Sec. 7 [A1] |
| TRA reliability | 0% failures at +-5% variation, 0.29% at +-10%, 6.01% at +-15% | sourced | Ambit Table 2 [A1] |

## 3. Data movement inside DRAM

| Parameter | Value | Status | Source |
|---|---|---|---|
| 4 KB copy over the memory channel (baseline) | 1,046 ns, 3.6 uJ | secondary | RowClone (MICRO 2013) as quoted [R1] |
| RowClone-FPM (same subarray), 4 KB | 11.6x faster, 74.4x less energy: 90 ns, 48 nJ | secondary / derived | [R1]; Ambit quotes 80 ns [A1] |
| RowClone-PSM (between banks), 4 KB | 1.9x faster, 3.2x less energy: 551 ns, 1.1 uJ | secondary / derived | [R1] |
| LISA (between subarrays of one bank) | 9x faster, 48x less energy than RowClone's inter-subarray copy; latency grows with hop count | secondary | LISA (HPCA 2016) summaries [L1]; read its tables before use |

## 4. Energy

| Parameter | Value | Status | Source |
|---|---|---|---|
| Ambit op energy (DDR3-1333, Rambus model) | and/or 3.2, nand/nor 4.0, xor/xnor 5.5 nJ/KB; DDR3 interface 93.7-137.9 nJ/KB | sourced | Ambit Table 3 [A1] |
| Energy per AAP/AP on an 8 KB row (DDR3) | 6.3-6.4 nJ (and: 25.6 nJ / 4 AAP; nand: 32 / 5; xor: 44 / 7) | derived | consistent across the three ops |
| Energy per AAP/AP, DDR5 | about 6.4 x (1.1 V / 1.5 V)^2 = 3.4 nJ | assumed (voltage scaling) | sweep 3.4-6.4 nJ |
| DRAM access energy, DDRx | 25 pJ/bit | sourced (used in the CAL letter) | Larimi et al. |
| Host CPU power | to measure or take from the CPU's TDP | assumed | Step 22 |

## 5. Consequences already visible (inputs to Step 19b)

1. **Power limit is binding.** Per rank, tFAW allows 4 ACT per 13.31 ns = 0.30 ACT/ns. One bank adding
   issues 13 ACT per 404 ns = 0.032 ACT/ns. So at most about 9 of a rank's 32 banks can add at once
   (more if triple-row activations count heavier). Socket-wide: 48 rank-sub-channels x 9 = about 430
   banks busy, not 1,536. ResNet-18 needs 179 lane groups (65,536 lanes): fits; ResNet-50 (390) and
   mask regeneration (thousands of row-words) are power-limited. The model must schedule by tFAW.
2. **Chip width matters.** x8 DIMMs halve the lanes per row (32,768), doubling the row operations.
   Server RDIMMs are often x4; model both.
3. **AAP on DDR5 is 52 ns**, so the earlier 49 ns estimate stands.
4. **Aligned vs copy experiment:** a misplaced 4 KB row costs 551 ns (PSM) or about 90-120 ns (LISA,
   hop-dependent) to fix, vs 0 with C1; per round that is every row of every update.
5. **Refresh** takes about 7.6% of each bank's time (if tRFC = 295 ns is right).

## Sources
- [A1] Seshadri et al., Ambit, MICRO 2017, doi 10.1145/3123939.3124544 (user's PDF).
- [D1] Transcend DDR5-4800 SO-DIMM datasheet: https://docs.rs-online.com/cc89/A700000012185191.pdf
- [D2] DRAM row buffers, tFAW and refresh summary: https://hivebook.wiki/wiki/dram-row-buffers-and-bank-conflicts-activate-rate-tfaw-and-refresh (secondary)
- [D3] DDR5 SDRAM, Wikipedia: https://en.wikipedia.org/wiki/DDR5_SDRAM
- [D4] JESD79-5 (community copy): https://raw.githubusercontent.com/RAMGuide/TheRamGuide-WIP-/main/DDR5%20Spec%20JESD79-5.pdf
- [S1] MIMDRAM, arXiv 2402.19080 (quotes SIMDRAM: 5 AAP + 3 AP per bit, 8n + 2).
- [S2] Proteus, arXiv 2501.17466 (gives 8N + 1 for SIMDRAM addition).
- [S3] SIMDRAM, arXiv 2105.12839 (to read for the exact command sequence).
- [R1] RowClone, MICRO 2013: https://users.ece.cmu.edu/~omutlu/pub/rowclone_micro13.pdf
- [L1] LISA, HPCA 2016: https://arxiv.org/pdf/1805.03184

## Still to verify before results go in the paper
tRFC for 16/32 Gb DDR5; DDR5 page size per width in JESD79-5; SIMDRAM's exact sequence (8n + 1 or
8n + 2) and its scratch rows; LISA latency in ns; whether tFAW should weight triple-row activations
more (Ambit's +22% energy suggests a power-based weight).
