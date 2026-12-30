#!/bin/sh
# bench.sh - compare three ways to use the same tinyfs image: FUSE with the default
# settings, FUSE with all caches, and the kernel module.
#
#   VM_KERNEL=perf VM_NAME=tinyfs-bench VM_TIMEOUT=1500 \
#       docker/lab/run.sh 'sh src/07-tinyfs-kernel/bench.sh /work/out/tinyfs'
#   mkdir -p results/tinyfs && cp build/vm/tinyfs-bench/tinyfs/* results/tinyfs/
#
# Raw fio output goes to CONFIG-JOB-RUN.json and the metadata test to CONFIG-meta-RUN.json;
# system.json describes the machine. RUNS, SIZE_MB, and FILES change the amount of work.
# SPDX-License-Identifier: GPL-2.0-only
set -eu
out=${1:-/work/out/tinyfs}
disk=${DISK:-/dev/vda} mnt=/mnt/bench
runs=${RUNS:-5} size=${SIZE_MB:-256} files=${FILES:-4000}
src=$(cd "$(dirname "$0")/.." && pwd)
kdir=/lib/modules/$(uname -r)/build
[ -d "$kdir" ] || kdir=/opt/kernel/perf/build
mkdir -p "$out" "$mnt"
make -s -C "$src/04-tinyfs-common"
make -s -C "$src/05-tinyfs-fuse"
make -s -C "$src/07-tinyfs-kernel/step4" KDIR="$kdir" > /tmp/bench.build
insmod "$src/07-tinyfs-kernel/step4/tinyfs.ko"
modprobe fuse 2> /dev/null || true

format() { "$src/04-tinyfs-common/mkfs.tinyfs" -q -s 1G -N 65536 "$disk"; }
start() {
    case $1 in
    fuse-default) "$src/05-tinyfs-fuse/tinyfs-fuse" "$disk" "$mnt" ;;
    fuse-cache) "$src/05-tinyfs-fuse/tinyfs-fuse" "$disk" "$mnt" -o timeout=3600,keep_cache,writeback ;;
    kernel) mount -t tinyfs "$disk" "$mnt" ;;
    esac
}
stop() {
    umount "$mnt"
    while pgrep -x tinyfs-fuse > /dev/null; do sleep 0.1; done
    python3 "$src/04-tinyfs-common/tinyfsck.py" -q --strict "$disk"
}
# A new mount: the FUSE server keeps its metadata mapped, and drop_caches skips mapped pages.
cold() { stop; echo 3 > /proc/sys/vm/drop_caches; start "$1"; }
job() {                                 # job CONFIG NAME RUN [fio options]
    _file=$out/$1-$2-$3.json _name=$2; shift 3
    fio --name="$_name" --filename="$mnt/data" --size="${size}M" --ioengine=psync \
        --invalidate=0 --output-format=json --output="$_file" "$@"      # keep the page cache
}

python3 - "$out/system.json" "$disk" "$runs" "$size" "$files" <<'PY'
import json, os, platform, re, subprocess, sys, time
def text(path):
    try:
        with open(path) as f: return f.read().strip()
    except OSError: return None
cpu = [l.split(":")[1].strip() for l in open("/proc/cpuinfo") if l.startswith("model name")]
mem = [l.split()[1] for l in open("/proc/meminfo") if l.startswith("MemTotal")]
disk = os.path.basename(sys.argv[2])
fuse = re.search(r"so\.(\d.*)", os.path.realpath("/usr/local/lib/libfuse3.so")).group(1)
json.dump({
    "environment": "virtual machine (QEMU/KVM); compare the bars with each other only",
    "date": time.strftime("%Y-%m-%d %H:%M UTC", time.gmtime()),
    "kernel": platform.release(), "cpu": cpu[0], "cpus": len(cpu), "mem_kib": int(mem[0]),
    "disk": disk, "scheduler": text(f"/sys/block/{disk}/queue/scheduler"),
    "libfuse": fuse, "fio": subprocess.run(["fio", "--version"], capture_output=True, text=True).stdout.strip(),
    "runs": int(sys.argv[3]), "file_mib": int(sys.argv[4]), "files": int(sys.argv[5]),
    "guest_load": text("/proc/loadavg"),
}, open(sys.argv[1], "w"), indent=1)
PY

cat > /tmp/meta.py <<'PY'
"""meta.py ROOT COUNT OUT PHASE...: time operations on many empty files, in files per second."""
import json, os, sys, time
root, count, out = sys.argv[1] + "/meta", int(sys.argv[2]), {}
if os.path.exists(sys.argv[3]):
    with open(sys.argv[3]) as f: out = json.load(f)
dirs = [f"{root}/{d}" for d in range(count // 100)]
names = [f"{d}/{i}" for d in dirs for i in range(100)]
def create():
    os.mkdir(root)
    for d in dirs: os.mkdir(d)
    for n in names: os.close(os.open(n, os.O_CREAT | os.O_WRONLY))
def stat():
    for n in names: os.stat(n)
def unlink():
    for n in names: os.unlink(n)
for phase in sys.argv[4:]:
    start = time.perf_counter()
    {"create": create, "stat_cold": stat, "stat_warm": stat, "unlink": unlink}[phase]()
    out[phase] = len(names) / (time.perf_counter() - start)
with open(sys.argv[3], "w") as f: json.dump(out, f, indent=1)
PY

for run in $(seq "$runs"); do
    for config in kernel fuse-default fuse-cache; do    # interleaved: a load change hits all
        echo "run $run: $config"
        format; start "$config"
        job "$config" seqwrite "$run" --rw=write --bs=1M --end_fsync=1
        cold "$config"
        job "$config" seqread "$run" --rw=read --bs=1M
        job "$config" cachedread "$run" --rw=randread --bs=4k --time_based --runtime=3
        cold "$config"
        job "$config" fsync4k "$run" --rw=randwrite --bs=4k --fsync=1 --number_ios=1000
        meta=$out/$config-meta-$run.json; rm -f "$meta"
        python3 /tmp/meta.py "$mnt" "$files" "$meta" create
        cold "$config"
        python3 /tmp/meta.py "$mnt" "$files" "$meta" stat_cold stat_warm unlink
        stop
    done
done
rmmod tinyfs
echo "results in $out"
