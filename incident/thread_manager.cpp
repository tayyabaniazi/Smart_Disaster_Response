#include "thread_manager.h"
#include "process_manager.h"
#include "signal_manager.h"
#include "../common/logging/event_logger.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <unistd.h>

IncidentThreadManager::IncidentThreadManager() = default;

IncidentThreadManager::~IncidentThreadManager() {
    stop();
}

bool IncidentThreadManager::start(std::string* errorOut) {
    if (running_) return true;

    if (::pthread_mutex_init(&queueMutex_, nullptr) != 0) {
        if (errorOut) *errorOut = "pthread_mutex_init failed";
        return false;
    }
    if (::pthread_cond_init(&intakeCond_, nullptr) != 0) {
        ::pthread_mutex_destroy(&queueMutex_);
        if (errorOut) *errorOut = "pthread_cond_init failed";
        return false;
    }
    if (::sem_init(&emptySlots_, 0, QUEUE_CAPACITY) != 0) {
        ::pthread_cond_destroy(&intakeCond_);
        ::pthread_mutex_destroy(&queueMutex_);
        if (errorOut) *errorOut = std::string("sem_init(emptySlots) failed: ") + std::strerror(errno);
        return false;
    }
    if (::sem_init(&filledSlots_, 0, 0) != 0) {
        ::sem_destroy(&emptySlots_);
        ::pthread_cond_destroy(&intakeCond_);
        ::pthread_mutex_destroy(&queueMutex_);
        if (errorOut) *errorOut = std::string("sem_init(filledSlots) failed: ") + std::strerror(errno);
        return false;
    }
    syncInitialized_ = true;
    stopRequested_ = false;
    stagingQueue_.clear();
    sharedQueue_.clear();

    pthread_attr_t intakeAttr;
    if (::pthread_attr_init(&intakeAttr) != 0) {
        stop();
        if (errorOut) *errorOut = "pthread_attr_init failed";
        return false;
    }

    int stackRc = ::pthread_attr_setstacksize(&intakeAttr, CUSTOM_STACK_SIZE);
    if (stackRc != 0) {
        ::pthread_attr_destroy(&intakeAttr);
        stop();
        if (errorOut) *errorOut = std::string("pthread_attr_setstacksize failed: ") + std::strerror(stackRc);
        return false;
    }
    ::pthread_attr_getstacksize(&intakeAttr, &configuredStackSize_);

    int rc1 = ::pthread_create(&intakeThread_, &intakeAttr, &IncidentThreadManager::intakeThreadEntry, this);
    ::pthread_attr_destroy(&intakeAttr);
    if (rc1 != 0) {
        stop();
        if (errorOut) *errorOut = std::string("Failed to create intake thread: ") + std::strerror(rc1);
        return false;
    }

    int rc2 = ::pthread_create(&processorThread_, nullptr, &IncidentThreadManager::processorThreadEntry, this);
    if (rc2 != 0) {
        ::pthread_mutex_lock(&queueMutex_);
        stopRequested_ = true;
        ::pthread_cond_broadcast(&intakeCond_);
        ::pthread_mutex_unlock(&queueMutex_);
        ::sem_post(&emptySlots_);
        ::pthread_join(intakeThread_, nullptr);
        stop();
        if (errorOut) *errorOut = std::string("Failed to create processor thread: ") + std::strerror(rc2);
        return false;
    }

    running_ = true;
    EventLogger::instance().log(
        "THREAD", "INFO",
        "Started Intake Thread (non-default stack=" + std::to_string(configuredStackSize_ / 1024) +
            " KB) & Queue Processor Thread with mutex + semaphores (cap=" + std::to_string(QUEUE_CAPACITY) + ")."
    );
    return true;
}

void IncidentThreadManager::stop() {
    if (!syncInitialized_ && !running_) return;

    if (running_) {
        ::pthread_mutex_lock(&queueMutex_);
        stopRequested_ = true;
        ::pthread_cond_broadcast(&intakeCond_);
        ::pthread_mutex_unlock(&queueMutex_);

        // Wake either thread if blocked on semaphore wait
        ::sem_post(&emptySlots_);
        ::sem_post(&filledSlots_);

        ::pthread_join(intakeThread_, nullptr);
        ::pthread_join(processorThread_, nullptr);
        running_ = false;
        EventLogger::instance().log("THREAD", "INFO", "Intake and Queue Processor threads joined and stopped cleanly.");
    }

    if (syncInitialized_) {
        ::sem_destroy(&filledSlots_);
        ::sem_destroy(&emptySlots_);
        ::pthread_cond_destroy(&intakeCond_);
        ::pthread_mutex_destroy(&queueMutex_);
        syncInitialized_ = false;
    }
}

