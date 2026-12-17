#include "fifo_manager.h"
#include "../common/logging/event_logger.h"

#include <cerrno>
#include <chrono>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>

using namespace std;

namespace {
std::mutex gFifoHistoryMutex;
std::vector<FifoTransferResult> gFifoHistory;

string nowTimeStr() {
    auto now = std::chrono::system_clock::now();
    std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tmBuf {};
    localtime_r(&t, &tmBuf);
    std::ostringstream oss;
    oss << std::put_time(&tmBuf, "%H:%M:%S");
    return oss.str();
}

void pushHistory(const FifoTransferResult& r) {
    std::lock_guard<std::mutex> lock(gFifoHistoryMutex);
    gFifoHistory.push_back(r);
    if (gFifoHistory.size() > 200) {
        gFifoHistory.erase(gFifoHistory.begin());
    }
}
}  // namespace

bool ensureDisasterFifoExists(const char* fifoPath, std::string& errorOut) {
    struct stat st {};
    if (::lstat(fifoPath, &st) == 0) {
        if (!S_ISFIFO(st.st_mode)) {
            errorOut = std::string("Path exists and is not a named FIFO: ") + fifoPath;
            return false;
        }
        return true;
    }

    if (::mkfifo(fifoPath, 0666) == -1 && errno != EEXIST) {
        errorOut = std::string("mkfifo failed for ") + fifoPath + ": " + std::strerror(errno);
        return false;
    }

    if (::lstat(fifoPath, &st) == 0 && !S_ISFIFO(st.st_mode)) {
        errorOut = std::string("Created path is not a FIFO: ") + fifoPath;
        return false;
    }
    return true;
}

FifoTransferResult sendIncidentToFleetDetailed(const Incident& incident, const char* fifoPath) {
    FifoTransferResult res;
    res.fifoPath = fifoPath;
    res.timestamp = nowTimeStr();

    std::string err;
    if (!ensureDisasterFifoExists(fifoPath, err)) {
        res.errorMessage = err;
        EventLogger::instance().log("IPC", "ERROR", err);
        pushHistory(res);
        return res;
    }

    int fd = ::open(fifoPath, O_WRONLY | O_NONBLOCK);
    if (fd == -1) {
        if (errno == ENXIO) {
            res.errorMessage = std::string("Fleet Dispatcher receiver is offline (no reader on ") + fifoPath + ").";
        } else {
            res.errorMessage = std::string("Failed to open FIFO ") + fifoPath + ": " + std::strerror(errno);
        }
        EventLogger::instance().log("IPC", "WARN", res.errorMessage);
        pushHistory(res);
        return res;
    }

    FifoIncidentMessage msg;
    msg.incidentId = incident.id;
    msg.type = incident.type;
    msg.location = incident.location;
    msg.severity = getPriorityName(incident.priority);
    msg.requirement = inferVehicleRequirement(incident.type);

    res.payload = serializeFifoMessage(msg);

    size_t written = 0;
    while (written < res.payload.size()) {
        ssize_t n = ::write(fd, res.payload.c_str() + written, res.payload.size() - written);
        if (n < 0) {
            if (errno == EINTR) continue;
            res.errorMessage = std::string("FIFO write failed: ") + std::strerror(errno);
            ::close(fd);
            EventLogger::instance().log("IPC", "ERROR", res.errorMessage);
            pushHistory(res);
            return res;
        }
        written += static_cast<size_t>(n);
    }

    ::close(fd);
    res.success = true;
    EventLogger::instance().log(
        "IPC", "INFO",
        "Sent Incident #" + to_string(incident.id) + " via FIFO (" + fifoPath + "): req=" + msg.requirement
    );
    pushHistory(res);
    return res;
}

bool sendIncidentToFleet(const Incident& incident) {
    return sendIncidentToFleetDetailed(incident, DISASTER_FIFO_PATH).success;
}

std::vector<FifoTransferResult> getFifoSendHistory() {
    std::lock_guard<std::mutex> lock(gFifoHistoryMutex);
    return gFifoHistory;
}
