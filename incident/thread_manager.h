#ifndef THREAD_MANAGER_H
#define THREAD_MANAGER_H

#include "incident.h"
#include <functional>
#include <pthread.h>
#include <semaphore.h>
#include <string>
#include <vector>

struct ThreadTelemetry {
    bool running = false;
    unsigned long intakeThreadId = 0;
    unsigned long processorThreadId = 0;
    size_t intakeStackSizeBytes = 0;
    int queueCapacity = 0;
    int currentQueueSize = 0;
    int stagingQueueSize = 0;
    int emptySlotsCount = 0;
    int filledSlotsCount = 0;
    long long submittedTotal = 0;
    long long processedTotal = 0;
    long long backpressureWaitCount = 0;
    bool priorityMode = true;
    bool runWorkerProcess = false;
};

class IncidentThreadManager {
public:
    using ProcessedCallback = std::function<void(int incidentId, bool workerOk, const std::string& info)>;

    static constexpr int QUEUE_CAPACITY = 12;
    static constexpr size_t CUSTOM_STACK_SIZE = 2 * 1024 * 1024;  // 2 MB non-default stack size

    IncidentThreadManager();
    ~IncidentThreadManager();

    IncidentThreadManager(const IncidentThreadManager&) = delete;
    IncidentThreadManager& operator=(const IncidentThreadManager&) = delete;

    bool start(std::string* errorOut = nullptr);
    void stop();

    bool submitIncidentForProcessing(int incidentId, std::string* errorOut = nullptr);
    void setPriorityMode(bool usePriority);
    void setRunWorkerProcess(bool runWorker);
    void setProcessedCallback(ProcessedCallback cb);

    ThreadTelemetry getTelemetry() const;

private:
    static void* intakeThreadEntry(void* arg);
    static void* processorThreadEntry(void* arg);

    void runIntakeLoop();
    void runProcessorLoop();

    bool running_ = false;
    bool stopRequested_ = false;
    bool priorityMode_ = true;
    bool runWorkerProcess_ = false;

    pthread_t intakeThread_ {};
    pthread_t processorThread_ {};
    size_t configuredStackSize_ = 0;

    mutable pthread_mutex_t queueMutex_ {};
    pthread_cond_t intakeCond_ {};
    sem_t emptySlots_ {};
    sem_t filledSlots_ {};
    bool syncInitialized_ = false;

    std::vector<int> stagingQueue_;
    std::vector<Incident> sharedQueue_;

    long long submittedTotal_ = 0;
    long long processedTotal_ = 0;
    long long backpressureWaitCount_ = 0;

    ProcessedCallback callback_;
};

#endif
