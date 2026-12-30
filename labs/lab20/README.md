# Lab 20: Capstone, a gateway that misses its deadline

**Objective**: describe a complete storage stack, find why its application is late, and propose changes, each with a measurement and a statement about what is lost at a power cut.

**Time**: 30 minutes, in teams of two or three, then 15 minutes of review. **Environment**: lab VM, performance kernel, a shell in the VM.

## The case

An industrial gateway runs a control loop every 50 ms. A cycle reads its settings on an NFS share and appends one record to a log. A cycle that takes more than 20 ms is an incident. Field reports say:

1. "After each update, the first cycle is far too long."
2. "In normal operation, we miss the deadline all the time."
3. "Last week the office network was down for a while, and the gateway stopped. It has local storage!"

| Part | In the product | In the lab VM |
|---|---|---|
| Root image | EROFS on eMMC | `/dev/vda1` |
| Writable data | ext4 on eMMC | `/dev/vda2` behind `dm-delay`: 1 ms per read, 5 ms per write, 25 ms per flush |
| Root tree | overlay of both | `/mnt/gw/root` |
| Settings | NFSv4.2 | server in the network namespace `srv` |
| Application | control loop | `start/gateway.py` |

The delays are a model, chosen to be visible. They are not measurements of an eMMC.

## Start

```sh
VM_KERNEL=perf docker/lab/run.sh
cd labs/lab20
sh start/setup.sh build && sh start/setup.sh up
python3 start/gateway.py --cycles 60
```

`setup.sh cut` changes the settings and takes the server off the network, `join` brings it back, `down` removes everything. If you run the gateway as delivered again, the first problem is gone; run `down`, `build`, and `up` to see it again. Why?

## Steps

1. **Map** (5 min). Draw the mount tree and the devices below it. For one record of the log, write the path from `write()` to the medium: which filesystem, which mapping, which device?
2. **Diagnose** (15 min). For each of the three reports, find the layer that holds the time, with one tool and one piece of evidence. Start with `strace -c -w`, `/proc/<pid>/stack`, and `findmnt`; write a bpftrace program only when you need one.
3. **Propose** (10 min). `gateway.py --help` lists the changes that are ready: another log file, two other log policies, and settings read in the background. Test one change at a time. You may also change the mounts.
4. **Decide**. Fill in the table, and give one recommendation to the product team.

| Report | Layer | Evidence | Change | Median before, after | Lost at a power cut |
|---|---|---|---|---|---|
| 1 | | | | | |
| 2 | | | | | |
| 3 | | | | | |

## Verify

`bash labs/lab20/check.sh`, in a new VM, builds the system, checks the three problems, and applies the changes of the solution. It takes about two minutes.

## Questions

1. The log is 16 MB in the image. Which operation copied it, and why did `write()` not?
2. Why does `fsync()` on 128 new bytes cost more than one flush?
3. Pull the network cable without a change of the settings before. The loop may not stop. Why?
4. Would `soft` on the NFS mount be a good correction of report 3?
5. The marketing team wants "no lost record, ever". What do you answer?
