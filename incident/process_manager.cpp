#include "process_manager.h"
#include "../common/logging/event_logger.h"

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

using namespace std;

namespace {
std::mutex gProcMutex;
std::vector<WorkerProcessResult> gProcHistory;
std::string gCustomWorkerPath;

string nowTimestamp() {
    auto now = std::chrono::system_clock::now();
    std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tmBuf {};
    localtime_r(&t, &tmBuf);
    std::ostringstream oss;
    oss << std::put_time(&tmBuf, "%H:%M:%S");
    return oss.str();
}

bool isExecutableFile(const std::string& p) {
    struct stat st {};
    return ::stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode) && ::access(p.c_str(), X_OK) == 0;
}

std::string resolveWorkerBinary() {
    {
        std::lock_guard<std::mutex> lock(gProcMutex);
        if (!gCustomWorkerPath.empty()) {
            return gCustomWorkerPath;
        }
    }
    if (isExecutableFile("./incident_worker")) return "./incident_worker";
    if (isExecutableFile("bin/incident_worker")) return "bin/incident_worker";

    char selfPath[1024] {};
    ssize_t len = ::readlink("/proc/self/exe", selfPath, sizeof(selfPath) - 1);
    if (len > 0) {
        selfPath[len] = '\0';
        std::string exeDir(selfPath);
        size_t slash = exeDir.find_last_of('/');
        if (slash != std::string::npos) {
            std::string candidate = exeDir.substr(0, slash + 1) + "incident_worker";
            if (isExecutableFile(candidate)) return candidate;
        }
    }
    return "./incident_worker";
}

void recordHistory(const WorkerProcessResult& res) {
    std::lock_guard<std::mutex> lock(gProcMutex);
    gProcHistory.push_back(res);
    if (gProcHistory.size() > 200) {
        gProcHistory.erase(gProcHistory.begin());
    }
}
}  // namespace

void setWorkerExecutablePath(const std::string& path) {
    std::lock_guard<std::mutex> lock(gProcMutex);
    gCustomWorkerPath = path;
}

std::string getWorkerExecutablePath() {
    return resolveWorkerBinary();
}

std::vector<WorkerProcessResult> getWorkerProcessHistory() {
    std::lock_guard<std::mutex> lock(gProcMutex);
    return gProcHistory;
}

WorkerProcessResult runIncidentWorkerDetailed(const Incident& incident) {
    WorkerProcessResult result;
    result.parentPid = ::getpid();
    result.incidentId = incident.id;
    result.timestamp = nowTimestamp();

    auto startTime = std::chrono::steady_clock::now();
    std::string workerBin = resolveWorkerBinary();

    int pipeFD[2];
    if (::pipe(pipeFD) == -1) {
        result.errorMessage = std::string("Pipe creation failed: ") + std::strerror(errno);
        EventLogger::instance().log("PROCESS", "ERROR", result.errorMessage);
        recordHistory(result);
        return result;
    }

    pid_t pid = ::fork();
    if (pid < 0) {
        result.errorMessage = std::string("fork() failed: ") + std::strerror(errno);
        ::close(pipeFD[0]);
        ::close(pipeFD[1]);
        EventLogger::instance().log("PROCESS", "ERROR", result.errorMessage);
        recordHistory(result);
        return result;
    }

    if (pid == 0) {
        // Child process
        ::close(pipeFD[0]);

        string id = to_string(incident.id);
        string priority = getPriorityName(incident.priority);
        string fd = to_string(pipeFD[1]);

        ::execl(
            workerBin.c_str(),
            "incident_worker",
            id.c_str(),
            incident.type.c_str(),
            incident.location.c_str(),
            priority.c_str(),
            fd.c_str(),
            static_cast<char*>(nullptr)
        );

        // Only reached if execl fails
        std::string errMsg = std::string("WORKER_ERR|execl failed: ") + std::strerror(errno);
        ssize_t ignored = ::write(pipeFD[1], errMsg.c_str(), errMsg.size());
        (void)ignored;
        ::close(pipeFD[1]);
        ::_exit(127);
    }

    // Parent process
    result.childPid = pid;
    ::close(pipeFD[1]);

    EventLogger::instance().log(
        "PROCESS", "INFO",
        "Forked worker child PID=" + to_string(pid) + " (parent PID=" + to_string(result.parentPid) +
            ") for Incident #" + to_string(incident.id)
    );

    char buffer[1024];
    string workerOutput;
    ssize_t bytesRead = 0;

    while (true) {
        bytesRead = ::read(pipeFD[0], buffer, sizeof(buffer));
        if (bytesRead > 0) {
            workerOutput.append(buffer, static_cast<size_t>(bytesRead));
        } else if (bytesRead == -1 && errno == EINTR) {
            continue;
        } else {
            break;
        }
    }

    bool readError = (bytesRead == -1);
    int readErrno = errno;
    ::close(pipeFD[0]);

    int status = 0;
    pid_t waited = -1;
    do {
        waited = ::waitpid(pid, &status, 0);
    } while (waited == -1 && errno == EINTR);

    auto endTime = std::chrono::steady_clock::now();
    result.durationMs = std::chrono::duration_cast<std::chrono::milliseconds>(endTime - startTime).count();
    result.workerOutput = workerOutput;

    if (waited == -1) {
        result.errorMessage = std::string("waitpid() failed: ") + std::strerror(errno);
        EventLogger::instance().log("PROCESS", "ERROR", result.errorMessage);
        recordHistory(result);
        return result;
    }

    if (WIFEXITED(status)) {
        result.exitCode = WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
        result.termSignal = WTERMSIG(status);
    }

    if (readError) {
        result.errorMessage = std::string("Pipe read failed: ") + std::strerror(readErrno);
        EventLogger::instance().log("PROCESS", "ERROR", result.errorMessage);
        recordHistory(result);
        return result;
    }

    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        result.errorMessage = "Worker process failed (exit=" + to_string(result.exitCode) +
                              ", sig=" + to_string(result.termSignal) + "): " + workerOutput;
        EventLogger::instance().log("PROCESS", "ERROR", result.errorMessage);
        recordHistory(result);
        return result;
    }

    // Validate worker pipe payload
    if (workerOutput.rfind("WORKER_OK|", 0) != 0) {
        result.errorMessage = "Invalid or empty payload received from worker pipe: " + workerOutput;
        EventLogger::instance().log("PROCESS", "WARN", result.errorMessage);
        recordHistory(result);
        return result;
    }

    result.success = true;
    EventLogger::instance().log(
        "PROCESS", "INFO",
        "Worker PID=" + to_string(pid) + " completed Incident #" + to_string(incident.id) +
            " in " + to_string(result.durationMs) + " ms and reaped via waitpid()."
    );
    recordHistory(result);
    return result;
}

bool runIncidentWorker(const Incident& incident) {
    return runIncidentWorkerDetailed(incident).success;
}
