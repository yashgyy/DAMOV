#!/usr/bin/env python
"""Unit tests for Step 5: the config generator and the result checker.

usage (from simulator/): python tests/alignagg/test_step5_configs.py
Runs with Python 2.7 and 3.x; writes only into a temporary folder.
"""
from __future__ import print_function

import csv
import os
import re
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SIM = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(SIM, "scripts"))
sys.path.insert(0, HERE)
import alignagg_configs as gen   # noqa: E402
import check_step5 as chk        # noqa: E402

PASS = [0]
FAIL = [0]


def CHECK(cond, msg):
    if cond:
        PASS[0] += 1
    else:
        FAIL[0] += 1
        print("  FAIL: " + msg)


class Quiet(object):
    """Silence stdout and stderr (generator messages, expected argparse errors)."""
    def __enter__(self):
        self.saved = sys.stdout, sys.stderr
        sys.stdout = sys.stderr = open(os.devnull, "w")
    def __exit__(self, *exc):
        sys.stdout.close()
        sys.stdout, sys.stderr = self.saved


def run_gen(tmp, extra):
    args = ["--root", tmp, "--fedavg", "/x/fedavg", "--tag", "t"] + extra
    with Quiet():
        gen.main(args)
    rows = list(csv.DictReader(open(os.path.join(tmp, "config_files", "t", "manifest.csv"))))
    ROOT[0] = tmp
    return rows


ROOT = [None]   # folder the configs were generated into (paths in the manifest are relative)


def cfg_text(r):
    return open(os.path.join(ROOT[0], r["cfg"])).read()


def test_full_matrix(tmp):
    print("T1 full default matrix")
    rows = run_gen(tmp, [])
    CHECK(len(rows) == 4 * 4 * 3 * 3 * 4, "expected 576 configs, got %d" % len(rows))
    runlist = open(os.path.join(tmp, "config_files", "t", "runlist.txt")).read().split()
    CHECK(runlist == [r["cfg"] for r in rows], "runlist does not list the configs in manifest order")
    CHECK(len(set(r["stats"] for r in rows)) == len(rows), "stats paths are not unique")
    CHECK(len(set(r["cfg"] for r in rows)) == len(rows), "config paths are not unique")
    CHECK(all(os.path.isdir(os.path.join(tmp, os.path.dirname(r["stats"]))) for r in rows),
          "stats folders not created")
    return rows


def test_placeholders_and_settings(rows):
    print("T2 placeholders filled, per-design settings")
    bad = []
    for r in rows:
        t = cfg_text(r)
        for ph in ("NUMBER_CORES", "STATS_PATH", "COMMAND_STRING", "THREADS", "PIM_ROOT"):
            if ph in t:
                bad.append("%s: %s left" % (r["cfg"], ph))
        cores = re.findall(r"^\s*cores = (\d+);", t, re.M)
        if not cores or any(int(c) != int(r["cores"]) for c in cores):
            bad.append("%s: cores %s" % (r["cfg"], cores))
        caches = re.findall(r"^\s*caches = (\d+);", t, re.M)
        if str(r["cores"]) not in caches:
            bad.append("%s: per-core caches not set" % r["cfg"])
        pim = re.search(r"pimMode = (\w+);", t).group(1)
        if pim != ("true" if r["pim"] == "1" else "false"):
            bad.append("%s: pimMode %s" % (r["cfg"], pim))
        no = re.search(r"^\s*networkOverhead = (\w+);", t, re.M)
        if r["pim"] == "1" and (not no or no.group(1) != "true"):
            bad.append("%s: networkOverhead not enabled" % r["cfg"])
        if r["pim"] == "0" and no:
            bad.append("%s: networkOverhead set on host" % r["cfg"])
        if ("l2prefetcher" in t) != (r["design"] == "host_pref"):
            bad.append("%s: prefetcher presence wrong" % r["cfg"])
        for key in ("maxTotalInstrs", "maxOffloadInstrs"):
            m = re.search(key + r" = (\d+)L;", t)
            if not m or int(m.group(1)) != 200000000000:
                bad.append("%s: %s not raised" % (r["cfg"], key))
        if 'stats = "%s";' % r["stats"] not in t:
            bad.append("%s: stats path not in config" % r["cfg"])
        if t.count("{") != t.count("}"):
            bad.append("%s: unbalanced braces" % r["cfg"])
        if 'ramulator-configs/HMC-config.cfg' not in t:
            bad.append("%s: memory config not HMC" % r["cfg"])
    for b in bad[:5]:
        print("   " + b)
    CHECK(not bad, "%d config problems" % len(bad))


