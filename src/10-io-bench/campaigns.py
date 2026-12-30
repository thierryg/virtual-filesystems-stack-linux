# SPDX-License-Identifier: GPL-2.0-only
"""campaigns.py - what iobench.py measures.

A campaign is a dictionary of parts. A part is independent of the others, so a long
campaign can be stopped and resumed, or spread over several boots. Keys of a part:

    what      the question that the part answers
    device    None (use --dev), a null_blk model from MODELS, or a /dev path of the lab VM
    matrix    axes; every combination is one case. The axes "scheduler", "queue:NAME"
              and "iosched:NAME" are written to sysfs; the others become fio variables
    cases     extra settings merged into every combination, one entry per case family
    runtime, ramp, repeat    seconds, seconds, repetitions
    sysctl    values set before the first run and restored after the last one
    writes    True when the part overwrites the device
"""
ALL = ["none", "mq-deadline", "kyber", "bfq"]

# null_blk completes every request by itself: no media, no host I/O, so the model is exact
# and repeatable. "slots" / completion time is the highest request rate it can deliver.
# poll_queues is 1 by default: a second hardware queue, so the default scheduler is none.
MODELS = {
    # Completes in the submission path: what remains is the cost of the software.
    "instant-1q": dict(irqmode=0, submit_queues=1, poll_queues=0, hw_queue_depth=128),
    "instant-4q": dict(irqmode=0, submit_queues=4, poll_queues=0, hw_queue_depth=128),
    # 32 slots of 250 us: at most 128,000 requests per second. Shows the saturation knee.
    "knee": dict(irqmode=2, completion_nsec=250_000, submit_queues=1, poll_queues=0, hw_queue_depth=32),
    # Slow device: 4 slots of 2 ms, 128 KiB per request. At most 2,000 requests per second,
    # 250 MiB/s. It has no seek cost: it shows queueing, not the benefit of sorting.
    "slow": dict(irqmode=2, completion_nsec=2_000_000, submit_queues=1, poll_queues=0, hw_queue_depth=4,
                 max_sectors=256, rotational=1),
    # RAM-backed, 50 us per request, one queue per CPU and one poll queue.
    "fast-ram": dict(irqmode=2, completion_nsec=50_000, submit_queues=4, poll_queues=1,
                     hw_queue_depth=128, memory_backed=1, gb=1),
    # Readahead and merging: 1 ms per request, whatever its size (up to 4 MiB).
    "round-trip": dict(irqmode=2, completion_nsec=1_000_000, submit_queues=1, poll_queues=0,
                       hw_queue_depth=16, max_sectors=8192),
}

SMALL_DIRTY = {"vm.dirty_background_bytes": 16 << 20, "vm.dirty_bytes": 64 << 20}

