#ifndef DISPATCH_MANAGER_H
#define DISPATCH_MANAGER_H

#include "fleet.h"
#include "round_robin.h"
#include "sjf.h"

#include <functional>
#include <mutex>
#include <pthread.h>
#include <semaphore.h>
#include <string>
#include <sys/types.h>
#include <vector>

struct DispatchWorkerResult {
    bool success = false;
    pid_t parentPid = 0;
    pid_t childPid = 0;
    int exitCode = -1;
    std::string pipeOutput;
    std::string errorMessage;
};

#ifndef DISASTER_FIFO_PATH
#define DISASTER_FIFO_PATH "/tmp/disaster_incident_fifo"
#endif

#ifndef FLEET_RESOURCE_FIFO_PATH
#define FLEET_RESOURCE_FIFO_PATH "/tmp/disaster_fleet_resource_fifo"
#endif

struct DispatchExperimentPoint {
    int requestCount = 0;
    double rrAvgCompletionMin = 0.0;
    double sjfAvgCompletionMin = 0.0;
};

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

    // M1 & M2: Real fork() + execl() + anonymous pipe() + waitpid() dispatch worker
    DispatchWorkerResult runDispatchWorker(int incidentId,
                                           int vehicleId,
                                           const std::string& vehicleType,
                                           const std::string& location,
                                           const std::string& severity);
    void setWorkerExecutablePath(const std::string& path);
    int getAvailableDispatchSlots() const;

    // M4: Start detached team-monitoring pthread (PTHREAD_CREATE_DETACHED)
    bool startTeamMonitorThread();

    // M2: Named FIFO out (Fleet Dispatcher -> Resource Manager)
    bool sendResourceRequestFifo(int incidentId,
                                 int teamId,
                                 const std::string& resourceNeeds,
                                 const std::string& fifoPath = FLEET_RESOURCE_FIFO_PATH) const;

    // Group Extra Feature (Member 2): pause Low/Medium dispatches, prioritise Critical/High
    void setEmergencyMode(bool enabled);
    bool isEmergencyMode() const;

    // M6 Experiment: X = number of dispatch requests, Y = avg completion (turnaround) time
    std::vector<DispatchExperimentPoint> runDispatchExperiment(
        const std::vector<int>& requestCounts = {5, 10, 20, 40}) const;

    bool startFifoReceiver(const std::string& fifoPath = DISASTER_FIFO_PATH,
                           std::string* errorOut = nullptr);
    void stopFifoReceiver();
    bool isFifoReceiverRunning() const;

    void setDispatchCallback(DispatchCallback cb);

    std::vector<IncomingDispatchRequest> getPendingQueue() const;
    std::vector<IncomingDispatchRequest> getDispatchHistory() const;
    FleetDispatchStatistics getStatistics() const;

    std::vector<FleetDispatchJob> buildActiveDispatchJobs() const;

private:
    static void* receiverThreadEntry(void* arg);
    static void* teamMonitorThreadEntry(void* arg);
    void runReceiverLoop();

    int selectBestAvailableVehicle(const std::string& requirement, const std::string& location) const;

    mutable std::mutex mutex_;
    mutable sem_t dispatchCapacitySem_ {};
    bool semInitialized_ = false;
    std::string customWorkerPath_;
    bool monitorStarted_ = false;
    bool emergencyMode_ = false;
    static constexpr int MAX_DISPATCH_SLOTS = 8;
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
};

#endif
