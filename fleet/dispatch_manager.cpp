#include "dispatch_manager.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <iomanip>
#include <poll.h>
#include <sstream>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {
std::string trimCopy(const std::string& s) {
    size_t start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return "";
    size_t end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
}

std::string toLowerCopy(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string currentTimeStr() {
    std::time_t t = std::time(nullptr);
    std::tm tmBuf {};
    localtime_r(&t, &tmBuf);
    std::ostringstream oss;
    oss << std::put_time(&tmBuf, "%H:%M:%S");
    return oss.str();
}

std::string inferRequirementFromType(const std::string& type) {
    std::string lower = toLowerCopy(type);
    if (lower.find("fire") != std::string::npos || lower.find("explosion") != std::string::npos) {
        return "Fire Truck";
    }
    if (lower.find("medical") != std::string::npos || lower.find("ambulance") != std::string::npos ||
        lower.find("accident") != std::string::npos) {
        return "Ambulance";
    }
    if (lower.find("police") != std::string::npos || lower.find("security") != std::string::npos) {
        return "Police Vehicle";
    }
    if (lower.find("earthquake") != std::string::npos || lower.find("flood") != std::string::npos) {
        return "Disaster Response Unit";
    }
    return "Rescue Vehicle";
}

int priorityRankFromSeverity(const std::string& sev) {
    std::string l = toLowerCopy(sev);
    if (l == "critical" || l == "1") return 1;
    if (l == "high" || l == "2") return 2;
    if (l == "medium" || l == "3") return 3;
    return 4;
}

bool parseStructuredDispatchMessage(const std::string& raw,
                                    int& incidentId,
                                    std::string& type,
                                    std::string& location,
                                    std::string& severity,
                                    std::string& requirement,
                                    std::string& errOut) {
    std::string clean = trimCopy(raw);
    if (clean.empty()) {
        errOut = "Empty FIFO message";
        return false;
    }

    incidentId = 0;
    type.clear();
    location.clear();
    severity.clear();
    requirement.clear();

    std::stringstream ss(clean);
    std::string token;
    while (std::getline(ss, token, '|')) {
        token = trimCopy(token);
        size_t pos = token.find(':');
        if (pos == std::string::npos) continue;
        std::string key = toLowerCopy(trimCopy(token.substr(0, pos)));
        std::string val = trimCopy(token.substr(pos + 1));

        if (key == "id" || key == "incident id") {
            try {
                incidentId = std::stoi(val);
            } catch (...) {
                errOut = "Invalid numeric Incident ID: " + val;
                return false;
            }
        } else if (key == "type" || key == "incident type") {
            type = val;
        } else if (key == "location") {
            location = val;
        } else if (key == "severity" || key == "priority") {
            severity = val;
        } else if (key == "requirement" || key == "response requirement") {
            requirement = val;
        }
    }

    if (incidentId <= 0 || location.empty() || severity.empty()) {
        errOut = "Invalid FIFO message: missing ID, location, or severity";
        return false;
    }
    if (type.empty()) type = "General Emergency";
    if (requirement.empty()) requirement = inferRequirementFromType(type);
    return true;
}

bool ensureFifoNode(const std::string& path, std::string& errOut) {
    struct stat st {};
    if (::lstat(path.c_str(), &st) == 0) {
        if (!S_ISFIFO(st.st_mode)) {
            errOut = "Path exists and is not a FIFO: " + path;
            return false;
        }
        return true;
    }
    if (::mkfifo(path.c_str(), 0666) == -1 && errno != EEXIST) {
        errOut = std::string("mkfifo failed: ") + std::strerror(errno);
        return false;
    }
    return true;
}
}  // namespace

FleetDispatchManager::FleetDispatchManager() {
    if (::sem_init(&dispatchCapacitySem_, 0, MAX_DISPATCH_SLOTS) == 0) {
        semInitialized_ = true;
    }
}

