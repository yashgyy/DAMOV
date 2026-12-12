#!/usr/bin/env python
"""Generate DAMOV-SIM (ZSim) configuration files for the ALIGNAGG evaluation.

One config per (design, cores, model, K, variant). Written under
  simulator/config_files/<tag>/<design>/<cores>/<model>_K<K>_<variant>.cfg
with ZSim statistics going to
  simulator/zsim_stats/<tag>/<design>/<cores>/<model>_K<K>_<variant>.*
plus <tag>/runlist.txt (one config path per line) and <tag>/manifest.csv.

Designs (paper Section III):
  host       host OOO cores, no prefetcher, client-major layout
  host_pref  host OOO cores with L2 stream prefetcher, client-major layout
  ndp_cm     NDP cores, client-major layout
  ndp_aa     NDP cores, ALIGNAGG layout, work chosen by core id

Runs with Python 2.7 and 3.x. Usage (from simulator/):
  python scripts/alignagg_configs.py [options]      (see --help)
"""
from __future__ import print_function

import argparse
import csv
import os
import sys

SIM = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
REPO = os.path.dirname(SIM)

# Model sizes d: torchvision parameter counts. "tiny" is for smoke tests.
MODELS = {
    "tiny": 1000000,
    "mobilenetv2": 3504872,
    "resnet18": 11689512,
    "resnet50": 25557032,
}

# design -> (template, layout, affinity, is_pim)
DESIGNS = {
    "host":      ("template_host_ooo.cfg",          0, 0, False),
    "host_pref": ("template_host_prefetch_ooo.cfg", 0, 0, False),
    "ndp_cm":    ("template_pim_ooo.cfg",           0, 0, True),
    "ndp_aa":    ("template_pim_ooo.cfg",           1, 1, True),
}

# variant name -> (VARIANT argument, PARAM argument)
VARIANTS = {
    "dense":    (0, "0"),
    "fold2":    (1, "2"),
    "sparse1":  (2, "1"),
    "sparse10": (2, "10"),
}

P = 32           # vaults
BLOCK_W = 64     # floats per 256 B block


def padded_d(d):
    nblk = (d + BLOCK_W - 1) // BLOCK_W
    nblk = (nblk + P - 1) // P * P
    return nblk * BLOCK_W


def footprint_bytes(d, K, variant):
    """Bytes of update data + accumulator, as fedavg prints it (ALIGNAGG sparse
    adds at most one 256 B block of padding per bucket, ignored here)."""
    dp = padded_d(d)
    v, param = VARIANTS[variant]
    if v == 0:
        return (K + 1) * dp * 4
    if v == 1:
        S = min(max(int(param), 1), K)
        return (S + 1) * dp * 4
    m = int(float(param) / 100.0 * d + 0.5)
    m = min(max(m, 1), d)
    return K * m * 8 + dp * 4


def csv_list(s):
    return [x.strip() for x in s.split(",") if x.strip()]


def parse_args(argv):
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--tag", default="alignagg", help="output folder name (default alignagg)")
    ap.add_argument("--designs", default="host,host_pref,ndp_cm,ndp_aa")
    ap.add_argument("--cores", default="1,4,16,64")
    ap.add_argument("--models", default="mobilenetv2,resnet18,resnet50",
                    help="any of: " + ",".join(sorted(MODELS)))
    ap.add_argument("--clients", default="8,32,128", help="values of K")
    ap.add_argument("--variants", default="dense,sparse1,sparse10,fold2",
                    help="any of: " + ",".join(sorted(VARIANTS)))
    ap.add_argument("--host-mem", choices=["hmc", "ddr4"], default="hmc",
                    help="host memory: hmc (DAMOV default, same as NDP) or ddr4 (DDR4-2400)")
    ap.add_argument("--max-instrs", type=int, default=200000000000,
                    help="ZSim maxTotalInstrs and maxOffloadInstrs (default 2e11: never truncate)")
    ap.add_argument("--max-gb", type=float, default=0.0,
                    help="skip configurations whose footprint exceeds this many GB (0 = no limit)")
    ap.add_argument("--no-network-overhead", action="store_true",
                    help="do not enable the NDP remote-vault hop latency (sim.networkOverhead)")
    ap.add_argument("--root", default=SIM,
                    help="folder to write config_files/ and zsim_stats/ into (default: simulator/)")
    ap.add_argument("--repo-path", default=REPO,
                    help="path of the DAMOV repo where ZSim runs (use /DAMOV when generating "
                         "on the host for the container; default: this repo)")
    ap.add_argument("--fedavg", default=None,
                    help="path of the fedavg binary used in the commands "
                         "(default: <repo-path>/workloads/fedavg/fedavg)")
    a = ap.parse_args(argv)
    if a.fedavg is None:
        a.fedavg = a.repo_path.rstrip("/") + "/workloads/fedavg/fedavg"
    a.designs = csv_list(a.designs)
    a.cores = [int(c) for c in csv_list(a.cores)]
    a.models = csv_list(a.models)
    a.clients = [int(k) for k in csv_list(a.clients)]
    a.variants = csv_list(a.variants)
    for name, table in (("design", DESIGNS), ("model", MODELS), ("variant", VARIANTS)):
        for x in getattr(a, name + "s"):
            if x not in table:
                ap.error("unknown %s '%s' (choose from %s)" % (name, x, ",".join(sorted(table))))
    for c in a.cores:
        if c < 1 or (c > P and c % P != 0):
            ap.error("cores must be 1..%d or a multiple of %d (got %d)" % (P, P, c))
    return a


