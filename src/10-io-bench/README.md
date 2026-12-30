# 10-io-bench: a small benchmark campaign runner

| File | Role |
|---|---|
| `jobs/*.fio` | One workload per file; the variables come from the runner |
| `campaigns.py` | What to measure: devices, cases, durations |
| `iobench.py` | Runs a part, one JSON file for each run |
| `report.py` | Medians and spread: a table, and one CSV file for each part |
| `campaign.sh` | On the host: one lab VM per part, results into `results/vm/` |
| `charts.py` | Common style of the charts in `diagrams/charts/` |

```sh
python3 src/10-io-bench/iobench.py list                   # parts and durations
src/10-io-bench/campaign.sh all                           # the VM campaign
python3 src/10-io-bench/report.py results/vm              # tables and CSV files
for f in diagrams/charts/D15-*.py; do python3 $f; done    # charts, with matplotlib
```

Add a measurement: add a part to `campaigns.py`, and a job file if no existing one fits.

## On real hardware

The `hardware` campaign follows the protocol of the course: 60 seconds after 15 seconds of ramp, five repetitions. **It overwrites the device.** Copy this directory to the test machine, then:

```sh
(cd jobs && DEV=/dev/nvme1n1 fio precondition.fio)        # SSD only, once
python3 iobench.py run -o out --campaign hardware --dev /dev/nvme1n1 --destroy /dev/nvme1n1 all
python3 report.py out/hardware
```

Fix the CPU frequency governor first, stop other services, and watch the temperature of the device.

## Limits

- CPU time per I/O is the busy time of the whole machine, fio included, over ramp and run.
- The columns KiB/req and CPU are for the whole device: with two jobs, both lines show the same value.
- The latency is `lat` of fio (submission to completion), so the wait for a request tag is included.
- null_blk models have no media, no cache, and no seek cost.