FleetDispatchManager::~FleetDispatchManager() {
    stopFifoReceiver();
    if (semInitialized_) {
        ::sem_destroy(&dispatchCapacitySem_);
        semInitialized_ = false;
    }
}

void FleetDispatchManager::setWorkerExecutablePath(const std::string& path) {
    std::lock_guard<std::mutex> lock(mutex_);
    customWorkerPath_ = path;
}

int FleetDispatchManager::getAvailableDispatchSlots() const {
    if (!semInitialized_) return 0;
    int val = 0;
    if (::sem_getvalue(&dispatchCapacitySem_, &val) == 0) {
        return val;
    }
    return 0;
}

DispatchWorkerResult FleetDispatchManager::runDispatchWorker(int incidentId,
                                                             int vehicleId,
                                                             const std::string& vehicleType,
                                                             const std::string& location,
                                                             const std::string& severity) {
    DispatchWorkerResult res;
    res.parentPid = ::getpid();

    if (semInitialized_) {
        while (::sem_wait(&dispatchCapacitySem_) == -1 && errno == EINTR) {}
    }

    int pipeFD[2];
    if (::pipe(pipeFD) == -1) {
        res.errorMessage = std::string("pipe() failed: ") + std::strerror(errno);
        if (semInitialized_) ::sem_post(&dispatchCapacitySem_);
        return res;
    }

    std::string workerBin;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        workerBin = customWorkerPath_.empty() ? "./dispatch_worker" : customWorkerPath_;
    }

    pid_t pid = ::fork();
    if (pid < 0) {
        res.errorMessage = std::string("fork() failed: ") + std::strerror(errno);
        ::close(pipeFD[0]);
        ::close(pipeFD[1]);
        if (semInitialized_) ::sem_post(&dispatchCapacitySem_);
        return res;
    }

    if (pid == 0) {
        ::close(pipeFD[0]);
        std::string incStr = std::to_string(incidentId);
        std::string vehStr = std::to_string(vehicleId);
        std::string fdStr = std::to_string(pipeFD[1]);

        ::execl(
            workerBin.c_str(),
            "dispatch_worker",
            incStr.c_str(),
            vehStr.c_str(),
            vehicleType.c_str(),
            location.c_str(),
            severity.c_str(),
            fdStr.c_str(),
            static_cast<char*>(nullptr)
        );

        std::string errMsg = std::string("DISPATCH_ERR|execl failed: ") + std::strerror(errno);
        ssize_t ignored = ::write(pipeFD[1], errMsg.c_str(), errMsg.size());
        (void)ignored;
        ::close(pipeFD[1]);
        ::_exit(127);
    }

    res.childPid = pid;
    ::close(pipeFD[1]);

    char buffer[1024];
    std::string output;
    ssize_t bytesRead = 0;
    while (true) {
        bytesRead = ::read(pipeFD[0], buffer, sizeof(buffer));
        if (bytesRead > 0) {
            output.append(buffer, static_cast<size_t>(bytesRead));
        } else if (bytesRead == -1 && errno == EINTR) {
            continue;
        } else {
            break;
        }
    }
    ::close(pipeFD[0]);

    int status = 0;
    pid_t waited = -1;
    do {
        waited = ::waitpid(pid, &status, 0);
    } while (waited == -1 && errno == EINTR);

    if (semInitialized_) ::sem_post(&dispatchCapacitySem_);

    res.pipeOutput = output;
    if (waited == -1) {
        res.errorMessage = std::string("waitpid() failed: ") + std::strerror(errno);
        return res;
    }

    if (WIFEXITED(status)) {
        res.exitCode = WEXITSTATUS(status);
    }

    if (!WIFEXITED(status) || res.exitCode != 0 || output.rfind("DISPATCH_OK|", 0) != 0) {
        res.errorMessage = "Dispatch worker failed (exit=" + std::to_string(res.exitCode) + "): " + output;
        return res;
    }

    res.success = true;
    return res;
}

