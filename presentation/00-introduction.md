---
module: 00
title: How to use this course
---

## How to use this course

- **Slides** state one point each. The **notes** under a slide give the mechanism, the edge cases, and the kernel function names.
- Kernel code is from **Linux 7.4**. Claims cite a file and a function, so you can check them.
- Trace output comes from the **lab VM**. Its numbers compare two cases; they do not describe a real device.
- Modules 1 to 4 are the base for all others. After them, read in the order you need.
- Each lab has a `start/` directory, a `solution/`, and a `check.sh` that tests the result.

Start the lab VM from the root of the repository:

```sh
docker/lab/run.sh                      # interactive shell, debug kernel
docker/lab/run.sh 'uname -r; lsblk'    # one command
```

::: notes
Run lab code only in the VM. The debug kernel finds memory and locking errors but is slow; set VM_KERNEL=perf before you measure anything. Files written to /work/out in the VM come back to build/vm on the host. Callouts mark information for some readers only: "embedded" for constraints of small targets, "older" for differences with previous kernels, "security" for attack surface. A reader in a hurry can read only the slide titles and the lines in bold, then return to the notes of the slides that matter.
:::
