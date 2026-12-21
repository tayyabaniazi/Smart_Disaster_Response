# xv6 Kernel Extensions Status

## Current Environment Status

The kernel source is not stored in this repository. Each syscall is kept as a
patch against [xv6-riscv](https://github.com/mit-pdos/xv6-riscv) commit `fa2ddcb`.
Clone that tree outside this repository and apply the patch there.

Toolchain on Ubuntu (newer releases ship RISC-V QEMU in its own package):

```
sudo apt install git make gcc-riscv64-linux-gnu binutils-riscv64-linux-gnu qemu-system-riscv
```

On older Ubuntu releases, use `qemu-system-misc` instead of `qemu-system-riscv`.

## System Calls (1 and 2 planned, 3 implemented)

1. **`setincidentprio(int pid, int priority)` — Tayyaba Niazi (Incident Manager)**
   - Registers system call number in `kernel/syscall.h` and dispatch entry in `kernel/syscall.c`.
   - Adds user-space stub in `user/usys.pl` and declaration in `user/user.h`.
   - Validates target `pid` and `priority` bounds, safely acquires `p->lock` in `kernel/proc.c`, updates process priority field in `struct proc`, and updates `scheduler()` selection logic.
   - Verified via dedicated user-space test program in `user/`.

2. **`dispatchstat(...)` — Natasha Hassan (Fleet Dispatcher)**
   - Registers system call number in `kernel/syscall.h` and `kernel/syscall.c`.
   - Copies kernel process/scheduling dispatch telemetry safely to user space via `copyout()`.
   - Verified via dedicated user-space test program in `user/`.

3. **`setreslimit(int pid, int limit)`: Zille Hasnain (Resource & Shelter Manager)**. Implemented and tested.

   **What it does.** It caps how many files, pipes and devices process `pid` may have
   open. It is the kernel version of Module 3's job: a process cannot hold more than
   its allocation.

   **Rules**

   - `limit` must be 1 to `NOFILE` (16).
   - Only the process itself or its parent may change it. A parent can cap the
     worker it starts.
   - The limit cannot be set below the number of files the process already has open.
   - On any failure the call returns -1 and the old limit stays.
   - A new process starts at `NOFILE`. A child inherits its parent's limit on
     `fork`, and the limit is kept across `exec`.
   - At the limit, `open`, `dup` and `pipe` fail with -1. A `pipe` that gets only
     one descriptor gives it back, so none leaks. Closing a file frees a slot.

   **Kernel changes in `setreslimit.patch`**

   | File | Change |
   | --- | --- |
   | `kernel/proc.h` | `int reslimit` in `struct proc` |
   | `kernel/proc.c` | `allocproc` sets it to `NOFILE`, `kfork` copies it, new `ksetreslimit(pid, limit)` |
   | `kernel/sysproc.c` | `sys_setreslimit` reads both arguments and calls `ksetreslimit` |
   | `kernel/sysfile.c` | `fdalloc` counts open files and refuses one past the limit |
   | `kernel/syscall.h`, `kernel/syscall.c`, `kernel/defs.h` | syscall number 23 and its table entry |
   | `user/user.h`, `user/usys.pl` | user-space declaration and stub |
   | `user/rltest.c`, `user/rlspec.c`, `Makefile` | the two test programs, added to `UPROGS` |

   **Locking.** `ksetreslimit` holds `wait_lock`, which protects `p->parent`, and
   then the target's `p->lock`. This is the same order the rest of xv6 uses. Under
   `p->lock` it counts the target's open files and changes the limit. `fdalloc`
   holds the process's own `p->lock` while it counts, checks the limit and installs
   the new descriptor. So a parent changing the limit always sees a true count.

   **Build and test**

   ```
   git clone https://github.com/mit-pdos/xv6-riscv ~/xv6-riscv
   cd ~/xv6-riscv
   git checkout fa2ddcb
   git apply /path/to/Smart_Disaster_Response/xv6/setreslimit.patch
   make qemu
   ```

   At the `$` prompt run `rltest`, `rlspec` and `usertests -q`. To leave QEMU,
   press Ctrl+A, then X.

   - `rltest` has 12 checks: bad limits, an unknown PID and a non-child PID are
     rejected; a limit below the files already open is rejected; the default
     allows 13 more files; a limit of 5 allows 2; a child inherits the limit; a
     refused pipe leaks no descriptor; a parent limits its child; at the limit,
     open files still work and closing one frees a slot.
   - `rlspec` is [setreslimit_test.c](setreslimit_test.c), renamed because xv6 file
     names are at most 14 characters.

   Result on 2026-12-22, in QEMU 10.2.1 with riscv64-linux-gnu-gcc:
   `rltest: 0 failed` (5 runs in a row), `PASS setreslimit` and `usertests -q`:
   `ALL TESTS PASSED`.
