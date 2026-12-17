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