bool IncidentThreadManager::submitIncidentForProcessing(int incidentId, std::string* errorOut) {
    if (!running_) {
        if (errorOut) *errorOut = "Thread manager is not running.";
        return false;
    }
    Incident inc;
    if (!getIncidentById(incidentId, inc)) {
        if (errorOut) *errorOut = "Incident #" + std::to_string(incidentId) + " does not exist.";
        return false;
    }

    ::pthread_mutex_lock(&queueMutex_);
    if (stopRequested_) {
        ::pthread_mutex_unlock(&queueMutex_);
        if (errorOut) *errorOut = "System is shutting down.";
        return false;
    }
    stagingQueue_.push_back(incidentId);
    submittedTotal_++;
    ::pthread_cond_signal(&intakeCond_);
    ::pthread_mutex_unlock(&queueMutex_);
    return true;
}

void IncidentThreadManager::setPriorityMode(bool usePriority) {
    if (!syncInitialized_) {
        priorityMode_ = usePriority;
        return;
    }
    ::pthread_mutex_lock(&queueMutex_);
    priorityMode_ = usePriority;
    ::pthread_mutex_unlock(&queueMutex_);
}

void IncidentThreadManager::setRunWorkerProcess(bool runWorker) {
    if (!syncInitialized_) {
        runWorkerProcess_ = runWorker;
        return;
    }
    ::pthread_mutex_lock(&queueMutex_);
    runWorkerProcess_ = runWorker;
    ::pthread_mutex_unlock(&queueMutex_);
}

void IncidentThreadManager::setProcessedCallback(ProcessedCallback cb) {
    if (!syncInitialized_) {
        callback_ = std::move(cb);
        return;
    }
    ::pthread_mutex_lock(&queueMutex_);
    callback_ = std::move(cb);
    ::pthread_mutex_unlock(&queueMutex_);
}

ThreadTelemetry IncidentThreadManager::getTelemetry() const {
    ThreadTelemetry t;
    t.running = running_;
    t.queueCapacity = QUEUE_CAPACITY;
    t.intakeStackSizeBytes = configuredStackSize_;

    if (!syncInitialized_) return t;

    ::pthread_mutex_lock(&queueMutex_);
    t.intakeThreadId = static_cast<unsigned long>(intakeThread_);
    t.processorThreadId = static_cast<unsigned long>(processorThread_);
    t.currentQueueSize = static_cast<int>(sharedQueue_.size());
    t.stagingQueueSize = static_cast<int>(stagingQueue_.size());
    t.submittedTotal = submittedTotal_;
    t.processedTotal = processedTotal_;
    t.backpressureWaitCount = backpressureWaitCount_;
    t.priorityMode = priorityMode_;
    t.runWorkerProcess = runWorkerProcess_;
    ::pthread_mutex_unlock(&queueMutex_);

    int emptyVal = 0, filledVal = 0;
    ::sem_getvalue(const_cast<sem_t*>(&emptySlots_), &emptyVal);
    ::sem_getvalue(const_cast<sem_t*>(&filledSlots_), &filledVal);
    t.emptySlotsCount = emptyVal;
    t.filledSlotsCount = filledVal;

    return t;
}

void* IncidentThreadManager::intakeThreadEntry(void* arg) {
    static_cast<IncidentThreadManager*>(arg)->runIntakeLoop();
    return nullptr;
}

void* IncidentThreadManager::processorThreadEntry(void* arg) {
    static_cast<IncidentThreadManager*>(arg)->runProcessorLoop();
    return nullptr;
}