VM = {
    "overhead-1q": dict(
        what="CPU cost of each scheduler, one hardware queue shared by four CPUs",
        device="instant-1q", runtime=5, ramp=1, repeat=3,
        matrix={"scheduler": ALL},
        cases=[dict(job="randread-4k", IODEPTH=32, NUMJOBS=4)]),
    "overhead-4q": dict(
        what="CPU cost of each scheduler, one hardware queue per CPU",
        device="instant-4q", runtime=5, ramp=1, repeat=3,
        matrix={"scheduler": ALL},
        cases=[dict(job="randread-4k", IODEPTH=32, NUMJOBS=4)]),
    "reader-direct-writer": dict(
        what="Latency of a synchronous reader during deep direct writes, slow device",
        device="slow", runtime=15, ramp=2, repeat=3, writes=True,
        matrix={"scheduler": ALL},
        cases=[dict(job="reader-direct-writer", IODEPTH=64)]),
    "reader-buffered-writer": dict(
        what="Latency of a synchronous reader during writeback, with default wbt",
        device="slow", runtime=15, ramp=2, repeat=3, writes=True, sysctl=SMALL_DIRTY,
        matrix={"scheduler": ALL},
        cases=[dict(job="reader-buffered-writer")]),
    "reader-buffered-writer-nowbt": dict(
        what="The same with writeback throttling off: what the scheduler does alone",
        device="slow", runtime=15, ramp=2, repeat=3, writes=True, sysctl=SMALL_DIRTY,
        matrix={"scheduler": ALL},
        cases=[{"job": "reader-buffered-writer", "queue:wbt_lat_usec": 0}]),
    "priority": dict(
        what="Are I/O priority classes and levels respected?",
        device="slow", runtime=8, ramp=2, repeat=3,
        matrix={"scheduler": ALL},
        cases=[dict(id="be-idle", job="two-readers", IODEPTH=16,
                    HIGH_CLASS=2, HIGH_LEVEL=4, LOW_CLASS=3, LOW_LEVEL=0),
               dict(id="be0-be7", job="two-readers", IODEPTH=16,
                    HIGH_CLASS=2, HIGH_LEVEL=0, LOW_CLASS=2, LOW_LEVEL=7)]),
    # With 4 device slots, nr_requests is 8 by default: most requests of the two readers wait
    # for a scheduler tag, where the priority does not count. 64 lets the scheduler see them.
    "priority-deep": dict(
        what="The same with nr_requests at 64: the scheduler sees every waiting request",
        device="slow", runtime=8, ramp=2, repeat=3,
        matrix={"scheduler": ALL[1:], "queue:nr_requests": [64]},
        cases=[dict(id="be-idle", job="two-readers", IODEPTH=16,
                    HIGH_CLASS=2, HIGH_LEVEL=4, LOW_CLASS=3, LOW_LEVEL=0),
               dict(id="be0-be7", job="two-readers", IODEPTH=16,
                    HIGH_CLASS=2, HIGH_LEVEL=0, LOW_CLASS=2, LOW_LEVEL=7)]),
    "deadline-tunables": dict(
        what="mq-deadline: fifo_batch, writes_starved, async_depth, and nr_requests",
        device="slow", runtime=10, ramp=2, repeat=3, writes=True,
        matrix={"scheduler": ["mq-deadline"]},
        cases=[{"id": "default", "job": "reader-direct-writer", "IODEPTH": 64},
               {"id": "fifo_batch-1", "job": "reader-direct-writer", "IODEPTH": 64,
                "iosched:fifo_batch": 1},
               {"id": "fifo_batch-64", "job": "reader-direct-writer", "IODEPTH": 64,
                "iosched:fifo_batch": 64},
               {"id": "writes_starved-8", "job": "reader-direct-writer", "IODEPTH": 64,
                "iosched:writes_starved": 8},
               {"id": "async_depth-2", "job": "reader-direct-writer", "IODEPTH": 64,
                "queue:async_depth": 2},
               {"id": "nr_requests-128", "job": "reader-direct-writer", "IODEPTH": 64,
                "queue:nr_requests": 128}]),
    "kyber-tunables": dict(
        what="kyber: effect of the read latency target",
        device="slow", runtime=10, ramp=2, repeat=3, writes=True,
        matrix={"scheduler": ["kyber"],
                "iosched:read_lat_nsec": [1_000_000, 2_000_000, 8_000_000, 32_000_000]},
        cases=[dict(job="reader-direct-writer", IODEPTH=64)]),
    "bfq-tunables": dict(
        what="bfq: effect of low_latency and slice_idle",
        device="slow", runtime=10, ramp=2, repeat=3, writes=True,
        matrix={"scheduler": ["bfq"], "iosched:low_latency": [1, 0],
                "iosched:slice_idle": [8, 0]},
        cases=[dict(job="reader-direct-writer", IODEPTH=64)]),
    "engines": dict(
        what="Buffered, direct, and io_uring access to the same device",
        device="fast-ram", runtime=5, ramp=1, repeat=3,
        matrix={"scheduler": ["none"]},
        cases=[dict(id="buffered-cold", job="engine-psync", DIRECT=0, drop=True),
               dict(id="buffered-warm", job="engine-psync", DIRECT=0, warm=True),
               dict(id="direct-pread", job="engine-psync"),
               dict(id="uring-qd1", job="engine-uring"),
               dict(id="uring-qd32", job="engine-uring", IODEPTH=32),
               dict(id="uring-qd32-fixed", job="engine-uring", IODEPTH=32, FIXEDBUFS=1,
                    FIXEDFILES=1),
               dict(id="uring-qd32-sqpoll", job="engine-uring", IODEPTH=32, FIXEDBUFS=1,
                    FIXEDFILES=1, SQPOLL=1)]),
    "readahead": dict(
        what="Buffered sequential read rate against read_ahead_kb, 1 ms per request",
        device="round-trip", runtime=5, ramp=1, repeat=3,
        matrix={"scheduler": ["none"], "queue:read_ahead_kb": [0, 32, 128, 512, 2048]},
        cases=[dict(job="buffered-seqread", drop=True)]),
    "merging": dict(
        what="Requests sent to the device for 4 KiB sequential writes, with and without merging",
        device="round-trip", runtime=5, ramp=1, repeat=3, writes=True,
        matrix={"scheduler": ["none", "mq-deadline"], "queue:nomerges": [0, 2]},
        cases=[dict(job="seq-batch")]),
    "fsync": dict(
        what="Cost of durability on ext4 (emulated NVMe: the host disk is part of the result)",
        device="/dev/nvme0n1", fs="ext4", runtime=5, ramp=1, repeat=3, writes=True,
        matrix={"scheduler": ["none"]},
        cases=[dict(id="no-sync", job="fsync-write"),
               dict(id="fdatasync", job="fsync-write", FDATASYNC=1),
               dict(id="fsync", job="fsync-write", FSYNC=1)]),
    "nvme": dict(
        what="Schedulers on the emulated NVMe device (QEMU and the host are part of the result)",
        device="/dev/nvme0n1", runtime=5, ramp=1, repeat=3, prefill=True, writes=True,
        matrix={"scheduler": ALL, "IODEPTH": [1, 32]},
        cases=[dict(job="randread-4k")]),
}
# IOPS and latency against queue depth: one part per scheduler, 90 seconds each.
for _s in ALL:
    VM[f"depth-{_s}"] = dict(
        what=f"IOPS and latency against queue depth, {_s}",
        device="knee", runtime=5, ramp=1, repeat=3,
        matrix={"scheduler": [_s], "IODEPTH": [1, 4, 16, 32, 128]},
        cases=[dict(job="randread-4k")])

