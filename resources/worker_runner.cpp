#include "worker_runner.h"
#include <cerrno>
#include <chrono>
#include <climits>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <mutex>
#include <sys/wait.h>
#include <unistd.h>

namespace relief {
namespace {
std::mutex gPathMutex;
std::string gWorkerPath;

std::string defaultWorkerPath() {
    if (const char *env = std::getenv("RESOURCE_WORKER_PATH")) return env;
    char exe[PATH_MAX];
    ssize_t n = ::readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (n > 0) {
        std::string path(exe, static_cast<size_t>(n));
        size_t slash = path.rfind('/');
        if (slash != std::string::npos) return path.substr(0, slash + 1) + "allocation_worker";
    }
    return "./allocation_worker";
}

void closeFd(int &fd) {
    if (fd != -1) ::close(fd);
    fd = -1;
}
} // namespace

void setAllocationWorkerPath(const std::string &path) {
    std::lock_guard<std::mutex> lock(gPathMutex);
    gWorkerPath = path;
}

std::string allocationWorkerPath() {
    std::lock_guard<std::mutex> lock(gPathMutex);
    if (gWorkerPath.empty()) gWorkerPath = defaultWorkerPath();
    return gWorkerPath;
}

WorkerRun runAllocationWorker(const std::string &input, const std::function<void(pid_t)> &onStarted) {
    WorkerRun run;
    const std::string path = allocationWorkerPath();
    auto start = std::chrono::steady_clock::now();

    // O_CLOEXEC matters: several threads fork workers at the same time. Without
    // it, one worker could inherit another worker's pipe ends, and that pipe
    // would never reach end-of-file.
    int in[2] = {-1, -1}, out[2] = {-1, -1};
    if (::pipe2(in, O_CLOEXEC) == -1 || ::pipe2(out, O_CLOEXEC) == -1) {
        run.error = std::string("pipe failed: ") + std::strerror(errno);
        closeFd(in[0]), closeFd(in[1]), closeFd(out[0]), closeFd(out[1]);
        return run;
    }

    char *const argv[] = {const_cast<char *>("allocation_worker"), nullptr};
    pid_t pid = ::fork();
    if (pid == -1) {
        run.error = std::string("fork failed: ") + std::strerror(errno);
        closeFd(in[0]), closeFd(in[1]), closeFd(out[0]), closeFd(out[1]);
        return run;
    }

    if (pid == 0) {
        // Child. Only async-signal-safe calls between fork() and exec(),
        // because the parent has other threads.
        // The emergency signal goes to the whole process group with killpg(),
        // which includes this worker. Ignore it: an ignored signal stays
        // ignored across exec(), so the worker is never killed by it.
        struct sigaction ignore {};
        ignore.sa_handler = SIG_IGN;
        ::sigaction(SIGUSR2, &ignore, nullptr);
        ::dup2(in[0], STDIN_FILENO);    // read the job from the "in" pipe
        ::dup2(out[1], STDOUT_FILENO);  // write the verdict into the "out" pipe
        ::execv(path.c_str(), argv);    // dup2'd fds survive exec, the rest close
        const char msg[] = "allocation_worker: exec failed\n";
        ssize_t ignored = ::write(STDERR_FILENO, msg, sizeof msg - 1);
        (void)ignored;
        ::_exit(127);
    }

    // Parent: close the ends the child uses, keep ours.
    run.pid = pid;
    closeFd(in[0]);
    closeFd(out[1]);
    if (onStarted) onStarted(pid);

    size_t sent = 0;
    while (sent < input.size()) {
        ssize_t n = ::write(in[1], input.data() + sent, input.size() - sent);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) {  // EPIPE: the child died before reading everything
            run.error = std::string("write to worker failed: ") + std::strerror(errno);
            break;
        }
        sent += static_cast<size_t>(n);
    }
    closeFd(in[1]);  // the worker now sees end-of-file on stdin

    char buf[512];
    for (;;) {
        ssize_t n = ::read(out[0], buf, sizeof buf);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;  // 0 = the worker closed stdout (it exited)
        run.output.append(buf, static_cast<size_t>(n));
    }
    closeFd(out[0]);

    int status = 0;
    while (::waitpid(pid, &status, 0) == -1) {
        if (errno != EINTR) {
            run.error = std::string("waitpid failed: ") + std::strerror(errno);
            break;
        }
    }
    if (WIFEXITED(status)) run.exitCode = WEXITSTATUS(status);
    if (WIFSIGNALED(status)) run.termSignal = WTERMSIG(status);
    if (run.error.empty() && run.termSignal != 0)
        run.error = "worker killed by signal " + std::to_string(run.termSignal);
    else if (run.error.empty() && run.exitCode == 127)
        run.error = "could not exec " + path;
    else if (run.error.empty() && run.exitCode != 0)
        run.error = "worker exited with code " + std::to_string(run.exitCode);

    run.micros = std::chrono::duration_cast<std::chrono::microseconds>(
                     std::chrono::steady_clock::now() - start).count();
    return run;
}

} // namespace relief
