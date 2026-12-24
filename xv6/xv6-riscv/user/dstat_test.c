#include "kernel/types.h"
#include "kernel/dispatchstat.h"
#include "user/user.h"

static const char *
statename(int s)
{
  static const char *names[] = {
    "UNUSED", "USED", "SLEEPING", "RUNNABLE", "RUNNING", "ZOMBIE"
  };
  if(s >= 0 && s <= 5)
    return names[s];
  return "UNKNOWN";
}

static void
print_stat(const char *label, const struct dispatch_stat *st)
{
  printf("[%s] pid=%d name=%s state=%s dispatches=%d yields=%d sleeps=%d "
         "last_ticks=%d total_ticks=%d syscalls=%d\n",
         label,
         st->pid,
         st->name,
         statename(st->state),
         (int)st->dispatch_count,
         (int)st->yield_count,
         (int)st->sleep_count,
         (int)st->last_ticks,
         (int)st->total_ticks,
         (int)st->syscalls);
}

int
main(void)
{
  struct dispatch_stat st;
  int mypid = getpid();

  printf("=== Member 2 dispatchstat(pid, &st) Test ===\n");

  // 1. Self stats before work
  if(dispatchstat(mypid, &st) < 0) {
    printf("FAIL: dispatchstat(self) before work failed\n");
    exit(1);
  }
  uint64 before_dispatches = st.dispatch_count;
  uint64 before_syscalls = st.syscalls;
  print_stat("self-before", &st);

  // 2. Sleep + CPU work to advance sleep, dispatch, tick, and syscall counters
  sleep(3);
  volatile uint64 acc = 0;
  for(int i = 0; i < 2000000; i++)
    acc += i;
  (void)acc;

  if(dispatchstat(mypid, &st) < 0) {
    printf("FAIL: dispatchstat(self) after work failed\n");
    exit(1);
  }
  print_stat("self-after", &st);
  if(st.dispatch_count <= before_dispatches || st.sleep_count == 0 || st.syscalls <= before_syscalls) {
    printf("FAIL: expected dispatch/sleep/syscall counters to advance\n");
    exit(1);
  }

  // 3. Fork a child worker and inspect its stats from the parent
  int cpid = fork();
  if(cpid < 0) {
    printf("FAIL: fork failed\n");
    exit(1);
  }
  if(cpid == 0) {
    sleep(4);
    volatile uint64 sum = 0;
    for(int i = 0; i < 500000; i++)
      sum += i;
    (void)sum;
    exit(0);
  }

  sleep(2);
  if(dispatchstat(cpid, &st) < 0) {
    printf("FAIL: dispatchstat(child) failed\n");
    wait(0);
    exit(1);
  }
  print_stat("child", &st);
  if(st.pid != cpid || st.dispatch_count == 0) {
    printf("FAIL: child dispatch stats invalid\n");
    wait(0);
    exit(1);
  }
  wait(0);

  // 4. Negative tests: invalid PID and invalid user pointer
  if(dispatchstat(-1, &st) != -1) {
    printf("FAIL: dispatchstat(-1) should return -1\n");
    exit(1);
  }
  if(dispatchstat(99999, &st) != -1) {
    printf("FAIL: dispatchstat(99999) should return -1\n");
    exit(1);
  }
  if(dispatchstat(mypid, 0) != -1) {
    printf("FAIL: dispatchstat(self, NULL) should return -1\n");
    exit(1);
  }
  printf("PASS: invalid PID (-1, 99999) and NULL pointer rejected with -1\n");
  printf("PASS: dispatchstat syscall verified successfully!\n");
  exit(0);
}