void* FleetDispatchManager::teamMonitorThreadEntry(void* arg) {
    auto* mgr = static_cast<FleetDispatchManager*>(arg);
    // Detached monitor thread performs a brief health snapshot and exits cleanly
    auto stats = mgr->getStatistics();
    (void)stats;
    return nullptr;
}

bool FleetDispatchManager::startTeamMonitorThread() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (monitorStarted_) return true;

    pthread_attr_t attr;
    if (::pthread_attr_init(&attr) != 0) return false;
    ::pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);

    pthread_t tid {};
    int rc = ::pthread_create(&tid, &attr, &FleetDispatchManager::teamMonitorThreadEntry, this);
    ::pthread_attr_destroy(&attr);
    if (rc != 0) return false;

    monitorStarted_ = true;
    return true;
}

bool FleetDispatchManager::sendResourceRequestFifo(int incidentId,
                                                   int teamId,
                                                   const std::string& resourceNeeds,
                                                   const std::string& fifoPath) const {
    if (incidentId <= 0 || teamId <= 0) return false;
    std::string err;
    if (!ensureFifoNode(fifoPath, err)) return false;

    int fd = ::open(fifoPath.c_str(), O_WRONLY | O_NONBLOCK);
    if (fd == -1) return false;  // No reader attached (non-blocking)

    std::string msg = "INCIDENT:" + std::to_string(incidentId) +
                      "|TEAM:" + std::to_string(teamId) +
                      "|RESOURCES:" + resourceNeeds + "\n";
    ssize_t written = ::write(fd, msg.c_str(), msg.size());
    ::close(fd);
    return written == static_cast<ssize_t>(msg.size());
}

void FleetDispatchManager::setEmergencyMode(bool enabled) {
    std::lock_guard<std::mutex> lock(mutex_);
    emergencyMode_ = enabled;
}

bool FleetDispatchManager::isEmergencyMode() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return emergencyMode_;
}

std::vector<DispatchExperimentPoint> FleetDispatchManager::runDispatchExperiment(
    const std::vector<int>& requestCounts) const {
    std::vector<DispatchExperimentPoint> results;
    int q = getTimeQuantum();
    for (int n : requestCounts) {
        if (n <= 0) continue;
        std::vector<FleetDispatchJob> jobs;
        jobs.reserve(static_cast<size_t>(n));
        for (int i = 0; i < n; i++) {
            FleetDispatchJob j;
            j.jobId = i + 1;
            j.incidentId = i + 1;
            j.label = "ExpReq#" + std::to_string(i + 1);
            j.arrivalTime = i;
            j.burstTime = 3 + (i % 7);
            j.priority = 1 + (i % 4);
            jobs.push_back(j);
        }
        auto rr = runFleetRoundRobin(jobs, q);
        auto sjf = runFleetSJF(jobs);
        results.push_back({n, rr.averageTurnaroundTime, sjf.averageTurnaroundTime});
    }
    return results;
}

void FleetDispatchManager::setPolicy(DispatchPolicy policy) {
    std::lock_guard<std::mutex> lock(mutex_);
    policy_ = policy;
}

DispatchPolicy FleetDispatchManager::getPolicy() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return policy_;
}

void FleetDispatchManager::setTimeQuantum(int quantum) {
    std::lock_guard<std::mutex> lock(mutex_);
    timeQuantum_ = std::max(1, quantum);
}

int FleetDispatchManager::getTimeQuantum() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return timeQuantum_;
}

void FleetDispatchManager::setDispatchCallback(DispatchCallback cb) {
    std::lock_guard<std::mutex> lock(mutex_);
    callback_ = std::move(cb);
}

