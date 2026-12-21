#include "manager_link.h"
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

namespace relief {

bool ResourceManagerProcess::start(const std::string &program, const std::vector<std::string> &args,
                                   std::string &error) {
    if (running()) return true;
    // A dead child's pipe must give EPIPE, not kill the GUI.
    std::signal(SIGPIPE, SIG_IGN);

    int control[2], status[2];
    if (::pipe2(control, O_CLOEXEC) == -1) return error = std::strerror(errno), false;
    if (::pipe2(status, O_CLOEXEC) == -1) {
        ::close(control[0]), ::close(control[1]);
        return error = std::strerror(errno), false;
    }
    std::vector<char *> argv;
    argv.push_back(const_cast<char *>(program.c_str()));
    for (auto &a : args) argv.push_back(const_cast<char *>(a.c_str()));
    argv.push_back(nullptr);

    pid_t pid = ::fork();
    if (pid == -1) {
        error = std::string("fork failed: ") + std::strerror(errno);
        for (int fd : {control[0], control[1], status[0], status[1]}) ::close(fd);
        return false;
    }
    if (pid == 0) {
        ::setpgid(0, 0);  // leader of a new process group: the module group
        ::dup2(control[0], STDIN_FILENO);
        ::dup2(status[1], STDOUT_FILENO);
        ::execv(program.c_str(), argv.data());
        const char msg[] = "resource_manager: exec failed\n";
        ssize_t ignored = ::write(STDERR_FILENO, msg, sizeof msg - 1);
        (void)ignored;
        ::_exit(127);
    }
    // Also set the group from the parent, so it is in place whichever of the
    // two processes runs first.
    ::setpgid(pid, pid);
    ::close(control[0]);
    ::close(status[1]);
    controlFd_ = control[1];
    statusFd_ = status[0];
    ::fcntl(statusFd_, F_SETFL, ::fcntl(statusFd_, F_GETFL) | O_NONBLOCK);
    pid_ = pid;
    pgid_ = pid;
    buffer_.clear();
    exitDescription_.clear();
    return true;
}

bool ResourceManagerProcess::send(const std::string &line) {
    if (controlFd_ == -1) return false;
    std::string data = line + "\n";
    size_t done = 0;
    while (done < data.size()) {
        ssize_t n = ::write(controlFd_, data.data() + done, data.size() - done);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) return false;  // EPIPE: the child is gone
        done += size_t(n);
    }
    return true;
}

std::vector<ManagerEvent> ResourceManagerProcess::readEvents() {
    std::vector<ManagerEvent> events;
    if (statusFd_ == -1) return events;
    char chunk[4096];
    ssize_t n;
    while ((n = ::read(statusFd_, chunk, sizeof chunk)) > 0) buffer_.append(chunk, size_t(n));
    for (size_t nl; (nl = buffer_.find('\n')) != std::string::npos;) {
        std::string line = buffer_.substr(0, nl);
        buffer_.erase(0, nl + 1);
        if (line.rfind("EVENT|", 0) != 0) continue;
        size_t bar = line.find('|', 6);
        if (bar == std::string::npos) continue;
        events.push_back({line.substr(6, bar - 6), line.substr(bar + 1)});
    }
    return events;
}

bool ResourceManagerProcess::activateEmergency() {
    return pgid_ > 0 && ::killpg(pgid_, SIGUSR2) == 0;
}

void ResourceManagerProcess::reaped(int status) {
    if (WIFEXITED(status))
        exitDescription_ = "exited with code " + std::to_string(WEXITSTATUS(status));
    else if (WIFSIGNALED(status))
        exitDescription_ = "killed by signal " + std::to_string(WTERMSIG(status)) + " (" +
                           strsignal(WTERMSIG(status)) + ")";
    pid_ = pgid_ = -1;
    closePipes();
    // A clean exit removes its own FIFOs; after a crash we do it.
    for (auto &path : fifoPaths_) ::unlink(path.c_str());
}

bool ResourceManagerProcess::checkExited() {
    if (pid_ <= 0) return false;
    int status = 0;
    pid_t r = ::waitpid(pid_, &status, WNOHANG);
    if (r != pid_) return false;
    reaped(status);
    return true;
}

void ResourceManagerProcess::closePipes() {
    if (controlFd_ != -1) ::close(controlFd_);
    if (statusFd_ != -1) ::close(statusFd_);
    controlFd_ = statusFd_ = -1;
}

void ResourceManagerProcess::stop(int graceMs) {
    if (pid_ <= 0) return closePipes();
    send("QUIT");
    if (controlFd_ != -1) ::close(controlFd_), controlFd_ = -1;  // EOF also means quit
    auto waitFor = [&](int ms) {
        for (int waited = 0; waited <= ms; waited += 20) {
            int status = 0;
            if (::waitpid(pid_, &status, WNOHANG) == pid_) return reaped(status), true;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        return false;
    };
    if (waitFor(graceMs)) return;
    ::kill(pid_, SIGINT);  // its handler shuts down cleanly
    if (waitFor(graceMs)) return;
    ::kill(pid_, SIGKILL);
    int status = 0;
    while (::waitpid(pid_, &status, 0) == -1 && errno == EINTR) {}
    reaped(status);
}

} // namespace relief
