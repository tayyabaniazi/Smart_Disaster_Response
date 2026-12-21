#include "resource_signals.h"
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <unistd.h>

namespace relief {
namespace {
int gPipe[2] = {-1, -1};
volatile sig_atomic_t gLowStock = 0, gShutdown = 0, gEmergency = 0;

// Runs inside the signal: only async-signal-safe calls (write, errno).
void onSignal(int sig) {
    int savedErrno = errno;
    char code = 0;
    if (sig == SIGUSR1) gLowStock = gLowStock + 1, code = 'L';
    if (sig == SIGINT) gShutdown = gShutdown + 1, code = 'S';
    if (sig == SIGUSR2) gEmergency = gEmergency + 1, code = 'E';
    if (code && gPipe[1] != -1) {
        ssize_t ignored = ::write(gPipe[1], &code, 1);
        (void)ignored;
    }
    errno = savedErrno;
}

void setHandler(int sig, void (*handler)(int)) {
    struct sigaction sa {};
    sa.sa_handler = handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    ::sigaction(sig, &sa, nullptr);
}
} // namespace

bool installResourceSignals() {
    if (gPipe[0] == -1 && ::pipe2(gPipe, O_NONBLOCK | O_CLOEXEC) == -1) return false;
    setHandler(SIGUSR1, onSignal);
    setHandler(SIGINT, onSignal);
    setHandler(SIGUSR2, onSignal);
    setHandler(SIGPIPE, SIG_IGN);
    return true;
}

void uninstallResourceSignals() {
    setHandler(SIGUSR1, SIG_DFL);
    setHandler(SIGINT, SIG_DFL);
    setHandler(SIGUSR2, SIG_DFL);
    for (int &fd : gPipe) {
        if (fd != -1) ::close(fd);
        fd = -1;
    }
}

int resourceSignalFd() { return gPipe[0]; }

ResourceSignal readResourceSignal() {
    char code;
    if (gPipe[0] == -1 || ::read(gPipe[0], &code, 1) != 1) return ResourceSignal::None;
    if (code == 'L') return ResourceSignal::LowStock;
    if (code == 'S') return ResourceSignal::Shutdown;
    if (code == 'E') return ResourceSignal::Emergency;
    return ResourceSignal::None;
}

bool raiseLowStockAlert() { return ::kill(::getpid(), SIGUSR1) == 0; }

int lowStockSignalCount() { return gLowStock; }
int shutdownSignalCount() { return gShutdown; }
int emergencySignalCount() { return gEmergency; }

} // namespace relief
