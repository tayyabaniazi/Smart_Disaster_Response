#pragma once
// Signal handling for the Resource Manager process (spec M3).
//
//   SIGUSR1  low-stock alert       raised by the manager itself with kill()
//   SIGINT   clean shutdown        Ctrl+C, or sent by the GUI / a test
//   SIGUSR2  coordinated emergency the group signal (proposed), sent to the
//                                  whole process group with killpg()
//
// A signal handler may only do async-signal-safe things, so ours just
// counts and writes one byte into a "self-pipe". A normal thread reads that
// pipe and does the real work (logging, FIFO writes, shutdown).
namespace relief {

enum class ResourceSignal { None, LowStock, Shutdown, Emergency };

// Installs sigaction() handlers for SIGUSR1, SIGINT, SIGUSR2 and ignores
// SIGPIPE (a closed pipe then gives EPIPE instead of killing the process).
bool installResourceSignals();
void uninstallResourceSignals();  // restores defaults, closes the self-pipe

int resourceSignalFd();  // read end of the self-pipe, for poll()
ResourceSignal readResourceSignal();  // non-blocking; None if nothing waits

bool raiseLowStockAlert();  // kill(getpid(), SIGUSR1)

int lowStockSignalCount();
int shutdownSignalCount();
int emergencySignalCount();

} // namespace relief