def render(template_text, design, cores, stats, command, args):
    """Fill one template and apply the ALIGNAGG settings."""
    _, _, _, is_pim = DESIGNS[design]
    out = []
    for line in template_text.splitlines(True):
        line = line.replace("NUMBER_CORES", str(cores))
        line = line.replace("STATS_PATH", stats)
        line = line.replace("COMMAND_STRING", '"' + command + '";')
        s = line.strip()
        if s.startswith("maxOffloadInstrs") or s.startswith("maxTotalInstrs"):
            key = s.split("=")[0].strip()
            indent = line[:len(line) - len(line.lstrip())]
            line = "%s%s = %dL;\n" % (indent, key, args.max_instrs)
        if is_pim and s.replace(" ", "").startswith("//networkOverhead"):
            indent = line[:len(line) - len(line.lstrip())]
            value = "false" if args.no_network_overhead else "true"
            line = "%snetworkOverhead = %s;\n" % (indent, value)
        if (not is_pim) and args.host_mem == "ddr4" and s.startswith("ramulatorConfig"):
            indent = line[:len(line) - len(line.lstrip())]
            line = '%sramulatorConfig = "ramulator-configs/DDR4-config.cfg";\n' % indent
        out.append(line)
    return "".join(out)


def generate(args):
    templates = {}
    for design in args.designs:
        tname = DESIGNS[design][0]
        with open(os.path.join(SIM, "templates", tname)) as f:
            templates[design] = f.read()

    base_cfg = os.path.join(args.root, "config_files", args.tag)
    rows, skipped = [], []
    for design in args.designs:
        _, layout, affinity, is_pim = DESIGNS[design]
        for cores in args.cores:
            cfg_dir = os.path.join(base_cfg, design, str(cores))
            stats_dir = os.path.join("zsim_stats", args.tag, design, str(cores))
            for model in args.models:
                d = MODELS[model]
                for K in args.clients:
                    for variant in args.variants:
                        fp = footprint_bytes(d, K, variant)
                        name = "%s_K%d_%s" % (model, K, variant)
                        if args.max_gb > 0 and fp > args.max_gb * 1e9:
                            skipped.append((design, cores, name, fp))
                            continue
                        vnum, param = VARIANTS[variant]
                        command = "%s %d %d %d %d %d %d %s" % (
                            args.fedavg, cores, layout, d, K, affinity, vnum, param)
                        stats = os.path.join(stats_dir, name)
                        cfg = os.path.join(cfg_dir, name + ".cfg")
                        rel_cfg = os.path.join("config_files", args.tag, design, str(cores),
                                               name + ".cfg")
                        text = render(templates[design], design, cores, stats, command, args)
                        for dd in (cfg_dir, os.path.join(args.root, stats_dir)):
                            if not os.path.isdir(dd):
                                os.makedirs(dd)
                        with open(cfg, "w") as f:
                            f.write(text)
                        rows.append({"design": design, "cores": cores, "model": model, "d": d,
                                     "K": K, "variant": variant, "layout": layout,
                                     "affinity": affinity, "pim": int(is_pim),
                                     "footprint_bytes": fp, "cfg": rel_cfg, "stats": stats,
                                     "command": command})
    if not os.path.isdir(base_cfg):
        os.makedirs(base_cfg)
    with open(os.path.join(base_cfg, "runlist.txt"), "w") as f:
        for r in rows:
            f.write(r["cfg"] + "\n")
    fields = ["design", "cores", "model", "d", "K", "variant", "layout", "affinity", "pim",
              "footprint_bytes", "cfg", "stats", "command"]
    with open(os.path.join(base_cfg, "manifest.csv"), "w") as f:
        w = csv.DictWriter(f, fieldnames=fields)
        w.writeheader()
        for r in rows:
            w.writerow(r)
    return rows, skipped, base_cfg


def main(argv=None):
    args = parse_args(sys.argv[1:] if argv is None else argv)
    rows, skipped, base = generate(args)
    print("wrote %d configs under %s" % (len(rows), base))
    print("run list: %s" % os.path.join(base, "runlist.txt"))
    print("manifest: %s" % os.path.join(base, "manifest.csv"))
    big = max([r["footprint_bytes"] for r in rows] or [0])
    print("largest footprint: %.2f GB" % (big / 1e9))
    for design, cores, name, fp in skipped:
        print("skipped (footprint %.2f GB > --max-gb): %s/%d/%s" % (fp / 1e9, design, cores, name))
    local_fedavg = os.path.join(REPO, "workloads", "fedavg", "fedavg")
    if not os.path.exists(local_fedavg):
        print("warning: %s does not exist yet (build it with make in workloads/fedavg)" % local_fedavg)
    print("commands use: %s" % args.fedavg)
    return 0


if __name__ == "__main__":
    sys.exit(main())