# The protocol of README section 7, for a real device given with --dev: hours, not minutes.
_REAL = dict(device=None, runtime=60, ramp=15, repeat=5)
HARDWARE = {
    "random-read": dict(_REAL, what="4 KiB random reads",
                        matrix={"scheduler": ALL, "IODEPTH": [1, 4, 16, 32, 128]},
                        cases=[dict(job="randread-4k")]),
    "random-write": dict(_REAL, what="4 KiB random writes", writes=True,
                         matrix={"scheduler": ALL, "IODEPTH": [1, 4, 16, 32, 128]},
                         cases=[dict(job="randwrite-4k")]),
    "mix": dict(_REAL, what="70/30 mix", writes=True,
                matrix={"scheduler": ALL, "IODEPTH": [1, 4, 16, 32, 128]},
                cases=[dict(job="mix-70-30")]),
    "sequential": dict(_REAL, what="128 KiB sequential read and write", writes=True,
                       matrix={"scheduler": ALL, "job": ["seqread-128k", "seqwrite-128k"],
                               "IODEPTH": [1, 4, 16, 32, 128]},
                       cases=[{}]),
    "latency": dict(_REAL, what="Reader latency during a background writer", writes=True,
                    matrix={"scheduler": ALL,
                            "job": ["reader-direct-writer", "reader-buffered-writer"]},
                    cases=[dict(IODEPTH=32)]),
    "fsync": dict(_REAL, what="fsync() after each 4 KiB write on ext4", writes=True, fs="ext4",
                  matrix={"scheduler": ALL}, cases=[dict(job="fsync-write", FSYNC=1)]),
}
CAMPAIGNS = {"vm": VM, "hardware": HARDWARE}