def test_commands(rows):
    print("T3 command line per design")
    expect = {"host": (0, 0), "host_pref": (0, 0), "ndp_cm": (0, 0), "ndp_aa": (1, 1)}
    vmap = {"dense": ("0", "0"), "fold2": ("1", "2"), "sparse1": ("2", "1"), "sparse10": ("2", "10")}
    bad = 0
    for r in rows:
        t = cfg_text(r)
        cmd = re.search(r'command = "(.*)";', t).group(1)
        parts = cmd.split()
        want = ["/x/fedavg", r["cores"], str(expect[r["design"]][0]), str(gen.MODELS[r["model"]]),
                r["K"], str(expect[r["design"]][1])] + list(vmap[r["variant"]])
        if parts != want or cmd != r["command"]:
            bad += 1
            if bad <= 3:
                print("   %s: %s, expected %s" % (r["cfg"], parts, want))
    CHECK(bad == 0, "%d wrong command lines" % bad)


def test_footprint():
    print("T4 footprint estimate matches fedavg's formula")
    d = 11689512
    dp = gen.padded_d(d)
    CHECK(dp % (32 * 64) == 0 and dp >= d, "padding")
    CHECK(gen.footprint_bytes(d, 32, "dense") == 33 * dp * 4, "dense footprint")
    CHECK(gen.footprint_bytes(d, 128, "fold2") == 3 * dp * 4, "fold footprint")
    m = int(0.01 * d + 0.5)
    CHECK(gen.footprint_bytes(d, 8, "sparse1") == 8 * m * 8 + dp * 4, "sparse footprint")
    CHECK(gen.footprint_bytes(1000000, 8, "dense") == 36052992, "dense d=1M K=8 equals fedavg's printed 36052992")


def test_options(tmp):
    print("T5 options: ddr4 host, no network overhead, max-gb, subset")
    rows = run_gen(tmp, ["--host-mem", "ddr4", "--no-network-overhead", "--designs", "host,ndp_aa",
                         "--cores", "4", "--models", "tiny", "--clients", "8", "--variants", "dense"])
    CHECK(len(rows) == 2, "expected 2 configs, got %d" % len(rows))
    for r in rows:
        t = cfg_text(r)
        mem = re.search(r'ramulatorConfig = "(.*)";', t).group(1)
        want = "ramulator-configs/DDR4-config.cfg" if r["pim"] == "0" else "ramulator-configs/HMC-config.cfg"
        CHECK(mem == want, "%s: memory %s, expected %s" % (r["design"], mem, want))
        if r["pim"] == "1":
            CHECK(re.search(r"^\s*networkOverhead = false;", t, re.M) is not None,
                  "--no-network-overhead not applied")
    rows = run_gen(tmp, ["--models", "resnet50", "--clients", "8,128", "--variants", "dense",
                         "--designs", "ndp_aa", "--cores", "32", "--max-gb", "4"])
    CHECK([r["K"] for r in rows] == ["8"], "max-gb should keep K=8 (0.9 GB) and skip K=128 (13 GB)")
    # generating on the host for the container: paths relative, command uses the container repo
    with Quiet():
        gen.main(["--root", tmp, "--tag", "h", "--repo-path", "/DAMOV", "--designs", "ndp_aa",
                  "--cores", "4", "--models", "tiny", "--clients", "8", "--variants", "dense"])
    hrows = list(csv.DictReader(open(os.path.join(tmp, "config_files", "h", "manifest.csv"))))
    hlist = open(os.path.join(tmp, "config_files", "h", "runlist.txt")).read().split()
    CHECK(hlist == ["config_files/h/ndp_aa/4/tiny_K8_dense.cfg"],
          "run list paths must be relative to simulator/, got %s" % hlist)
    CHECK(hrows[0]["command"].startswith("/DAMOV/workloads/fedavg/fedavg 4 1 "),
          "--repo-path not used in the command: %s" % hrows[0]["command"])
    htext = open(os.path.join(tmp, hlist[0])).read()
    CHECK(tmp not in htext, "config contains a host path")
    for bad_args, what in ((["--cores", "48"], "48 cores"), (["--models", "vgg"], "unknown model")):
        try:
            with Quiet():
                gen.parse_args(bad_args)
            CHECK(False, what + " accepted")
        except SystemExit:
            CHECK(True, "")