int FleetDispatchManager::selectBestAvailableVehicle(const std::string& requirement,
                                                     const std::string& location) const {
    auto vehicles = getVehiclesSnapshot();
    std::vector<Vehicle> available;
    for (const auto& v : vehicles) {
        if (v.status == AVAILABLE) available.push_back(v);
    }
    if (available.empty()) return -1;

    std::string reqLow = toLowerCopy(requirement);
    std::string locLow = toLowerCopy(location);

    // Filter matching type first if any exist
    std::vector<Vehicle> candidates;
    for (const auto& v : available) {
        std::string vLow = toLowerCopy(v.type);
        if (vLow == reqLow || vLow.find(reqLow) != std::string::npos || reqLow.find(vLow) != std::string::npos) {
            candidates.push_back(v);
        }
    }
    if (candidates.empty()) {
        // Fallback to general Rescue Vehicle / Disaster Response Unit if available
        for (const auto& v : available) {
            std::string vLow = toLowerCopy(v.type);
            if (vLow.find("rescue") != std::string::npos || vLow.find("disaster") != std::string::npos) {
                candidates.push_back(v);
            }
        }
    }
    if (candidates.empty()) {
        candidates = available;
    }

    if (policy_ == DISPATCH_SJF) {
        // Shortest response time first (and location bonus)
        auto best = std::min_element(candidates.begin(), candidates.end(), [&](const Vehicle& a, const Vehicle& b) {
            double scoreA = a.estimatedResponseMin - (toLowerCopy(a.location) == locLow ? 2.0 : 0.0);
            double scoreB = b.estimatedResponseMin - (toLowerCopy(b.location) == locLow ? 2.0 : 0.0);
            if (scoreA != scoreB) return scoreA < scoreB;
            return a.id < b.id;
        });
        return best->id;
    }

    // Round Robin rotation across available candidate pool
    size_t idx = rrCursor_ % candidates.size();
    return candidates[idx].id;
}

bool FleetDispatchManager::dispatchIncidentRequest(int incidentId,
                                                   const std::string& type,
                                                   const std::string& location,
                                                   const std::string& severity,
                                                   const std::string& requirement,
                                                   IncomingDispatchRequest& outRecord) {
    DispatchCallback cb;
    bool assigned = false;

    {
        std::lock_guard<std::mutex> lock(mutex_);

        IncomingDispatchRequest req;
        req.requestId = nextRequestId_++;
        req.incidentId = incidentId;
        req.incidentType = type.empty() ? "General Emergency" : type;
        req.location = location;
        req.severity = severity;
        req.requiredVehicleType = requirement.empty() ? inferRequirementFromType(req.incidentType) : requirement;
        req.policyUsed = (policy_ == DISPATCH_ROUND_ROBIN) ? "Round Robin" : "SJF";
        req.timestamp = currentTimeStr();

        if (emergencyMode_ && priorityRankFromSeverity(req.severity) >= 3) {
            req.status = "Paused (Emergency Mode)";
            req.assignedVehicleId = 0;
            req.estimatedDurationMin = static_cast<int>(defaultResponseMinutesForType(req.requiredVehicleType));
            req.notes = "Paused low-priority dispatch during Coordinated Emergency Mode.";
            pendingRequests_.push_back(req);
        } else {
            int chosenVehicleId = selectBestAvailableVehicle(req.requiredVehicleType, req.location);
            if (chosenVehicleId > 0 && assignVehicleRecord(chosenVehicleId, incidentId, true)) {
                Vehicle chosen;
                getVehicleById(chosenVehicleId, chosen);
                req.status = "Dispatched";
                req.assignedVehicleId = chosenVehicleId;
                req.estimatedDurationMin = static_cast<int>(chosen.estimatedResponseMin);
                req.notes = "Assigned " + chosen.type + " #" + std::to_string(chosen.id) +
                            " (" + chosen.location + ") via " + req.policyUsed;
                if (policy_ == DISPATCH_ROUND_ROBIN) {
                    rrCursor_++;
                }
                assigned = true;
                sendResourceRequestFifo(incidentId, chosenVehicleId, req.requiredVehicleType);
            } else {
                req.status = "Waiting for Resources";
                req.assignedVehicleId = 0;
                req.estimatedDurationMin = static_cast<int>(defaultResponseMinutesForType(req.requiredVehicleType));
                req.notes = "No available vehicle for requirement (" + req.requiredVehicleType +
                            "); queued in Waiting for Resources.";
                pendingRequests_.push_back(req);
            }
        }

        dispatchHistory_.push_back(req);
        if (dispatchHistory_.size() > 300) {
            dispatchHistory_.erase(dispatchHistory_.begin());
        }
        outRecord = req;
        cb = callback_;
    }

    if (cb) cb(outRecord);
    return assigned;
}

