#!/bin/sh
# Verify lab 06: build nine images from one tree, compare them, and check the properties
# that do not depend on the speed of the machine. Run as root in the lab VM from /work.
set -eu

lab=/work/labs/lab06
script=${1:-$lab/solution/fscompare.py}
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT

echo "== every image holds the same tree"
python3 "$script" --dev /dev/vda --limit 8 --runs 3 --repeat 1 --count 200 -o "$out/r.json"

python3 - "$out/r.json" <<'EOF'
import json
import sys

data = json.load(open(sys.argv[1]))
r = {x["format"]: x for x in data["results"]}
failed = 0


def check(what, ok):
    global failed
    print(f"{'ok  ' if ok else 'FAIL'} {what}")
    failed += not ok


ro = [x for x in r.values() if x["fstype"] in ("erofs", "squashfs")]
rw = [x for x in r.values() if x["fstype"] in ("ext4", "f2fs")]
per_read = {n: x["rand_disk_bytes"] / x["rand_count"] for n, x in r.items()}
check("9 formats measured", len(r) == 9)
check("the hash of names and contents matches the source", all(x["same_content"] for x in r.values()))
check("EROFS and SquashFS refuse writes with EROFS",
      all(x["write_error"] == "Read-only file system" for x in ro))
check("ext4 and F2FS accept writes", all(x["write_error"] is None for x in rw))
check("compressed EROFS is smaller than plain EROFS",
      r["erofs-lz4hc"]["image_bytes"] < r["erofs"]["image_bytes"])
check("a 64 KiB cluster is smaller than a 4 KiB cluster",
      r["erofs-lz4hc-64k"]["image_bytes"] < r["erofs-lz4hc"]["image_bytes"])
check("the smallest image is compressed SquashFS or EROFS",
      min(r.values(), key=lambda x: x["image_bytes"])["format"] in
      ("squashfs-xz", "squashfs-zstd", "erofs-lzma"))
check("a random 4 KiB read costs more device bytes on SquashFS than on plain EROFS",
      per_read["squashfs-xz"] > per_read["erofs"])
check("every mount, read, and walk was timed",
      all(min(x["mount_ms"]) > 0 and x["read_s"][0] > 0 and x["walk_ms"][0] > 0 for x in r.values()))
sys.exit(failed != 0)
EOF
echo "lab06: PASS"
