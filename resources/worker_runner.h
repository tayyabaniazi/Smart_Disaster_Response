#pragma once
// Starts one allocation_worker child (spec M1) and talks to it over two
// unnamed pipes (spec M2):
//
//   manager --pipe "in"--> worker stdin     (the job)
//   manager <--pipe "out"-- worker stdout   (the verdict)
//
// Then waitpid() reaps the child, so no zombie is left behind.
#include <functional>
#include <string>
#include <sys/types.h>

namespace relief {

struct WorkerRun {
    pid_t pid = 0;           // child PID from fork()
    int exitCode = -1;       // WEXITSTATUS, if it exited
    int termSignal = 0;      // WTERMSIG, if a signal killed it (e.g. 9)
    long long micros = 0;    // wall time from fork() to waitpid()
    std::string output;      // everything the child wrote to stdout
    std::string error;       // what went wrong, empty on success
    bool ok() const { return error.empty() && termSignal == 0 && exitCode == 0; }
};

// onStarted runs in the parent right after fork(), with the child's PID.
WorkerRun runAllocationWorker(const std::string &input,
                              const std::function<void(pid_t)> &onStarted = {});

// Where the worker binary is. Default: $RESOURCE_WORKER_PATH, else
// "allocation_worker" next to the running program.
void setAllocationWorkerPath(const std::string &path);
std::string allocationWorkerPath();

} // namespace relief
