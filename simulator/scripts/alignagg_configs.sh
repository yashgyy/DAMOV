#!/bin/bash
# Generate DAMOV-SIM (ZSim) configuration files for the ALIGNAGG evaluation.
# Needs only bash, sed and awk (no Python).
#
# One config per (design, cores, model, K, variant), written to
#   <root>/config_files/<tag>/<design>/<cores>/<model>_K<K>_<variant>.cfg
# with ZSim statistics going to (relative to simulator/, where ZSim runs)
#   zsim_stats/<tag>/<design>/<cores>/<model>_K<K>_<variant>.*
# plus config_files/<tag>/runlist.txt (one config path per line, relative to
# simulator/) and config_files/<tag>/manifest.csv.
#
# Designs (paper Section III):
#   host       host OOO cores, no prefetcher, client-major layout
#   host_pref  host OOO cores with L2 stream prefetcher, client-major layout
#   ndp_cm     NDP cores, client-major layout
#   ndp_aa     NDP cores, ALIGNAGG layout, work chosen by core id
#   ndp_cm_io, ndp_aa_io   as ndp_cm, ndp_aa with in-order NDP cores (template_pim_inorder.cfg)
#   ndp_cmv    NDP cores, client-major buffers walked by vault (layout 2; dense only; review baseline)
#   ndp_cmo    as ndp_cmv, client stride an odd number of 8 KB slots (layout 3; dense only)
#
# usage (from simulator/): bash scripts/alignagg_configs.sh [options]
#   --tag NAME            output folder name (default alignagg)
#   --designs LIST        default host,host_pref,ndp_cm,ndp_aa
#   --cores LIST          default 1,4,16,64 (1..32 or multiples of 32)
#   --models LIST         tiny,mobilenetv2,resnet18,resnet50 (default: the last three)
#   --clients LIST        values of K (default 8,32,128)
#   --variants LIST       dense,fold2,sparse1,sparse10 (default: all four)
#   --host-mem ddr4|hmc   host memory (default ddr4 = DDR4-2400, paper Table I; hmc = DAMOV's host template)
#   --max-instrs N        ZSim maxTotalInstrs and maxOffloadInstrs (default 200000000000)
#   --max-gb N            skip configs whose footprint exceeds N GB (default 0 = no limit)
#   --no-network-overhead do not enable the NDP remote-vault hop latency
#   --root DIR            where config_files/ and zsim_stats/ go (default: simulator/)
#   --repo-path DIR       path of the DAMOV repo where ZSim runs (default: this repo)
#   --fedavg PATH         fedavg binary in the commands (default <repo-path>/workloads/fedavg/fedavg)
set -u

SIM="$(cd "$(dirname "$0")/.." && pwd)"
REPO="$(dirname "$SIM")"
P=32
BLOCK_W=64

die() { echo "alignagg_configs: $*" >&2; exit 2; }

model_d() {     # torchvision parameter counts; tiny is for smoke tests
    case "$1" in
        tiny) echo 1000000 ;; mobilenetv2) echo 3504872 ;;
        resnet18) echo 11689512 ;; resnet50) echo 25557032 ;; *) return 1 ;;
    esac
}
design_info() { # template layout affinity pim
    case "$1" in
        host)      echo "template_host_ooo.cfg 0 0 0" ;;
        host_pref) echo "template_host_prefetch_ooo.cfg 0 0 0" ;;
        ndp_cm)    echo "template_pim_ooo.cfg 0 0 1" ;;
        ndp_aa)    echo "template_pim_ooo.cfg 1 1 1" ;;
        ndp_cm_io) echo "template_pim_inorder.cfg 0 0 1" ;;
        ndp_aa_io) echo "template_pim_inorder.cfg 1 1 1" ;;
        ndp_cmv)   echo "template_pim_ooo.cfg 2 1 1" ;;
        ndp_cmo)   echo "template_pim_ooo.cfg 3 1 1" ;;
        *) return 1 ;;
    esac
}
variant_info() { # VARIANT PARAM
    case "$1" in
        dense) echo "0 0" ;; fold2) echo "1 2" ;; sparse1) echo "2 1" ;; sparse10) echo "2 10" ;;
        *) return 1 ;;
    esac
}

padded_d() {
    local nblk=$(( ($1 + BLOCK_W - 1) / BLOCK_W ))
    nblk=$(( (nblk + P - 1) / P * P ))
    echo $(( nblk * BLOCK_W ))
}

