#include "resource_status_receiver.h"
#include "../common/communication/fifo_io.h"
#include "../common/logging/event_logger.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <ctime>
#include <iomanip>
#include <map>
#include <mutex>
#include <pthread.h>
#include <sstream>

namespace {
std::mutex gMutex;  // guards the fields below
std::vector<ResourceStatusRecord> gHistory;
std::map<int, std::string> gLatest;
long long gCount = 0;
std::string gPath;
pthread_t gThread{};
bool gRunning = false;
std::atomic<bool> gStop{false};
FifoLineReader gReader;  // only the receiver thread uses it after start

std::string nowTime() {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_r(&t, &tm);
    std::ostringstream o;
    o << std::put_time(&tm, "%H:%M:%S");
    return o.str();
}

void* receiverLoop(void*) {
    FifoLineReader& reader = gReader;
    while (!gStop) {
        std::vector<std::string> lines;
        if (!reader.poll(250, lines)) continue;
        for (const auto& line : lines) {
            ResourceStatusRecord rec;
            std::string err;
            if (!parseResourceStatus(line, rec.message, err)) {
                EventLogger::instance().log("IPC", "WARN", "Ignored bad Resource FIFO line: " + line);
                continue;
            }
            rec.timestamp = nowTime();
            const auto& m = rec.message;
            bool problem = m.status == "UNAVAILABLE" || m.status == "DEFERRED" || m.status == "FAILED" ||
                           m.status == "SHORTAGE" || m.status == "LOW_STOCK" || m.status == "SHELTER_LIMIT";
            EventLogger::instance().log(
                "IPC", problem ? "WARN" : "INFO",
                "Resource Manager -> Incident" +
                    (m.incidentId ? " #" + std::to_string(m.incidentId) : std::string(" (system)")) + ": " +
                    m.status + (m.detail.empty() ? "" : " - " + m.detail));
            std::lock_guard<std::mutex> lock(gMutex);
            gHistory.push_back(rec);
            if (gHistory.size() > 300) gHistory.erase(gHistory.begin());
            if (m.incidentId > 0) gLatest[m.incidentId] = m.status;
            ++gCount;
        }
    }
    return nullptr;
}
}  // namespace

bool startResourceStatusReceiver(const std::string& fifoPath, std::string* errorOut) {
    std::lock_guard<std::mutex> lock(gMutex);
    if (gRunning) return true;
    gPath = fifoPath;
    gStop = false;
    // The Resource Manager owns this FIFO. If it is already running, open now
    // so its next message is not refused; otherwise poll() opens it later.
    gReader.setPath(fifoPath, false);
    gReader.open();
    int rc = ::pthread_create(&gThread, nullptr, receiverLoop, nullptr);
    if (rc != 0) {
        if (errorOut) *errorOut = std::string("pthread_create failed: ") + std::strerror(rc);
        return false;
    }
    gRunning = true;
    EventLogger::instance().log("IPC", "INFO", "Listening for Resource Manager status on " + fifoPath);
    return true;
}

void stopResourceStatusReceiver() {
    {
        std::lock_guard<std::mutex> lock(gMutex);
        if (!gRunning) return;
        gRunning = false;
    }
    gStop = true;
    ::pthread_join(gThread, nullptr);
    gReader.close();
}

bool isResourceStatusReceiverRunning() {
    std::lock_guard<std::mutex> lock(gMutex);
    return gRunning;
}

std::vector<ResourceStatusRecord> getResourceStatusHistory() {
    std::lock_guard<std::mutex> lock(gMutex);
    return gHistory;
}

std::string getLatestResourceStatus(int incidentId) {
    std::lock_guard<std::mutex> lock(gMutex);
    auto it = gLatest.find(incidentId);
    return it == gLatest.end() ? "" : it->second;
}

long long getResourceStatusCount() {
    std::lock_guard<std::mutex> lock(gMutex);
    return gCount;
}
