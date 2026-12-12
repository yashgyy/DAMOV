#!/bin/bash
# Split a manifest (from alignagg_configs.sh) into two run lists, each ordered
# longest run first, so a sweep can run big-memory configs with fewer parallel
# jobs than the rest:
#   <dir>/runlist_big.txt    footprint > BIG_GB
#   <dir>/runlist_small.txt  the rest
#
# usage (from simulator/): bash scripts/alignagg_split.sh config_files/<tag>/manifest.csv [BIG_GB]
#   BIG_GB defaults to 4.
#
# Estimated work per run (only its order matters): dense d*K; fold 1.5*d*K;
# sparse K*d*p/100 + d; 1-core runs x3 (they are the slowest in the calibration).
set -u
MANIFEST="${1:?usage: bash scripts/alignagg_split.sh MANIFEST [BIG_GB]}"
BIG_GB="${2:-4}"
[ -f "$MANIFEST" ] || { echo "manifest not found: $MANIFEST"; exit 1; }
DIR="$(dirname "$MANIFEST")"

tr -d '\r' < "$MANIFEST" | awk -F, -v big="$BIG_GB" '
NR > 1 && $1 != "" {
    v = $6; w = $4 * $5
    if (v ~ /^sparse/) { p = (v == "sparse1") ? 1 : 10; w = $5 * $4 * p / 100 + $4 }
    else if (v == "fold2") w = 1.5 * w
    if ($2 == 1) w *= 3
    printf "%.0f %s %s\n", w, ($10 > big * 1e9 ? "big" : "small"), $11
}' | sort -k1,1nr > "$DIR/ranked.txt"

awk '$2 == "big"   {print $3}' "$DIR/ranked.txt" > "$DIR/runlist_big.txt"
awk '$2 == "small" {print $3}' "$DIR/ranked.txt" > "$DIR/runlist_small.txt"
echo "big   (> $BIG_GB GB): $(grep -c . "$DIR/runlist_big.txt") runs -> $DIR/runlist_big.txt"
echo "small:              $(grep -c . "$DIR/runlist_small.txt") runs -> $DIR/runlist_small.txt"
total=$(tr -d '\r' < "$MANIFEST" | awk -F, 'NR > 1 && $1 != ""' | wc -l)
[ "$(cat "$DIR/runlist_big.txt" "$DIR/runlist_small.txt" | grep -c .)" = "$total" ] || { echo "ERROR: lists do not cover the manifest"; exit 1; }
echo "longest first: $(head -n 1 "$DIR/runlist_big.txt" "$DIR/runlist_small.txt" | grep -v '^==' | grep . | tr '\n' ' ')"
