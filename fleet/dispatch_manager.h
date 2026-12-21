#ifndef DISPATCH_MANAGER_H
#define DISPATCH_MANAGER_H

#include "fleet.h"
#include "round_robin.h"
#include "sjf.h"
#include "../common/communication/fifo_protocol.h"

#include <functional>
#include <mutex>
#include <pthread.h>
#include <string>
#include <vector>

#ifndef DISASTER_FIFO_PATH
#define DISASTER_FIFO_PATH "/tmp/disaster_incident_fifo"
#endif

enum DispatchPolicy {
    DISPATCH_ROUND_ROBIN = 0,
    DISPATCH_SJF = 1
};

struct IncomingDispatchRequest {
    int requestId = 0;
    int incidentId = 0;
    std::string incidentType;
    std::string location;
    std::string severity;
    std::string requiredVehicleType;
    int estimatedDurationMin = 8;
    std::string status;  // "Dispatched", "Waiting for Resources", "Rejected"
    int assignedVehicleId = 0;
    std::string policyUsed;
    std::string timestamp;
    std::string notes;
};

// One message forwarded to the Resource Manager (Fleet -> Resource FIFO).
struct ResourceForwardRecord {
    std::string timestamp;
    int incidentId = 0;
    int teamId = 0;
    bool completed = false;  // false: needs for a new assignment; true: team released
    bool delivered = false;
    std::string payload;
    std::string error;
};

struct FleetDispatchStatistics {
    int totalVehicles = 0;
    int availableVehicles = 0;
    int assignedVehicles = 0;
    int completedDispatches = 0;
    int pendingRequests = 0;
    int totalFifoMessagesReceived = 0;
    double averageResponseTimeMin = 0.0;
};

class FleetDispatchManager {
public:
    using DispatchCallback = std::function<void(const IncomingDispatchRequest&)>;

    FleetDispatchManager();
    ~FleetDispatchManager();

    FleetDispatchManager(const FleetDispatchManager&) = delete;
    FleetDispatchManager& operator=(const FleetDispatchManager&) = delete;

    void setPolicy(DispatchPolicy policy);
    DispatchPolicy getPolicy() const;
    void setTimeQuantum(int quantum);
    int getTimeQuantum() const;

    bool processRawFifoMessage(const std::string& rawMessage,
                               IncomingDispatchRequest& outRecord,
                               std::string& errorOut);

    bool dispatchIncidentRequest(int incidentId,
                                 const std::string& type,
                                 const std::string& location,
                                 const std::string& severity,
                                 const std::string& requirement,
                                 IncomingDispatchRequest& outRecord);

    int retryWaitingRequests();
    bool releaseVehicleAndRetry(int vehicleId);

    bool startFifoReceiver(const std::string& fifoPath = DISASTER_FIFO_PATH,
                           std::string* errorOut = nullptr);
    void stopFifoReceiver();
    bool isFifoReceiverRunning() const;

    void setDispatchCallback(DispatchCallback cb);

    // After each assignment, send the incident, team and estimated supplies to
    // the Resource Manager; when a team is released, tell it the incident is
    // complete. On by default. The FIFO is never created here: if it is missing
    // the Resource Manager is not running and the message is only logged.
    void setResourceForwarding(bool enabled, const std::string& fifoPath = RESOURCE_DISPATCH_FIFO_PATH);
    std::vector<ResourceForwardRecord> getResourceForwardHistory() const;

    std::vector<IncomingDispatchRequest> getPendingQueue() const;
    std::vector<IncomingDispatchRequest> getDispatchHistory() const;
    FleetDispatchStatistics getStatistics() const;

    std::vector<FleetDispatchJob> buildActiveDispatchJobs() const;

private:
    static void* receiverThreadEntry(void* arg);
    void runReceiverLoop();

    ResourceForwardRecord forwardToResources(const IncomingDispatchRequest& req, bool completed);

    int selectBestAvailableVehicle(const std::string& requirement, const std::string& location) const;

    mutable std::mutex mutex_;
    DispatchPolicy policy_ = DISPATCH_ROUND_ROBIN;
    int timeQuantum_ = 4;
    int nextRequestId_ = 1;
    int totalFifoReceived_ = 0;
    size_t rrCursor_ = 0;

    std::vector<IncomingDispatchRequest> pendingRequests_;
    std::vector<IncomingDispatchRequest> dispatchHistory_;

    bool receiverRunning_ = false;
    bool stopReceiver_ = false;
    std::string fifoPath_ = DISASTER_FIFO_PATH;
    pthread_t receiverThread_ {};
    DispatchCallback callback_;

    bool forwardResources_ = true;
    std::string resourceFifoPath_ = RESOURCE_DISPATCH_FIFO_PATH;
    std::vector<ResourceForwardRecord> resourceForwardHistory_;
};

#endif
