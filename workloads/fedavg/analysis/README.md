# Native analyses for the ESL letter (no simulator)

- `skew.c`: per-unit load imbalance of ALIGNAGG sparse buckets under skewed top-k
  (ResNet-18 tensor sizes, K = 32, 1%). Build and run: `gcc -O2 -o skew skew.c -lm && ./skew`.
  Result: max/mean over the 64 buckets 1.010 (uniform), 1.029 (small layers denser),
  1.015 (90% in 3 hot layers), 1.032 (runs of 16 indices).
- `bucket_cost.c`: instructions of receive-path bucketing (client-major list -> ALIGNAGG
  buckets) vs the aggregation kernel. Build from this folder's parent:
  `gcc -O3 -fopenmp -march=x86-64 -I. -I../../simulator/misc/hooks -o bucket_cost analysis/bucket_cost.c -lm`,
  then `OMP_NUM_THREADS=1 valgrind --tool=callgrind --toggle-collect=bucketize --toggle-collect=bucketize64 --toggle-collect=agg_cm --toggle-collect=agg_aa ./bucket_cost 3504872 32 10`.
  Result (per pair): generic bucketing 46, T = 64 specialized 34, aggregation 9.0 (client-major)
  and 9.7 (ALIGNAGG) instructions.
