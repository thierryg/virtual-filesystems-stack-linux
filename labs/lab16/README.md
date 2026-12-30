# Lab 16: Decode FUSE requests with strace

**Objective.** Read the FUSE protocol from a trace, without the help of libfuse, and explain every request behind `cat` and `ls -l`.

**Time.** 35 minutes. **Environment.** The lab VM (`docker/lab/run.sh`), as root, in `/work`.

## Part A — Record

1. Build hellofs, and record one trace for each command.

   ```sh
   modprobe fuse
   make -C src/01-hellofs-fuse
   sh labs/lab16/solution/trace.sh /tmp/t
   ls /tmp/t
   ```

   Read `trace.sh` first. It attaches strace to the **server**, after the mount, and uses a fresh mount for each command.

2. Open `/tmp/t/cat.trace`. Find the `read()` that carries the name `hello` (`\x68\x65\x6c\x6c\x6f`). Which bytes before it are the header?

## Part B — Decode

3. Complete `TODO 1` in `start/fusedec.py`: the two headers. The definitions are in `/usr/include/linux/fuse.h`.
4. Run `python3 labs/lab16/start/fusedec.py /tmp/t/cat.trace`. Add the missing opcodes (`TODO 2`) until every request of both traces appears.
5. Complete `TODO 3`: the offset and size of READ and READDIR.
6. Compare with `python3 labs/lab16/solution/fusedec.py /tmp/t/cat.trace`.

## Part C — Predict, then measure

7. Fill in this table before you run anything. The attribute and entry timeouts of hellofs are 1 second.

   | Command | LOOKUP | OPEN | READ | FLUSH |
   |---|---|---|---|---|
   | first `cat hello` | ? | ? | ? | ? |
   | second `cat hello`, at once | ? | ? | ? | ? |
   | third `cat hello`, 2 seconds later | ? | ? | ? | ? |

8. Check with the debug output of the server, which prints one line per request:

   ```sh
   mkdir -p /mnt/h
   src/01-hellofs-fuse/hellofs -d /mnt/h 2> /tmp/d.log &
   sleep 1; cat /mnt/h/hello; echo "== second" >> /tmp/d.log
   cat /mnt/h/hello; sleep 2; echo "== third" >> /tmp/d.log
   cat /mnt/h/hello; fusermount3 -u /mnt/h
   grep -E '^==|opcode' /tmp/d.log
   ```

## Expected result

Your decoder prints the same lines as the solution for both traces. `sh labs/lab16/check.sh` verifies the reference solution: `cat` causes LOOKUP, OPEN, READ, FLUSH, RELEASE, and `ls -l` causes GETATTR, OPENDIR, READDIRPLUS, RELEASEDIR.

## Questions

1. READ asks for more bytes than the file contains. Who chose the size?
2. `cat` calls `read()` twice, but the trace shows one READ. Why?
3. READDIRPLUS exists to avoid LOOKUPs. Why does `ls -l` still send one for `hello`?
4. The PID in the header of RELEASE is 0. Why?
5. A request appears in the trace as `splice()` followed by a small `read()`. What did libfuse do?

## Extra — a server without libfuse

`extra/uring_zc.c` speaks the protocol directly, on `io_uring`, with a buffer pool and zero-copy reads. libfuse 3.18.3 has neither. `sh labs/lab16/extra/run.sh` builds and runs it.
