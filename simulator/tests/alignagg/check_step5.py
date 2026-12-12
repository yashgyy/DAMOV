#!/usr/bin/env python
"""Check the results of a run list produced by alignagg_configs.py.

usage (from simulator/): python tests/alignagg/check_step5.py config_files/<tag>/manifest.csv

Checks for every run:
  C1  the log exists and the measured region finished ("ROI end")
  C2  all designs and core counts give the same checksum for the same
      model, K and variant
  C3  ALIGNAGG (ndp_aa) runs print "affinity: OK"
  C4  NDP runs: client-major remote_vault_fraction > 0.85; ALIGNAGG within a
      tolerance of 1 - min(T, 32) / 32 (T < 32 cores must also serve vaults
      without a core; from 32 cores on it is ~0)
  C5  host runs count no vault accesses (fraction 0 or not reported)
Runs with Python 2.7 and 3.x.
"""
from __future__ import print_function

import csv
import os
import re
import sys

P = 32


def read(path):
    try:
        with open(path) as f:
            return f.read()
    except (IOError, OSError):
        return None


def remote_fraction(stats_text):
    if stats_text is None:
        return None
    m = re.search(r"^\s*ramulator\.remote_vault_fraction\s+([0-9.eE+-]+)", stats_text, re.M)
    return float(m.group(1)) if m else None


def expected_aa_fraction(cores):
    return 1.0 - min(cores, P) / float(P)


def tolerance(variant):
    return 0.10 if variant.startswith("sparse") else 0.05


def check(manifest, root="."):
    rows = list(csv.DictReader(open(manifest)))
    results, failures = [], []
    checksums = {}
    for r in rows:
        cores = int(r["cores"])
        base = os.path.join(root, r["stats"])
        log = read(base + ".log")
        frac = remote_fraction(read(base + ".ramulator.stats"))
        problems = []
        if log is None:
            problems.append("C1 no log")
        elif "ROI end" not in log:
            problems.append("C1 ROI not finished")
        cs = None
        if log is not None:
            m = re.search(r"checksum=([0-9.]+)", log)
            cs = m.group(1) if m else None
            if cs is None:
                problems.append("C2 no checksum")
            else:
                checksums.setdefault((r["model"], r["K"], r["variant"]), []).append((cs, r))
        if r["design"] == "ndp_aa" and (log is None or "affinity: OK" not in log):
            problems.append("C3 affinity not OK")
        if r["pim"] == "1":
            if frac is None:
                problems.append("C4 no remote_vault_fraction")
            elif r["design"] == "ndp_cm" and not frac > 0.85:
                problems.append("C4 client-major fraction %.4f <= 0.85" % frac)
            elif r["design"] == "ndp_aa":
                exp = expected_aa_fraction(cores)
                if abs(frac - exp) > tolerance(r["variant"]):
                    problems.append("C4 ALIGNAGG fraction %.4f, expected %.3f +- %.2f"
                                    % (frac, exp, tolerance(r["variant"])))
        elif frac not in (None, 0.0):
            problems.append("C5 host run counted vault accesses (%.4f)" % frac)
        results.append((r, frac, cs, problems))
    for key, lst in checksums.items():
        values = set(cs for cs, _ in lst)
        if len(values) > 1:
            failures.append("C2 checksums differ for %s K=%s %s: %s"
                            % (key[0], key[1], key[2], ", ".join(sorted(values))))
    for r, frac, cs, problems in results:
        for p in problems:
            failures.append("%s/%s/%s_K%s_%s: %s" % (r["design"], r["cores"], r["model"],
                                                      r["K"], r["variant"], p))
    return results, failures


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    if not argv:
        print(__doc__)
        return 2
    results, failures = check(argv[0], argv[1] if len(argv) > 1 else ".")
    print("%-10s %5s  %-28s %10s  %-16s %s" % ("design", "cores", "run", "remote", "checksum", "status"))
    for r, frac, cs, problems in results:
        name = "%s_K%s_%s" % (r["model"], r["K"], r["variant"])
        print("%-10s %5s  %-28s %10s  %-16s %s" % (
            r["design"], r["cores"], name, "-" if frac is None else "%.4f" % frac,
            cs or "-", "ok" if not problems else "FAIL"))
    print()
    for f in failures:
        print("FAIL  " + f)
    print("STEP 5 RUN CHECK PASSED" if not failures else "STEP 5 RUN CHECK FAILED")
    return 0 if not failures else 1


if __name__ == "__main__":
    sys.exit(main())
