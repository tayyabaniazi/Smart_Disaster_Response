#pragma once
// ResourceRuntime: the OS side of Module 3, used by the resource_manager
// process. See resources/README.md, "Runtime", for the full picture.
//
//   M1  every request runs Banker + RAG in an allocation_worker child
//       (fork + exec), reaped with waitpid            -> worker_runner.cpp
//   M2  pipe worker -> manager; FIFO Fleet -> Resource (read);
//       FIFO Resource -> Incident (write)
//   M3  SIGUSR1 low-stock alert, SIGINT clean shutdown, SIGUSR2 emergency
//   M4  inventory thread (default attributes), allocation-update threads
//       (non-default scheduling attribute), dispatch-listener and signal threads
//   M5  sem_t allocation slots; pthread_mutex_t on inventory and shelter counts
#include "common/communication/fifo_io.h"
#include "common/communication/fifo_protocol.h"
#include <atomic>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <pthread.h>
#include <semaphore.h>
#include <set>
#include <string>
#include <sys/types.h>
#include <vector>

namespace relief {

struct StockItem {
    std::string name;    // "water", "food", "medical", ...
    int available = 0;   // free units right now
    int minimum = 0;     // low-stock threshold
    bool essential = false;  // food, water, medical: reserved in emergency mode
    int reserved = 0;    // units kept back for Critical incidents (emergency)
};

struct ShelterSpace {
    std::string id;
    int capacity = 0;
    int occupied = 0;
};

struct AllocationRequest {
    int incidentId = 0;
    int teamId = 0;
    std::string severity = "Medium";
    std::string location;
    ResourceNeeds needs;    // wanted now; "shelter" = shelter places
    ResourceNeeds maximum;  // worst-case claim, at least `needs`
    std::string source = "manual";
};

struct AllocationOutcome {
    int incidentId = 0;
    std::string status;  // ALLOCATED, UNAVAILABLE, DEFERRED, FAILED
    std::string detail;
    std::string shelter;
    pid_t workerPid = 0;
    int workerExit = -1;
    int workerSignal = 0;
    long long workerMicros = 0;
    int thread = -1;  // allocation thread index
};

struct RuntimeConfig {
    int allocatorThreads = 4;  // more threads than slots, so the semaphore really blocks
    int allocationSlots = 3;   // at most 3 workers at once
    bool listenForDispatches = true;
    bool handleSignals = true;
    std::string dispatchFifo = RESOURCE_DISPATCH_FIFO_PATH;
    std::string statusFifo = RESOURCE_STATUS_FIFO_PATH;
    double emergencyReserve = 0.30;  // share of essential stock kept for Critical
    int inventoryScanMs = 1000;
};

struct ThreadInfo {
    std::string role;
    unsigned long id = 0;
    std::string policy;  // what the kernel reports, e.g. SCHED_BATCH
    std::string attribute;  // how it was created
};

struct RuntimeTelemetry {
    pid_t pid = 0, pgid = 0;
    std::vector<ThreadInfo> threads;
    int freeSlots = 0, activeWorkers = 0, maxConcurrentWorkers = 0, queued = 0;
    long long granted = 0, refused = 0, workerRuns = 0, workerFailures = 0;
    long long fifoReceived = 0, fifoDelivered = 0, fifoUndelivered = 0;
    int lowStockSignals = 0, shutdownSignals = 0, emergencySignals = 0;
    bool emergency = false;
};

class ResourceRuntime {
  public:
    // Called from several threads, one call at a time: kind + text.
    using EventSink = std::function<void(const std::string &kind, const std::string &text)>;

    explicit ResourceRuntime(RuntimeConfig config = {});
    ~ResourceRuntime();
    ResourceRuntime(const ResourceRuntime &) = delete;
    ResourceRuntime &operator=(const ResourceRuntime &) = delete;

    void setEventSink(EventSink sink);
    void addStock(const StockItem &item);  // adds, or replaces by name
    void addShelter(const ShelterSpace &shelter);

    bool start(std::string &error);
    void stop();  // joins threads, kills and reaps workers, removes FIFOs
    bool running() const { return running_; }
    bool shutdownRequested() const { return shutdownRequested_; }

    void submit(const AllocationRequest &request);
    bool release(int incidentId);
    void setEmergency(bool on);
    bool waitIdle(int timeoutMs);  // queue empty and no request in progress

    std::vector<StockItem> stock() const;
    std::vector<ShelterSpace> shelters() const;
    std::vector<AllocationOutcome> outcomes() const;
    RuntimeTelemetry telemetry() const;

  private:
    struct Claim {  // one incident = one Banker client
        std::map<std::string, int> maximum, allocation;
        std::string shelter;
        int places = 0;
    };
    struct ThreadArg {
        ResourceRuntime *self;
        int index;
        bool switchToBatch;
    };

    static void *allocatorEntry(void *arg);
    static void *inventoryEntry(void *arg);
    static void *listenerEntry(void *arg);
    static void *signalEntry(void *arg);
    bool createAllocator(int index, std::string &error);
    void recordThread(const std::string &role, const std::string &attribute);

    void allocatorLoop(int index);
    void inventoryLoop();
    void listenerLoop();
    void signalLoop();
    void process(const AllocationRequest &request, int index);
    void finish(AllocationOutcome outcome, bool granted);
    void reportLowStock();
    void emit(const std::string &kind, const std::string &text);
    void sendStatus(const ResourceStatusMessage &message);

    RuntimeConfig cfg_;
    EventSink sink_;
    std::mutex sinkMutex_;

    // Spec M5 mutex: guards stock_, shelters_, claims_, emergency_, alerted_.
    mutable pthread_mutex_t inventoryMutex_;
    std::vector<StockItem> stock_;
    std::vector<ShelterSpace> shelters_;
    std::map<int, Claim> claims_;
    bool emergency_ = false;
    std::set<std::string> alerted_;

    // Request queue: its own lock and condition variable, so idle
    // allocation threads sleep instead of spinning.
    mutable pthread_mutex_t queueMutex_;
    pthread_cond_t queueCond_;
    std::deque<AllocationRequest> queue_;
    int busy_ = 0;
    bool stopping_ = false;

    // Spec M5 semaphore: free allocation slots (concurrent workers).
    sem_t slots_;

    FifoLineReader dispatchReader_;  // opened in start(), read by the listener thread
    std::vector<pthread_t> allocators_;
    pthread_t inventoryThread_{}, listenerThread_{}, signalThread_{};
    bool haveInventory_ = false, haveListener_ = false, haveSignal_ = false;

    std::atomic<bool> running_{false}, stop_{false}, shutdownRequested_{false};
    std::atomic<int> activeWorkers_{0}, maxWorkers_{0};

    mutable std::mutex infoMutex_;  // bookkeeping below, not inventory
    std::vector<ThreadInfo> threads_;
    std::vector<AllocationOutcome> outcomes_;
    std::set<pid_t> workerPids_;
    std::vector<std::string> shortages_;  // denials waiting for the SIGUSR1 report
    std::vector<std::string> lowStock_;   // newly low items waiting for it
    long long granted_ = 0, refused_ = 0, workerRuns_ = 0, workerFailures_ = 0;
    long long fifoReceived_ = 0, fifoDelivered_ = 0, fifoUndelivered_ = 0;
};

} // namespace relief