bool FleetDispatchManager::processRawFifoMessage(const std::string& rawMessage,
                                                 IncomingDispatchRequest& outRecord,
                                                 std::string& errorOut) {
    int incId = 0;
    std::string type, location, severity, requirement;
    if (!parseStructuredDispatchMessage(rawMessage, incId, type, location, severity, requirement, errorOut)) {
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        totalFifoReceived_++;
    }

    dispatchIncidentRequest(incId, type, location, severity, requirement, outRecord);
    return true;
}

int FleetDispatchManager::retryWaitingRequests() {
    std::vector<IncomingDispatchRequest> toRetry;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (pendingRequests_.empty()) return 0;
        toRetry = pendingRequests_;
        pendingRequests_.clear();
    }

    // If SJF policy is active, retry shortest estimated duration first
    if (getPolicy() == DISPATCH_SJF) {
        std::stable_sort(toRetry.begin(), toRetry.end(),
                         [](const IncomingDispatchRequest& a, const IncomingDispatchRequest& b) {
                             return a.estimatedDurationMin < b.estimatedDurationMin;
                         });
    }

    int dispatchedCount = 0;
    for (const auto& item : toRetry) {
        IncomingDispatchRequest res;
        if (dispatchIncidentRequest(item.incidentId, item.incidentType, item.location,
                                    item.severity, item.requiredVehicleType, res)) {
            dispatchedCount++;
        }
    }
    return dispatchedCount;
}

bool FleetDispatchManager::releaseVehicleAndRetry(int vehicleId) {
    if (!releaseVehicleRecord(vehicleId)) {
        return false;
    }
    retryWaitingRequests();
    return true;
}

bool FleetDispatchManager::startFifoReceiver(const std::string& fifoPath, std::string* errorOut) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (receiverRunning_) return true;

    std::string err;
    if (!ensureFifoNode(fifoPath, err)) {
        if (errorOut) *errorOut = err;
        return false;
    }

    fifoPath_ = fifoPath;
    stopReceiver_ = false;
    int rc = ::pthread_create(&receiverThread_, nullptr, &FleetDispatchManager::receiverThreadEntry, this);
    if (rc != 0) {
        if (errorOut) *errorOut = std::string("pthread_create failed: ") + std::strerror(rc);
        return false;
    }
    receiverRunning_ = true;
    return true;
}

void FleetDispatchManager::stopFifoReceiver() {
    bool wasRunning = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!receiverRunning_) return;
        stopReceiver_ = true;
        wasRunning = true;
    }
    if (wasRunning) {
        ::pthread_join(receiverThread_, nullptr);
        std::lock_guard<std::mutex> lock(mutex_);
        receiverRunning_ = false;
    }
}

bool FleetDispatchManager::isFifoReceiverRunning() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return receiverRunning_;
}

void* FleetDispatchManager::receiverThreadEntry(void* arg) {
    static_cast<FleetDispatchManager*>(arg)->runReceiverLoop();
    return nullptr;
}