# Bytes of update data + accumulator, as fedavg prints it (ALIGNAGG sparse adds
# at most one 256 B block of padding per bucket, ignored here).
footprint_bytes() {  # d K variant
    local d=$1 K=$2 dp v param S m
    dp=$(padded_d "$d")
    read -r v param <<< "$(variant_info "$3")"
    if [ "$v" = 0 ]; then echo $(( (K + 1) * dp * 4 )); return; fi
    if [ "$v" = 1 ]; then
        S=$param; [ "$S" -lt 1 ] && S=1; [ "$S" -gt "$K" ] && S=$K
        echo $(( (S + 1) * dp * 4 )); return
    fi
    m=$(( (param * d * 2 + 100) / 200 ))      # round(param/100 * d)
    [ "$m" -lt 1 ] && m=1; [ "$m" -gt "$d" ] && m=$d
    echo $(( K * m * 8 + dp * 4 ))
}

# --- options ---------------------------------------------------------------
TAG=alignagg; DESIGNS=host,host_pref,ndp_cm,ndp_aa; CORES=1,4,16,64
MODELS=mobilenetv2,resnet18,resnet50; CLIENTS=8,32,128; VARIANTS=dense,sparse1,sparse10,fold2
HOST_MEM=ddr4; MAX_INSTRS=200000000000; MAX_GB=0; NETWORK=true
ROOT="$SIM"; REPO_PATH="$REPO"; FEDAVG=""
while [ $# -gt 0 ]; do
    case "$1" in
        --tag) TAG="$2"; shift ;;
        --designs) DESIGNS="$2"; shift ;;
        --cores) CORES="$2"; shift ;;
        --models) MODELS="$2"; shift ;;
        --clients) CLIENTS="$2"; shift ;;
        --variants) VARIANTS="$2"; shift ;;
        --host-mem) HOST_MEM="$2"; shift ;;
        --max-instrs) MAX_INSTRS="$2"; shift ;;
        --max-gb) MAX_GB="$2"; shift ;;
        --no-network-overhead) NETWORK=false ;;
        --root) ROOT="$2"; shift ;;
        --repo-path) REPO_PATH="$2"; shift ;;
        --fedavg) FEDAVG="$2"; shift ;;
        -h|--help) sed -n '2,32p' "$0"; exit 0 ;;
        *) die "unknown option $1 (see --help)" ;;
    esac
    shift || die "missing value"
done
[ -z "$FEDAVG" ] && FEDAVG="${REPO_PATH%/}/workloads/fedavg/fedavg"
case "$HOST_MEM" in hmc|ddr4) ;; *) die "--host-mem must be ddr4 or hmc" ;; esac
case "$MAX_INSTRS" in ''|*[!0-9]*) die "--max-instrs must be a number" ;; esac
awk -v x="$MAX_GB" 'BEGIN{exit !(x ~ /^[0-9]+(\.[0-9]*)?$/)}' || die "--max-gb must be a number"

IFS=, read -r -a D_LIST <<< "$DESIGNS"
IFS=, read -r -a C_LIST <<< "$CORES"
IFS=, read -r -a M_LIST <<< "$MODELS"
IFS=, read -r -a K_LIST <<< "$CLIENTS"
IFS=, read -r -a V_LIST <<< "$VARIANTS"
for x in "${D_LIST[@]}"; do design_info "$x" >/dev/null || die "unknown design '$x' (choose from host,host_pref,ndp_cm,ndp_aa,ndp_cm_io,ndp_aa_io,ndp_cmv,ndp_cmo)"; done
for x in "${D_LIST[@]}"; do [ "$x" != ndp_cmv ] && [ "$x" != ndp_cmo ] && continue
    for v in "${V_LIST[@]}"; do [ "$v" = dense ] || die "$x supports only --variants dense"; done; done
for x in "${M_LIST[@]}"; do model_d "$x" >/dev/null || die "unknown model '$x' (choose from mobilenetv2,resnet18,resnet50,tiny)"; done
for x in "${V_LIST[@]}"; do variant_info "$x" >/dev/null || die "unknown variant '$x' (choose from dense,fold2,sparse1,sparse10)"; done
for x in "${K_LIST[@]}"; do case "$x" in ''|*[!0-9]*|0) die "bad K '$x'" ;; esac; done
for c in "${C_LIST[@]}"; do
    case "$c" in ''|*[!0-9]*) die "bad core count '$c'" ;; esac
    if [ "$c" -lt 1 ] || { [ "$c" -gt $P ] && [ $((c % P)) -ne 0 ]; }; then
        die "cores must be 1..$P or a multiple of $P (got $c)"
    fi
