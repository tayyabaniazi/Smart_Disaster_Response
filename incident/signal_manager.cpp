#include "signal_manager.h"
#include "../common/logging/event_logger.h"

#include <cerrno>
#include <chrono>
#include <csignal>
#include <ctime>
#include <fcntl.h>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <unistd.h>

namespace {
volatile sig_atomic_t gShutdownRequested = 0;
volatile sig_atomic_t gPriorityAlertPending = 0;
volatile sig_atomic_t gSigusr1Total = 0;
volatile sig_atomic_t gSigintTotal = 0;
int gSignalPipe[2] = {-1, -1};

std::mutex gSigHistoryMutex;
std::vector<SignalEventRecord> gSigHistory;

std::string nowTimeStr() {
    auto now = std::chrono::system_clock::now();
    std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tmBuf {};
    localtime_r(&t, &tmBuf);
    std::ostringstream oss;
    oss << std::put_time(&tmBuf, "%H:%M:%S");
    return oss.str();
}

void setNonBlockCloexec(int fd) {
    int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags != -1) {
        ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }
    int fdFlags = ::fcntl(fd, F_GETFD, 0);
    if (fdFlags != -1) {
        ::fcntl(fd, F_SETFD, fdFlags | FD_CLOEXEC);
    }
}

// Async-signal-safe handler ONLY touches sig_atomic_t and writes 1 byte to self-pipe
void handleSignal(int signalNumber) {
    int savedErrno = errno;
    char code = 0;

    if (signalNumber == SIGUSR1) {
        gPriorityAlertPending = 1;
        gSigusr1Total = gSigusr1Total + 1;
        code = '1';
    } else if (signalNumber == SIGINT) {
        gShutdownRequested = 1;
        gSigintTotal = gSigintTotal + 1;
        code = '2';
    }

    if (code != 0 && gSignalPipe[1] != -1) {
        ssize_t ignored = ::write(gSignalPipe[1], &code, 1);
        (void)ignored;
    }

    errno = savedErrno;
}
}  // namespace

void setupSignalHandlers() {
    if (gSignalPipe[0] == -1) {
        if (::pipe(gSignalPipe) == 0) {
            setNonBlockCloexec(gSignalPipe[0]);
            setNonBlockCloexec(gSignalPipe[1]);
        }
    }

    struct sigaction action {};
    action.sa_handler = handleSignal;
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_RESTART;

    ::sigaction(SIGUSR1, &action, nullptr);
    ::sigaction(SIGINT, &action, nullptr);

    // Ignore SIGPIPE so closed FIFOs/pipes return EPIPE instead of terminating process
    struct sigaction pipeIgnore {};
    pipeIgnore.sa_handler = SIG_IGN;
    sigemptyset(&pipeIgnore.sa_mask);
    ::sigaction(SIGPIPE, &pipeIgnore, nullptr);

    EventLogger::instance().log(
        "SIGNAL", "INFO",
        "Installed sigaction() handlers for SIGUSR1 and SIGINT with async-safe self-pipe."
    );
}

void cleanupSignalManager() {
    if (gSignalPipe[0] != -1) {
        ::close(gSignalPipe[0]);
        gSignalPipe[0] = -1;
    }
    if (gSignalPipe[1] != -1) {
        ::close(gSignalPipe[1]);
        gSignalPipe[1] = -1;
    }
}

bool sendPriorityAlert() {
    return ::kill(::getpid(), SIGUSR1) == 0;
}

bool requestGracefulShutdown() {
    return ::kill(::getpid(), SIGINT) == 0;
}

bool isShutdownRequested() {
    return gShutdownRequested != 0;
}

bool consumePriorityAlertFlag() {
    if (gPriorityAlertPending != 0) {
        gPriorityAlertPending = 0;
        return true;
    }
    return false;
}

int getSignalReadFd() {
    return gSignalPipe[0];
}

bool readPendingSignalByte(int& signalOut) {
    if (gSignalPipe[0] == -1) return false;
    char ch = 0;
    ssize_t n = ::read(gSignalPipe[0], &ch, 1);
    if (n == 1) {
        if (ch == '1') {
            signalOut = SIGUSR1;
            return true;
        }
        if (ch == '2') {
            signalOut = SIGINT;
            return true;
        }
    }
    return false;
}

int getSigusr1Count() {
    return static_cast<int>(gSigusr1Total);
}

int getSigintCount() {
    return static_cast<int>(gSigintTotal);
}

void recordSignalEvent(int signalNumber, const std::string& description) {
    SignalEventRecord rec;
    rec.signalNumber = signalNumber;
    rec.signalName = (signalNumber == SIGUSR1) ? "SIGUSR1" :
                     (signalNumber == SIGINT ? "SIGINT" : "SIG" + std::to_string(signalNumber));
    rec.description = description;
    rec.timestamp = nowTimeStr();

    {
        std::lock_guard<std::mutex> lock(gSigHistoryMutex);
        gSigHistory.push_back(rec);
        if (gSigHistory.size() > 200) {
            gSigHistory.erase(gSigHistory.begin());
        }
    }

    EventLogger::instance().log("SIGNAL", signalNumber == SIGINT ? "WARN" : "INFO",
                                 rec.signalName + ": " + description);
}

std::vector<SignalEventRecord> getSignalHistory() {
    std::lock_guard<std::mutex> lock(gSigHistoryMutex);
    return gSigHistory;
}
