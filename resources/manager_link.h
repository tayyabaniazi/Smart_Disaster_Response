#pragma once
// The GUI's handle on the resource_manager process.
//
//   start()  fork() + exec() resource_manager --machine in a NEW process group
//            (setpgid), with two unnamed pipes:
//              GUI --control pipe--> child stdin   (STOCK, REQUEST, STATUS, QUIT ...)
//              GUI <--status pipe--- child stdout  (EVENT|kind|text lines)
//   activateEmergency()  killpg(group, SIGUSR2): one group-directed signal
//   checkExited()        waitpid(WNOHANG): notices a crash and reaps the child
//   stop()               QUIT, then SIGINT, then SIGKILL; always reaps
#include <string>
#include <sys/types.h>
#include <vector>

namespace relief {

struct ManagerEvent {
    std::string kind;  // START, ALLOCATED, ALERT, EMERGENCY, THREAD, STOCK, ...
    std::string text;
};

class ResourceManagerProcess {
  public:
    ResourceManagerProcess() = default;
    ResourceManagerProcess(const ResourceManagerProcess &) = delete;
    ResourceManagerProcess &operator=(const ResourceManagerProcess &) = delete;
    ~ResourceManagerProcess() { stop(); }

    bool start(const std::string &program, const std::vector<std::string> &args, std::string &error);
    bool running() const { return pid_ > 0; }
    pid_t pid() const { return pid_; }
    pid_t processGroup() const { return pgid_; }

    bool send(const std::string &line);  // one command; '\n' is added
    int eventFd() const { return statusFd_; }  // for poll() / QSocketNotifier
    std::vector<ManagerEvent> readEvents();    // non-blocking

    bool activateEmergency();  // killpg(processGroup(), SIGUSR2)

    // If the child has exited (or was killed), reap it, close the pipes,
    // remove the FIFOs it can no longer remove, and return true once.
    bool checkExited();
    std::string exitDescription() const { return exitDescription_; }

    void stop(int graceMs = 2000);

    // FIFOs to remove if the child dies without cleaning up.
    void setFifoPaths(const std::vector<std::string> &paths) { fifoPaths_ = paths; }

  private:
    void reaped(int status);
    void closePipes();

    pid_t pid_ = -1, pgid_ = -1;
    int controlFd_ = -1, statusFd_ = -1;
    std::string buffer_, exitDescription_;
    std::vector<std::string> fifoPaths_;
};

} // namespace relief