void IncidentThreadManager::runIntakeLoop() {
    while (true) {
        int nextId = 0;

        ::pthread_mutex_lock(&queueMutex_);
        while (stagingQueue_.empty() && !stopRequested_) {
            ::pthread_cond_wait(&intakeCond_, &queueMutex_);
        }
        if (stopRequested_ && stagingQueue_.empty()) {
            ::pthread_mutex_unlock(&queueMutex_);
            break;
        }
        nextId = stagingQueue_.front();
        stagingQueue_.erase(stagingQueue_.begin());
        ::pthread_mutex_unlock(&queueMutex_);

        Incident inc;
        if (!getIncidentById(nextId, inc)) {
            EventLogger::instance().log("THREAD", "WARN",
                                         "Intake thread skipped missing Incident #" + std::to_string(nextId));
            continue;
        }

        // Semaphore producer synchronization: wait if shared queue is at capacity
        if (::sem_trywait(&emptySlots_) != 0) {
            if (errno == EAGAIN) {
                ::pthread_mutex_lock(&queueMutex_);
                backpressureWaitCount_++;
                ::pthread_mutex_unlock(&queueMutex_);
                EventLogger::instance().log(
                    "SYNC", "WARN",
                    "Shared queue full (capacity=" + std::to_string(QUEUE_CAPACITY) +
                        "): Intake thread blocking on emptySlots semaphore."
                );
                while (::sem_wait(&emptySlots_) == -1 && errno == EINTR) {}
            } else {
                break;
            }
        }

        ::pthread_mutex_lock(&queueMutex_);
        if (stopRequested_) {
            ::pthread_mutex_unlock(&queueMutex_);
            ::sem_post(&emptySlots_);
            break;
        }
        sharedQueue_.push_back(inc);
        ::pthread_mutex_unlock(&queueMutex_);

        ::sem_post(&filledSlots_);

        if (inc.priority == CRITICAL || inc.priority == HIGH) {
            sendPriorityAlert();
        }
        EventLogger::instance().log(
            "SYNC", "INFO",
            "Intake thread enqueued Incident #" + std::to_string(inc.id) + " into bounded shared queue."
        );
    }
}

void IncidentThreadManager::runProcessorLoop() {
    while (true) {
        while (::sem_wait(&filledSlots_) == -1 && errno == EINTR) {}

        Incident job;
        bool useWorker = false;
        bool prioMode = true;
        ProcessedCallback cb;

        ::pthread_mutex_lock(&queueMutex_);
        if (stopRequested_ && sharedQueue_.empty()) {
            ::pthread_mutex_unlock(&queueMutex_);
            break;
        }
        if (sharedQueue_.empty()) {
            ::pthread_mutex_unlock(&queueMutex_);
            continue;
        }

        prioMode = priorityMode_;
        useWorker = runWorkerProcess_;
        cb = callback_;

        size_t chosenIdx = 0;
        if (prioMode) {
            for (size_t i = 1; i < sharedQueue_.size(); i++) {
                if (static_cast<int>(sharedQueue_[i].priority) <
                    static_cast<int>(sharedQueue_[chosenIdx].priority)) {
                    chosenIdx = i;
                }
            }
        }
        job = sharedQueue_[chosenIdx];
        sharedQueue_.erase(sharedQueue_.begin() + static_cast<long>(chosenIdx));
        ::pthread_mutex_unlock(&queueMutex_);

        // Release slot in bounded queue
        ::sem_post(&emptySlots_);

        // Real processing work under thread-safe status update
        updateIncidentStatusById(job.id, IN_PROGRESS);

        bool workerOk = true;
        std::string info = "Processed by Queue Processor Thread (" +
                           std::string(prioMode ? "Priority" : "FCFS") + ")";

        if (useWorker) {
            auto procRes = runIncidentWorkerDetailed(job);
            workerOk = procRes.success;
            if (procRes.success) {
                info = "Worker PID=" + std::to_string(procRes.childPid) + " completed in " +
                       std::to_string(procRes.durationMs) + " ms";
            } else {
                info = "Worker error: " + procRes.errorMessage;
            }
        } else {
            // Brief realistic processing delay (20ms) so concurrency is observable without lagging
            ::usleep(20000);
        }

        ::pthread_mutex_lock(&queueMutex_);
        processedTotal_++;
        ::pthread_mutex_unlock(&queueMutex_);

        EventLogger::instance().log(
            "THREAD", workerOk ? "INFO" : "WARN",
            "Queue Processor completed Incident #" + std::to_string(job.id) + ": " + info
        );

        if (cb) {
            cb(job.id, workerOk, info);
        }
    }
}
