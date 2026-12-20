# xv6 Kernel Extensions Status

## Current Environment Status

The `xv6/` directory in this repository is currently empty (no `xv6-riscv` or `xv6-public` kernel source tree is present), and the cross-compilation/emulation toolchain (`riscv64-unknown-elf-gcc`, `qemu-system-riscv64`) is not installed on this host.

Per project engineering rules, kernel system calls are **not** fabricated without inspecting the actual xv6 source tree and verifying compilation and QEMU execution.

## Planned System Calls (Pending xv6 Source Tree & Toolchain)

1. **`setincidentprio(int pid, int priority)` — Tayyaba Niazi (Incident Manager)**
   - Registers system call number in `kernel/syscall.h` and dispatch entry in `kernel/syscall.c`.
   - Adds user-space stub in `user/usys.pl` and declaration in `user/user.h`.
   - Validates target `pid` and `priority` bounds, safely acquires `p->lock` in `kernel/proc.c`, updates process priority field in `struct proc`, and updates `scheduler()` selection logic.
   - Verified via dedicated user-space test program in `user/`.

2. **`dispatchstat(...)` — Natasha Hassan (Fleet Dispatcher)**
   - Registers system call number in `kernel/syscall.h` and `kernel/syscall.c`.
   - Copies kernel process/scheduling dispatch telemetry safely to user space via `copyout()`.
   - Verified via dedicated user-space test program in `user/`.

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