def write_fake_run(tmp, r, checksum, frac, affinity="OK", roi=True):
    base = os.path.join(tmp, r["stats"])
    with open(base + ".log", "w") as f:
        f.write("[HOOKS] ROI begin\n")
        if roi:
            f.write("[HOOKS] ROI end\n")
        if r["design"] == "ndp_aa":
            f.write("affinity: %s (migrated=0)\n" % affinity)
        f.write("checksum=%s time=1.0 ms\n" % checksum)
    if frac is None:
        if os.path.exists(base + ".ramulator.stats"):
            os.remove(base + ".ramulator.stats")
    else:
        with open(base + ".ramulator.stats", "w") as f:
            f.write("         ramulator.remote_vault_fraction            %.6f   # x\n" % frac)


def test_checker(tmp):
    print("T6 result checker")
    rows = run_gen(tmp, ["--models", "tiny", "--clients", "8", "--variants", "dense,sparse1",
                         "--cores", "4,32"])
    man = os.path.join(tmp, "config_files", "t", "manifest.csv")

    def scenario(mutate=None):
        for r in rows:
            cores = int(r["cores"])
            frac = {"host": 0.0, "host_pref": None, "ndp_cm": 0.968,
                    "ndp_aa": chk.expected_aa_fraction(cores) + 0.01}[r["design"]]
            kw = {"checksum": "499.5" if r["variant"] == "dense" else "4.99", "frac": frac}
            if mutate:
                mutate(r, kw)
            write_fake_run(tmp, r, **kw)
        return chk.check(man, tmp)[1]

    CHECK(scenario() == [], "correct runs reported failures: %s" % scenario()[:3])

    def aa_remote(r, kw):
        if r["design"] == "ndp_aa" and r["cores"] == "32" and r["variant"] == "dense":
            kw["frac"] = 0.5
    CHECK(any("C4 ALIGNAGG" in f for f in scenario(aa_remote)), "high ALIGNAGG fraction not reported")

    def cm_local(r, kw):
        if r["design"] == "ndp_cm":
            kw["frac"] = 0.3
    CHECK(any("C4 client-major" in f for f in scenario(cm_local)), "low client-major fraction not reported")

    def bad_checksum(r, kw):
        if r["design"] == "host" and r["variant"] == "dense":
            kw["checksum"] = "123.4"
    CHECK(any("C2 checksums differ" in f for f in scenario(bad_checksum)), "checksum mismatch not reported")

    def broken(r, kw):
        if r["design"] == "ndp_aa":
            kw["affinity"] = "BROKEN"
    CHECK(any("C3" in f for f in scenario(broken)), "affinity BROKEN not reported")

    def no_roi(r, kw):
        if r["design"] == "host_pref":
            kw["roi"] = False
    CHECK(any("C1" in f for f in scenario(no_roi)), "unfinished ROI not reported")

    def host_counts(r, kw):
        if r["design"] == "host":
            kw["frac"] = 0.4
    CHECK(any("C5" in f for f in scenario(host_counts)), "host vault counts not reported")

    def missing(r, kw):
        if r["design"] == "ndp_cm":
            kw["frac"] = None
    CHECK(any("C4 no remote" in f for f in scenario(missing)), "missing stats not reported")

    CHECK(abs(chk.expected_aa_fraction(4) - 0.875) < 1e-12 and chk.expected_aa_fraction(64) == 0.0,
          "expected ALIGNAGG fraction formula")


def main():
    tmp = tempfile.mkdtemp(prefix="alignagg_step5_")
    try:
        rows = test_full_matrix(tmp)
        test_placeholders_and_settings(rows)
        test_commands(rows)
        test_footprint()
        test_options(tempfile.mkdtemp(dir=tmp))
        test_checker(tempfile.mkdtemp(dir=tmp))
    finally:
        shutil.rmtree(tmp)
    print("\n%d checks passed, %d failed" % (PASS[0], FAIL[0]))
    print("STEP 5 TESTS PASSED" if FAIL[0] == 0 else "STEP 5 TESTS FAILED")
    return 0 if FAIL[0] == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
