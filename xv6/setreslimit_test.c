// Proposed xv6 user test. Requires the syscall and its user.h declaration.
// Run from a fresh shell with just stdin, stdout and stderr.
#ifdef XV6_X86
#include "types.h"
#include "param.h"
#include "user.h"
#define SAY(msg) printf(1, "%s\n", msg)
#define DONE(code) exit()
#else
#include "kernel/types.h"
#include "kernel/param.h"
#include "user/user.h"
#define SAY(msg) printf("%s\n", msg)
#define DONE(code) exit(code)
#endif

static void expect(int pass, char *message) {
    if (!pass) {
        SAY(message);
        DONE(1);
    }
}

int main(void) {
    int pid = getpid();
    expect(setreslimit(pid, NOFILE) == 0, "FAIL upper boundary");
    expect(setreslimit(pid, 3) == 0, "FAIL lower usable boundary");
    expect(setreslimit(0, 4) == -1, "FAIL zero PID");
    expect(setreslimit(-1, 4) == -1, "FAIL negative PID");
    expect(setreslimit(pid + 1, 4) == -1, "FAIL foreign PID");
    expect(setreslimit(pid, 0) == -1, "FAIL zero limit");
    expect(setreslimit(pid, -1) == -1, "FAIL negative limit");
    expect(setreslimit(pid, NOFILE + 1) == -1, "FAIL excessive limit");
    expect(setreslimit(pid, 2) == -1, "FAIL below current usage");
    expect(dup(1) == -1, "FAIL enforcement or rollback");
    expect(setreslimit(pid, 4) == 0, "FAIL raise limit");
    int fd = dup(1);
    expect(fd >= 0 && dup(1) == -1, "FAIL exactly one free slot");
    close(fd);
    expect(setreslimit(pid, 3) == 0, "FAIL close did not free slot");
    SAY("PASS setreslimit");
    DONE(0);
}
