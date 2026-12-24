#ifndef DISPATCHSTAT_H
#define DISPATCHSTAT_H

// Per-process dispatch statistics exposed by dispatchstat(pid, dst).
struct dispatch_stat {
  int pid;               // Process ID
  int state;             // enum procstate (UNUSED..ZOMBIE)
  uint64 dispatch_count; // Times dispatched onto a CPU by scheduler()
  uint64 yield_count;    // Times CPU was relinquished via yield()
  uint64 sleep_count;    // Times process blocked via sleep()
  uint64 last_ticks;     // Tick count when most recently dispatched
  uint64 total_ticks;    // Accumulated ticks spent scheduled on CPU
  uint64 syscalls;       // Total syscalls invoked by this process
  char name[16];         // Process name
};

#endif
