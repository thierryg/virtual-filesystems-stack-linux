# Raw results of the VM campaign

One directory for each part, with the raw JSON of fio for each run, and one CSV file with the medians. `src/10-io-bench/campaigns.py` defines each part. `src/10-io-bench/campaign.sh all` repeats the campaign.

| | |
|---|---|
| Kernel | 7.4.0-perf, x86_64 |
| VM | QEMU with KVM, 4 virtual CPUs, 4 GiB of RAM |
| Host CPU | 13th Gen Intel Core i7-1360P, a laptop with other light work |
| Devices | null_blk models; a QEMU NVMe disk for `fsync` and `nvme` |
| Runs | 3 for each case, 5 to 15 seconds after a ramp of 1 or 2 seconds |

## Before you use a number

- **These numbers never rank schedulers for real hardware.** The models have no media and no seek cost.
- **Read `spread_pct` first**: (maximum - minimum) / median of the three rates. When it is over 10%, only a large difference means something. `overhead-1q` has spreads of 9 to 42%.
- **`fsync` and `nvme` measure the disk of the host** through QEMU, not a device. The course draws no conclusion from them.
- **`priority-deep`, mq-deadline, `be-idle`**: the two rates do not overlap in time, so do not add them. The idle class waits up to `prio_aging_expire` (10 s), longer than the run of 8 s, so the low job is measured after the high job. Its maximum latency, 10.0 s, shows it.
- **`nr_requests` is 8 on the slow model** (4 device slots). A deep writer takes these tags, and the reader waits before the scheduler can choose. Compare `deadline-tunables`.