void FleetDispatchManager::runReceiverLoop() {
    int fd = ::open(fifoPath_.c_str(), O_RDONLY | O_NONBLOCK);
    std::string leftover;

    while (true) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (stopReceiver_) break;
        }

        if (fd == -1) {
            ::usleep(100000);
            fd = ::open(fifoPath_.c_str(), O_RDONLY | O_NONBLOCK);
            continue;
        }

        struct pollfd pfd {};
        pfd.fd = fd;
        pfd.events = POLLIN;

        int prc = ::poll(&pfd, 1, 150);
        if (prc > 0) {
            if (pfd.revents & POLLIN) {
                char buf[1024];
                ssize_t n = ::read(fd, buf, sizeof(buf));
                if (n > 0) {
                    leftover.append(buf, static_cast<size_t>(n));
                    size_t pos = 0;
                    while ((pos = leftover.find('\n')) != std::string::npos) {
                        std::string line = leftover.substr(0, pos);
                        leftover.erase(0, pos + 1);
                        IncomingDispatchRequest rec;
                        std::string err;
                        processRawFifoMessage(line, rec, err);
                    }
                    // Handle single-message writer that didn't append '\n'
                    if (!leftover.empty() && leftover.find("ID:") != std::string::npos) {
                        IncomingDispatchRequest rec;
                        std::string err;
                        if (processRawFifoMessage(leftover, rec, err)) {
                            leftover.clear();
                        }
                    }
                } else if (n == 0) {
                    // Writer closed FIFO: process any trailing buffer and reopen cleanly
                    if (!leftover.empty()) {
                        IncomingDispatchRequest rec;
                        std::string err;
                        processRawFifoMessage(leftover, rec, err);
                        leftover.clear();
                    }
                    ::close(fd);
                    fd = ::open(fifoPath_.c_str(), O_RDONLY | O_NONBLOCK);
                }
            } else if (pfd.revents & POLLHUP) {
                if (!leftover.empty()) {
                    IncomingDispatchRequest rec;
                    std::string err;
                    processRawFifoMessage(leftover, rec, err);
                    leftover.clear();
                }
                ::close(fd);
                fd = ::open(fifoPath_.c_str(), O_RDONLY | O_NONBLOCK);
            }
        }
    }

    if (fd != -1) {
        ::close(fd);
    }
}

std::vector<IncomingDispatchRequest> FleetDispatchManager::getPendingQueue() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return pendingRequests_;
}

std::vector<IncomingDispatchRequest> FleetDispatchManager::getDispatchHistory() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return dispatchHistory_;
}

FleetDispatchStatistics FleetDispatchManager::getStatistics() const {
    FleetDispatchStatistics stats;
    auto vehicles = getVehiclesSnapshot();
    stats.totalVehicles = static_cast<int>(vehicles.size());

    double sumResponse = 0.0;
    for (const auto& v : vehicles) {
        if (v.status == AVAILABLE) stats.availableVehicles++;
        else stats.assignedVehicles++;
        stats.completedDispatches += v.completedDispatches;
        sumResponse += v.estimatedResponseMin;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    stats.pendingRequests = static_cast<int>(pendingRequests_.size());
    stats.totalFifoMessagesReceived = totalFifoReceived_;

    if (!dispatchHistory_.empty()) {
        double sumHist = 0.0;
        int counted = 0;
        for (const auto& d : dispatchHistory_) {
            if (d.status == "Dispatched") {
                sumHist += d.estimatedDurationMin;
                counted++;
            }
        }
        stats.averageResponseTimeMin = counted > 0 ? (sumHist / counted) : 0.0;
    } else if (!vehicles.empty()) {
        stats.averageResponseTimeMin = sumResponse / static_cast<double>(vehicles.size());
    }

    return stats;
}

std::vector<FleetDispatchJob> FleetDispatchManager::buildActiveDispatchJobs() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<FleetDispatchJob> jobs;
    int idx = 0;
    for (const auto& r : pendingRequests_) {
        FleetDispatchJob j;
        j.jobId = r.requestId;
        j.incidentId = r.incidentId;
        j.label = r.incidentType + " (" + r.location + ")";
        j.location = r.location;
        j.requirement = r.requiredVehicleType;
        j.arrivalTime = idx * 2;
        j.burstTime = std::max(1, r.estimatedDurationMin);
        j.priority = priorityRankFromSeverity(r.severity);
        jobs.push_back(j);
        idx++;
    }
    return jobs;
}
