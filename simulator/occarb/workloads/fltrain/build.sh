#!/bin/bash
# Build the FL training workloads. Run from anywhere:  bash occarb/workloads/fltrain/build.sh
# -O3 vectorises with SSE only (no -march/AVX: Pin 2.14 must be able to run the binary).
set -e
cd "$(dirname "$0")"
g++ -O3 -fopenmp -std=c++11 -Wall -I ../../../misc/hooks fltrain.cc -o fltrain
echo "BUILD OK: $(pwd)/fltrain"
