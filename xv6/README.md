# xv6 Kernel Extensions Status

## Current Environment Status

- **Toolchain:** `riscv64-linux-gnu-gcc` (Ubuntu 9.4.0) and `qemu-system-riscv64` (QEMU 4.2.1).
- **Kernel Source:** Official MIT `xv6-riscv` cloned into `xv6/xv6-riscv/` at commit `5a1a4d4` (pre-`sstc`, directly compatible with QEMU 4.2.1 and GCC 9.4.0).
- **Separation:** All kernel/user changes live exclusively inside `xv6/xv6-riscv/`; the existing C++/Qt application is untouched.

## System Calls Status

1. **`setincidentprio(int pid, int priority)` — Tayyaba Niazi (Incident Manager)**
   - Registers system call number in `kernel/syscall.h` and dispatch entry in `kernel/syscall.c`.
   - Adds user-space stub in `user/usys.pl` and declaration in `user/user.h`.
   - Validates target `pid` and `priority` bounds, safely acquires `p->lock` in `kernel/proc.c`, updates process priority field in `struct proc`, and updates `scheduler()` selection logic.
   - Pending implementation.

2. **`dispatchstat(int pid, struct dispatch_stat *dst)` — Natasha Hassan (Fleet Dispatcher) [IMPLEMENTED & VERIFIED IN QEMU]**
   - **Syscall number:** `SYS_dispatchstat = 22` (`kernel/syscall.h`).
   - **Signature:** `int dispatchstat(int pid, struct dispatch_stat *dst);`
   - **Return value:** `0` on success; `-1` if `pid <= 0`, no active process matches `pid`, or `copyout()` fails (e.g., invalid/NULL user pointer).
   - **Metrics tracked (chosen to capture scheduling/dispatch behavior per process):**
     | Field | Type | Where Updated | Meaning |
     |---|---|---|---|
     | `pid` | `int` | `allocproc()` | Process ID |
     | `state` | `int` | `proc.c` | Current `enum procstate` (`UNUSED`..`ZOMBIE`) |
     | `dispatch_count` | `uint64` | `scheduler()` | Times process was selected (`RUNNABLE -> RUNNING`) and dispatched onto a CPU |
     | `yield_count` | `uint64` | `yield()` | Times process voluntarily relinquished the CPU |
     | `sleep_count` | `uint64` | `sleep()` | Times process blocked waiting on a channel |
     | `last_ticks` | `uint64` | `scheduler()` | Kernel `ticks` snapshot when most recently dispatched |
     | `total_ticks` | `uint64` | `scheduler()` | Accumulated `ticks` elapsed while scheduled on a CPU |
     | `syscalls` | `uint64` | `syscall()` | Total system calls invoked by the process |
     | `name[16]` | `char[16]` | `proc.c` | Process name |
   - **Synchronization & safety:** Counters are initialized in `allocproc()`, reset in `freeproc()`, updated/read under `p->lock` (`ticks` loaded via `__atomic_load_n(&ticks, __ATOMIC_RELAXED)` to avoid lock-ordering issues with `tickslock`), and copied to user space safely via `copyout()`.
   - **Files added/modified in `xv6/xv6-riscv/`:**
     - `kernel/dispatchstat.h` — shared `struct dispatch_stat` definition
     - `kernel/proc.h` — dispatch tracking fields added to `struct proc`
     - `kernel/proc.c` — init/reset, instrumentation in `scheduler()`, `yield()`, `sleep()`, and `kdispatchstat(int pid, uint64 addr)`
     - `kernel/defs.h` — `kdispatchstat` prototype
     - `kernel/syscall.h` — `#define SYS_dispatchstat 22`
     - `kernel/syscall.c` — `p->syscalls++`, `sys_dispatchstat` prototype and table entry
     - `kernel/sysproc.c` — `sys_dispatchstat(void)` wrapper
     - `user/usys.pl` — `entry("dispatchstat");`
     - `user/user.h` — `struct dispatch_stat;` and `dispatchstat` declaration
     - `user/dstat_test.c` — userspace test (named `dstat_test` to satisfy xv6 `DIRSIZ` limit of 14 chars)
     - `Makefile` — `$U/_dstat_test` added to `UPROGS`
   - **Build & Test Instructions:**
     ```bash
     cd xv6/xv6-riscv
     make kernel/kernel fs.img
     make qemu
     # Inside the xv6 shell:
     $ dstat_test
     # Press Ctrl+A then X to exit QEMU
     ```
   - **Verified QEMU Output:**
     ```text
     $ dstat_test
     === Member 2 dispatchstat(pid, &st) Test ===
     [self-before] pid=3 name=dstat_test state=RUNNING dispatches=7 yields=1 sleeps=5 last_ticks=6 total_ticks=1 syscalls=49
     [self-after] pid=3 name=dstat_test state=RUNNING dispatches=11 yields=2 sleeps=8 last_ticks=10 total_ticks=2 syscalls=171
     [child] pid=4 name=dstat_test state=RUNNABLE dispatches=2 yields=0 sleeps=2 last_ticks=12 total_ticks=0 syscalls=1
     PASS: invalid PID (-1, 99999) and NULL pointer rejected with -1
     PASS: dispatchstat syscall verified successfully!
     ```

3. **Zille's proposed `setreslimit(int pid, int resource_limit)`**

   Status is design and user test only. This snapshot contains no kernel, syscall table,
   user library or target revision. Nothing here changes the host's limits or the Qt app.

   Proposed contract for team review

   - Only the calling live process may change its own limit. Return 0 for success and
     -1 for another PID, PID <= 0, a nonexistent process, an out-of-range limit or
     a limit below current use. Failures leave the old value intact.
   - Count user file descriptors, including standard streams. Allow 1 through NOFILE
     inclusive. This is independent of inventory units. Start at NOFILE, inherit on
     fork, preserve on exec, reset on process reuse. Closing a descriptor frees a slot.
   - Confirm the target revision and NOFILE definition first. Inspect its process
     allocator, syscall argument convention and lock rules. Store a per-process integer,
     initialize it on allocation and copy it on fork. Validate the caller and count live
     descriptors under the revision's synchronization rules. Check the count in the
     common descriptor allocation path for open, dup and pipe. Preserve cleanup if the
     second pipe descriptor fails. A high descriptor number alone must not block allocation.
   - Reserve an unused number in that tree, wire the kernel entry and dispatch table,
     declare the user function and generate or assemble its stub. For a RISC-V tree
     inspect kernel/{proc.h,proc.c,sysproc.c,sysfile.c,syscall.h,syscall.c} and
     user/{user.h,usys.pl}. Older x86 trees usually keep these files in the root
     and use usys.S. Check the signatures before patching.
   - After implementing, copy setreslimit_test.c to that tree's user programs, choose
     its header convention (define XV6_X86 for the older tree), add the executable to
     UPROGS, rebuild, boot QEMU and run setreslimit_test from a fresh shell with
     descriptors 0–2 open. Also verify fork inheritance, exec, process reuse and
     failed pipe cleanup on that revision. No kernel build or QEMU test has run.
