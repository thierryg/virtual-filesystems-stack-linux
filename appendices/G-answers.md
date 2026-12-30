# G. Quiz answers and lab solutions

The answers are not repeated here. This page tells you where each one is.

- **Quiz**: the last slide of each module. The answers are in the notes of that slide: in the handbook part of the PDF, or in the `::: notes` block of the source file.
- **Labs**: `labs/labNN/solution/README.md` has the answers to the questions of the lab, and the points to check in your own code. The other files are the working programs.
- **Check**: `labs/labNN/check.sh` tests the solution. Several labs accept your own version as argument. The `README.md` of each lab gives the exact command.

Try the lab with `start/` first. An answer that you read before you have a question is soon forgotten.

| Module | Quiz answers, in `presentation/` | Lab solution, besides `README.md` |
|---|---|---|
| 01 | `01-introduction.md` | `annotate.py`, `layers.tsv` |
| 02 | `02-vfs-objects.md` | `holder.c`, `lifetime.bt` |
| 03 | `03-path-lookup.md` | `lookup.c` |
| 04 | `04-file-io.md` | `dirty-run.sh`, `durable.c`, `plot.py` |
| 05 | `05-vfs-fs-contract.md` | `emptyfs.c` |
| 06 | `06-filesystems.md` | `fscompare.py` |
| 07 | `07-block-layer.md` | `crash.sh` |
| 08 | `08-mount-internals.md` | `propagation.sh` |
| 09 | `09-mounting-local.md` | `secure-root.sh` |
| 10 | `10-mounting-remote.md` | `cto.py`, `nfs-lab.sh`, `reader.py` |
| 11 | `11-proc-filesystems.md` | `block-filesystems.conf`, `fs-audit.sh` |
| 12 | `12-proc-mounts.md` | `mntparse.c` |
| 13 | `13-io-optimization.md` | `bench.sh`, `reclog.c` |
| 14 | `14-io-schedulers.md` | `compare.py` |
| 15 | `15-measuring.md` | `diagnose.py`, `layers.bt`, `rqtime.bt` |
| 16 | `16-fuse-libfuse.md` | `fusedec.py`, `trace.sh` |
| 17 | `17-libfuse-examples.md` | `src/05-tinyfs-fuse` |
| 18 | `18-porting-to-kernel.md` | `src/07-tinyfs-kernel/step4` |
| 19 | `19-debugging-testing.md` | `memofs.c` |
| 20 | `20-capstone.md` | `where.bt`; expected results in the review slide |

Three labs have no complete program in `solution/`, or start from the work of another lab:

- Lab 17: the solution is the complete server in `src/05-tinyfs-fuse`.
- Lab 18: the solution is the last step of the port, `src/07-tinyfs-kernel/step4`. The directories `step1` to `step3` are the intermediate states.
- Lab 20: `start/setup.sh` uses `labs/lab10/solution/nfs-lab.sh` to create the NFS server.

To test all solutions, run `tests/run-labs.sh`; its first lines give the options.