done

# Fill one template and apply the ALIGNAGG settings.
render() {  # template cores stats command pim
    sed -e "s|NUMBER_CORES|$2|g" \
        -e "s|STATS_PATH|$3|g" \
        -e "s|COMMAND_STRING|\"$4\";|g" "$SIM/templates/$1" |
    awk -v instrs="$MAX_INSTRS" -v pim="$5" -v net="$NETWORK" -v mem="$HOST_MEM" '
        { line = $0; match(line, /^[ \t]*/); ind = substr(line, 1, RLENGTH); s = substr(line, RLENGTH + 1) }
        s ~ /^maxOffloadInstrs/ { print ind "maxOffloadInstrs = " instrs "L;"; next }
        s ~ /^maxTotalInstrs/   { print ind "maxTotalInstrs = " instrs "L;"; next }
        pim == 1 && s ~ /^\/\/[ \t]*networkOverhead/ { print ind "networkOverhead = " net ";"; next }
        pim == 0 && mem == "ddr4" && s ~ /^ramulatorConfig/ {
            print ind "ramulatorConfig = \"ramulator-configs/DDR4-config.cfg\";"; next }
        { print line }'
}

BASE="$ROOT/config_files/$TAG"
mkdir -p "$BASE" || die "cannot create $BASE"
RUNLIST="$BASE/runlist.txt"; MANIFEST="$BASE/manifest.csv"
echo "design,cores,model,d,K,variant,layout,affinity,pim,footprint_bytes,cfg,stats,command" > "$MANIFEST"
: > "$RUNLIST"
n=0; big=0; SKIPPED=()
for design in "${D_LIST[@]}"; do
    read -r tmpl layout affinity pim <<< "$(design_info "$design")"
    for cores in "${C_LIST[@]}"; do
        rel_dir="config_files/$TAG/$design/$cores"
        stats_dir="zsim_stats/$TAG/$design/$cores"
        mkdir -p "$ROOT/$rel_dir" "$ROOT/$stats_dir"
        for model in "${M_LIST[@]}"; do
            d=$(model_d "$model")
            for K in "${K_LIST[@]}"; do
                for variant in "${V_LIST[@]}"; do
                    fp=$(footprint_bytes "$d" "$K" "$variant")
                    name="${model}_K${K}_${variant}"
                    if awk -v fp="$fp" -v g="$MAX_GB" 'BEGIN{exit !(g > 0 && fp > g * 1e9)}'; then
                        SKIPPED+=("$(awk -v fp="$fp" 'BEGIN{printf "%.2f", fp/1e9}') GB: $design/$cores/$name")
                        continue
                    fi
                    read -r vnum param <<< "$(variant_info "$variant")"
                    command="$FEDAVG $cores $layout $d $K $affinity $vnum $param"
                    stats="$stats_dir/$name"
                    cfg="$rel_dir/$name.cfg"
                    render "$tmpl" "$cores" "$stats" "$command" "$pim" > "$ROOT/$cfg"
                    echo "$cfg" >> "$RUNLIST"
                    echo "$design,$cores,$model,$d,$K,$variant,$layout,$affinity,$pim,$fp,$cfg,$stats,$command" >> "$MANIFEST"
                    n=$((n + 1)); [ "$fp" -gt "$big" ] && big=$fp
                done
            done
        done
    done
done

echo "wrote $n configs under $BASE"
echo "run list: $RUNLIST"
echo "manifest: $MANIFEST"
awk -v b="$big" 'BEGIN{printf "largest footprint: %.2f GB\n", b/1e9}'
if [ ${#SKIPPED[@]} -gt 0 ]; then
    for s in "${SKIPPED[@]}"; do echo "skipped (footprint > --max-gb): $s"; done
fi
[ -e "$REPO/workloads/fedavg/fedavg" ] || \
    echo "warning: $REPO/workloads/fedavg/fedavg does not exist yet (build it with make in workloads/fedavg)"
echo "commands use: $FEDAVG"
exit 0
