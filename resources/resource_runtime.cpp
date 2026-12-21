#include "resource_runtime.h"
#include "allocation_protocol.h"
#include "common/communication/fifo_io.h"
#include "resource_signals.h"
#include "worker_runner.h"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstring>
#include <csignal>
#include <ctime>
#include <poll.h>
#include <sched.h>
#include <unistd.h>

namespace relief {
namespace {
std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

std::string policyName(int policy) {
    switch (policy) {
    case SCHED_OTHER: return "SCHED_OTHER";
    case SCHED_FIFO: return "SCHED_FIFO";
    case SCHED_RR: return "SCHED_RR";
    case SCHED_BATCH: return "SCHED_BATCH";
    case SCHED_IDLE: return "SCHED_IDLE";
    default: return "policy " + std::to_string(policy);
    }
}

std::string currentPolicy() {
    int policy = 0;
    sched_param param{};
    pthread_getschedparam(pthread_self(), &policy, &param);
    return policyName(policy) + " priority " + std::to_string(param.sched_priority);
}

// RAII lock for the pthread mutexes, so every early return unlocks.
struct Lock {
    pthread_mutex_t &m;
    explicit Lock(pthread_mutex_t &mutex) : m(mutex) { pthread_mutex_lock(&m); }
    ~Lock() { pthread_mutex_unlock(&m); }
};

std::string describe(const std::vector<std::string> &names, const std::vector<int> &units) {
    std::string out;
    for (size_t j = 0; j < names.size(); ++j)
        if (units[j] > 0) out += (out.empty() ? "" : ", ") + names[j] + " " + std::to_string(units[j]);
    return out;
}
} // namespace

ResourceRuntime::ResourceRuntime(RuntimeConfig config) : cfg_(std::move(config)) {
    cfg_.allocatorThreads = std::max(1, cfg_.allocatorThreads);
    cfg_.allocationSlots = std::max(1, cfg_.allocationSlots);
    pthread_mutex_init(&inventoryMutex_, nullptr);
    pthread_mutex_init(&queueMutex_, nullptr);
    pthread_cond_init(&queueCond_, nullptr);
}

ResourceRuntime::~ResourceRuntime() {
    stop();
    pthread_cond_destroy(&queueCond_);
    pthread_mutex_destroy(&queueMutex_);
    pthread_mutex_destroy(&inventoryMutex_);
}

void ResourceRuntime::setEventSink(EventSink sink) {
    std::lock_guard<std::mutex> lock(sinkMutex_);
    sink_ = std::move(sink);
}

void ResourceRuntime::emit(const std::string &kind, const std::string &text) {
    std::lock_guard<std::mutex> lock(sinkMutex_);
    if (sink_) sink_(kind, text);
}

// `item.available` is what is free outside this runtime (the GUI's database
// figure). Units this runtime has already reserved for incidents are
// subtracted, so a resync never hands the same units out twice.
void ResourceRuntime::addStock(const StockItem &item) {
    Lock lock(inventoryMutex_);
    StockItem copy = item;
    copy.name = lower(copy.name);
    int held = 0;
    for (auto &claim : claims_) {
        auto it = claim.second.allocation.find(copy.name);
        if (it != claim.second.allocation.end()) held += it->second;
    }
    copy.available = std::max(0, copy.available - held);
    for (auto &s : stock_)
        if (s.name == copy.name) {
            copy.reserved = std::min(s.reserved, copy.available);  // keep an emergency reserve
            if (emergency_ && copy.essential && !s.reserved)
                copy.reserved = int(std::ceil(copy.available * cfg_.emergencyReserve));
            return void(s = copy);
        }
    if (emergency_ && copy.essential) copy.reserved = int(std::ceil(copy.available * cfg_.emergencyReserve));
    stock_.push_back(copy);
}

// Same idea for shelters: places this runtime gave to incidents stay occupied.
void ResourceRuntime::addShelter(const ShelterSpace &shelter) {
    Lock lock(inventoryMutex_);
    ShelterSpace copy = shelter;
    for (auto &claim : claims_)
        if (claim.second.shelter == copy.id) copy.occupied += claim.second.places;
    for (auto &s : shelters_)
        if (s.id == copy.id) return void(s = copy);
    shelters_.push_back(copy);
}

// ---------------------------------------------------------------- start/stop

bool ResourceRuntime::start(std::string &error) {
    if (running_) return true;
    stop_ = false;
    shutdownRequested_ = false;
    stopping_ = false;
    if (sem_init(&slots_, 0, cfg_.allocationSlots) == -1) {
        error = "sem_init failed";
        return false;
    }
    if (cfg_.handleSignals && !installResourceSignals()) {
        error = "installing signal handlers failed";
        sem_destroy(&slots_);
        return false;
    }
    // Create the outgoing FIFO now, so the Incident Manager can open it.
    if (!ensureNamedFifo(cfg_.statusFifo, error) ||
        (cfg_.listenForDispatches && !ensureNamedFifo(cfg_.dispatchFifo, error))) {
        sem_destroy(&slots_);
        if (cfg_.handleSignals) uninstallResourceSignals();
        return false;
    }
    running_ = true;

    for (int i = 0; i < cfg_.allocatorThreads; ++i)
        if (!createAllocator(i, error)) return stop(), false;

    // Inventory thread: default attributes (nullptr).
    auto *inv = new ThreadArg{this, 0, false};
    if (pthread_create(&inventoryThread_, nullptr, inventoryEntry, inv) != 0)
        return delete inv, error = "creating inventory thread failed", stop(), false;
    haveInventory_ = true;

    if (cfg_.listenForDispatches) {
        // Open the read end before returning, so Fleet's first message is not
        // refused with "no reader".
        dispatchReader_.setPath(cfg_.dispatchFifo, true);
        if (!dispatchReader_.open()) return error = "cannot open " + cfg_.dispatchFifo, stop(), false;
        auto *arg = new ThreadArg{this, 0, false};
        if (pthread_create(&listenerThread_, nullptr, listenerEntry, arg) != 0)
            return delete arg, error = "creating listener thread failed", stop(), false;
        haveListener_ = true;
    }
    if (cfg_.handleSignals) {
        auto *arg = new ThreadArg{this, 0, false};
        if (pthread_create(&signalThread_, nullptr, signalEntry, arg) != 0)
            return delete arg, error = "creating signal thread failed", stop(), false;
        haveSignal_ = true;
    }
    emit("START", "pid " + std::to_string(getpid()) + ", process group " + std::to_string(getpgrp()) + ", " +
                      std::to_string(cfg_.allocatorThreads) + " allocation threads, " +
                      std::to_string(cfg_.allocationSlots) + " allocation slots");
    return true;
}

// Spec M4: the allocation-update threads get a non-default scheduling
// attribute. PTHREAD_EXPLICIT_SCHED (the default is INHERIT) makes the thread
// use the policy written in the attribute instead of copying ours.
// SCHED_RR needs root or CAP_SYS_NICE; without it pthread_create fails with
// EPERM, and we fall back to an explicit SCHED_OTHER attribute and switch the
// running thread to SCHED_BATCH, which any user may do. (glibc's
// pthread_attr_setschedpolicy itself rejects SCHED_BATCH with EINVAL.)
bool ResourceRuntime::createAllocator(int index, std::string &error) {
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&attr, SCHED_RR);
    sched_param param{};
    param.sched_priority = sched_get_priority_min(SCHED_RR);
    pthread_attr_setschedparam(&attr, &param);

    pthread_t thread;
    auto *arg = new ThreadArg{this, index, false};
    int rc = pthread_create(&thread, &attr, allocatorEntry, arg);
    if (rc == EPERM) {
        pthread_attr_setschedpolicy(&attr, SCHED_OTHER);
        param.sched_priority = 0;
        pthread_attr_setschedparam(&attr, &param);
        arg->switchToBatch = true;
        rc = pthread_create(&thread, &attr, allocatorEntry, arg);
    }
    pthread_attr_destroy(&attr);
    if (rc != 0) {
        delete arg;
        error = "creating allocation thread failed: " + std::string(strerror(rc));
        return false;
    }
    allocators_.push_back(thread);
    return true;
}

void ResourceRuntime::recordThread(const std::string &role, const std::string &attribute) {
    std::lock_guard<std::mutex> lock(infoMutex_);
    threads_.push_back({role, static_cast<unsigned long>(pthread_self()), currentPolicy(), attribute});
}

void ResourceRuntime::stop() {
    if (!running_) return;
    stop_ = true;
    size_t dropped;
    {
        Lock lock(queueMutex_);
        stopping_ = true;
        dropped = queue_.size();
        queue_.clear();
        pthread_cond_broadcast(&queueCond_);
    }
    {
        // Stop workers still running; their allocation thread reaps them
        // with waitpid() and rolls the reservation back.
        std::lock_guard<std::mutex> lock(infoMutex_);
        for (pid_t pid : workerPids_) ::kill(pid, SIGTERM);
    }
    for (pthread_t t : allocators_) pthread_join(t, nullptr);
    allocators_.clear();
    if (haveInventory_) pthread_join(inventoryThread_, nullptr);
    if (haveListener_) pthread_join(listenerThread_, nullptr);
    dispatchReader_.close();
    if (haveSignal_) pthread_join(signalThread_, nullptr);
    haveInventory_ = haveListener_ = haveSignal_ = false;

    ::unlink(cfg_.dispatchFifo.c_str());
    ::unlink(cfg_.statusFifo.c_str());
    sem_destroy(&slots_);
    if (cfg_.handleSignals) uninstallResourceSignals();
    {
        std::lock_guard<std::mutex> lock(infoMutex_);
        threads_.clear();
    }
    running_ = false;
    emit("STOP", "threads joined, workers reaped, FIFOs removed" +
                     (dropped ? ", " + std::to_string(dropped) + " queued requests dropped" : std::string()));
}

// ---------------------------------------------------------------- requests

void ResourceRuntime::submit(const AllocationRequest &request) {
    Lock lock(queueMutex_);
    if (stopping_ || !running_) return;
    queue_.push_back(request);
    pthread_cond_broadcast(&queueCond_);
}

bool ResourceRuntime::waitIdle(int timeoutMs) {
    timespec deadline;
    clock_gettime(CLOCK_REALTIME, &deadline);
    deadline.tv_sec += timeoutMs / 1000;
    deadline.tv_nsec += (timeoutMs % 1000) * 1000000L;
    if (deadline.tv_nsec >= 1000000000L) deadline.tv_sec++, deadline.tv_nsec -= 1000000000L;
    Lock lock(queueMutex_);
    while (!queue_.empty() || busy_ > 0)
        if (pthread_cond_timedwait(&queueCond_, &queueMutex_, &deadline) == ETIMEDOUT) return false;
    return true;
}

void *ResourceRuntime::allocatorEntry(void *p) {
    auto *arg = static_cast<ThreadArg *>(p);
    ResourceRuntime *self = arg->self;
    int index = arg->index;
    std::string attribute = "PTHREAD_EXPLICIT_SCHED + SCHED_RR";
    if (arg->switchToBatch) {
        sched_param param{};
        pthread_setschedparam(pthread_self(), SCHED_BATCH, &param);
        attribute = "PTHREAD_EXPLICIT_SCHED + SCHED_OTHER, then SCHED_BATCH (no CAP_SYS_NICE)";
    }
    delete arg;
    self->recordThread("allocation-update #" + std::to_string(index), attribute);
    self->allocatorLoop(index);
    return nullptr;
}

void ResourceRuntime::allocatorLoop(int index) {
    for (;;) {
        AllocationRequest request;
        {
            Lock lock(queueMutex_);
            while (queue_.empty() && !stopping_) pthread_cond_wait(&queueCond_, &queueMutex_);
            if (stopping_) return;
            request = queue_.front();
            queue_.pop_front();
            ++busy_;
        }
        process(request, index);
        Lock lock(queueMutex_);
        --busy_;
        pthread_cond_broadcast(&queueCond_);  // wakes waitIdle()
    }
}

// One request: check and reserve under the mutex, then let the worker run
// the Banker check, then keep or roll back the reservation.
void ResourceRuntime::process(const AllocationRequest &request, int index) {
    AllocationOutcome out;
    out.incidentId = request.incidentId;
    out.thread = index;
    const bool critical = lower(request.severity) == "critical" || request.severity == "1";
    const int places = unitsOf(request.needs, "shelter");

    AllocationJob job;
    std::vector<std::string> names;
    std::vector<int> wanted;
    std::map<std::string, int> previousMax;
    bool newClaim = false;
    std::string shortage;
    {
        // ---- critical section: check + reserve is one atomic step ----
        Lock lock(inventoryMutex_);
        const size_t m = stock_.size();
        wanted.assign(m, 0);
        for (const auto &s : stock_) names.push_back(s.name);

        auto usable = [&](const StockItem &s) {
            int held = emergency_ && !critical ? s.reserved : 0;
            return std::max(0, s.available - held);
        };
        for (const auto &need : request.needs) {
            if (need.first == "shelter" || need.second == 0) continue;
            auto it = std::find(names.begin(), names.end(), need.first);
            if (it == names.end()) {
                shortage += (shortage.empty() ? "" : "; ") + need.first + ": not stocked";
                continue;
            }
            size_t j = size_t(it - names.begin());
            wanted[j] = need.second;
            if (need.second > usable(stock_[j]))
                shortage += (shortage.empty() ? "" : "; ") + need.first + ": need " +
                            std::to_string(need.second) + ", free " + std::to_string(usable(stock_[j])) +
                            (emergency_ && !critical && stock_[j].reserved ? " (rest reserved for Critical)" : "");
        }
        ShelterSpace *shelter = nullptr;
        if (places > 0) {
            for (auto &s : shelters_)
                if (s.capacity - s.occupied >= places &&
                    (!shelter || s.capacity - s.occupied > shelter->capacity - shelter->occupied))
                    shelter = &s;
            if (!shelter) shortage += (shortage.empty() ? "" : "; ") + std::string("shelter: no site with ") +
                                      std::to_string(places) + " free places";
        }

        if (shortage.empty()) {
            // Banker state BEFORE the grant. Other requests still being
            // checked are already reserved, so they show as allocations.
            Claim &claim = claims_[request.incidentId];
            newClaim = claim.maximum.empty() && claim.allocation.empty() && claim.places == 0;
            previousMax = claim.maximum;
            for (size_t j = 0; j < m; ++j) {
                int ask = std::max(unitsOf(request.maximum, names[j]), wanted[j]);
                if (ask > 0) claim.maximum[names[j]] = std::max(claim.maximum[names[j]], claim.allocation[names[j]] + ask);
            }
            job.state.available.resize(m);
            for (size_t j = 0; j < m; ++j) job.state.available[j] = usable(stock_[j]);
            int row = 0;
            for (auto &entry : claims_) {
                Units max(m), alloc(m);
                for (size_t j = 0; j < m; ++j) {
                    alloc[j] = entry.second.allocation[names[j]];
                    max[j] = std::max(entry.second.maximum[names[j]], alloc[j]);
                }
                job.state.maximum.push_back(max);
                job.state.allocation.push_back(alloc);
                if (entry.first == request.incidentId) job.client = row;
                ++row;
            }
            job.request = wanted;

            // Reserve now, so no other thread can promise the same units.
            for (size_t j = 0; j < m; ++j) {
                stock_[j].available -= wanted[j];
                claim.allocation[names[j]] += wanted[j];
            }
            if (shelter) {
                shelter->occupied += places;
                claim.shelter = shelter->id;
                claim.places += places;
                out.shelter = shelter->id;
            }
        }
    }  // ---- end of critical section ----

    if (!shortage.empty()) {
        out.status = "UNAVAILABLE";
        out.detail = shortage;
        {
            std::lock_guard<std::mutex> lock(infoMutex_);
            shortages_.push_back("incident " + std::to_string(request.incidentId) + ": " + shortage);
        }
        finish(out, false);
        if (cfg_.handleSignals) raiseLowStockAlert();  // SIGUSR1
        return;
    }

    // ---- run the worker inside one of the semaphore's slots ----
    while (sem_wait(&slots_) == -1 && errno == EINTR) {}
    int now = ++activeWorkers_;
    int seen = maxWorkers_;
    while (now > seen && !maxWorkers_.compare_exchange_weak(seen, now)) {}

    WorkerRun run = runAllocationWorker(encodeJob(job), [this](pid_t pid) {
        std::lock_guard<std::mutex> lock(infoMutex_);
        workerPids_.insert(pid);
    });
    {
        std::lock_guard<std::mutex> lock(infoMutex_);
        workerPids_.erase(run.pid);
        ++workerRuns_;
        if (!run.ok()) ++workerFailures_;
    }
    --activeWorkers_;
    sem_post(&slots_);

    out.workerPid = run.pid;
    out.workerExit = run.exitCode;
    out.workerSignal = run.termSignal;
    out.workerMicros = run.micros;

    WorkerVerdict verdict;
    bool parsed = run.ok() && parseVerdict(run.output, verdict) && verdict.parsed;
    bool keep = parsed && verdict.safe;
    if (!keep) {
        // Give the reservation back.
        Lock lock(inventoryMutex_);
        Claim &claim = claims_[request.incidentId];
        for (size_t j = 0; j < names.size(); ++j) {
            for (auto &s : stock_)
                if (s.name == names[j]) s.available += wanted[j];
            claim.allocation[names[j]] -= wanted[j];
        }
        claim.maximum = previousMax;
        if (!out.shelter.empty()) {
            for (auto &s : shelters_)
                if (s.id == out.shelter) s.occupied -= places;
            claim.places -= places;
        }
        if (newClaim) claims_.erase(request.incidentId);
    }
    if (!parsed) {
        out.status = "FAILED";
        out.detail = run.error.empty() ? verdict.reason : run.error;
        out.shelter.clear();
    } else if (!verdict.safe) {
        out.status = "DEFERRED";
        out.detail = "Banker: granting now could deadlock (" + verdict.reason + "); retry after a release";
        out.shelter.clear();
    } else {
        out.status = "ALLOCATED";
        out.detail = describe(names, wanted);
        if (places) out.detail += (out.detail.empty() ? "" : ", ") + std::to_string(places) + " shelter places";
        out.detail += "; safe order " + verdict.sequence;
    }
    finish(out, keep);
}

void ResourceRuntime::finish(AllocationOutcome out, bool granted) {
    {
        std::lock_guard<std::mutex> lock(infoMutex_);
        outcomes_.push_back(out);
        (granted ? granted_ : refused_)++;
    }
    std::string worker = out.workerPid ? " [worker pid " + std::to_string(out.workerPid) +
                                             (out.workerSignal ? ", killed by signal " + std::to_string(out.workerSignal)
                                                               : ", exit " + std::to_string(out.workerExit)) +
                                             ", " + std::to_string(out.workerMicros) + " us]"
                                       : "";
    emit(out.status, "incident " + std::to_string(out.incidentId) + ": " + out.detail +
                         (out.shelter.empty() ? "" : " at shelter " + out.shelter) + worker +
                         " (thread " + std::to_string(out.thread) + ")");
    sendStatus({out.incidentId, out.status, out.shelter, out.detail});
}

bool ResourceRuntime::release(int incidentId) {
    std::string detail;
    {
        Lock lock(inventoryMutex_);
        auto it = claims_.find(incidentId);
        if (it == claims_.end()) return false;
        std::vector<std::string> names;
        std::vector<int> units;
        for (auto &s : stock_) {
            int units_back = it->second.allocation[s.name];
            s.available += units_back;
            names.push_back(s.name);
            units.push_back(units_back);
        }
        for (auto &s : shelters_)
            if (s.id == it->second.shelter) s.occupied = std::max(0, s.occupied - it->second.places);
        detail = describe(names, units);
        if (it->second.places)
            detail += (detail.empty() ? "" : ", ") + std::to_string(it->second.places) + " shelter places";
        claims_.erase(it);
    }
    emit("RELEASED", "incident " + std::to_string(incidentId) + " returned " + (detail.empty() ? "nothing" : detail));
    sendStatus({incidentId, "RELEASED", "", detail});
    return true;
}

// ---------------------------------------------------------------- emergency

void ResourceRuntime::setEmergency(bool on) {
    std::vector<std::string> reserved, shortages, full;
    {
        Lock lock(inventoryMutex_);
        emergency_ = on;
        for (auto &s : stock_) {
            s.reserved = on && s.essential ? int(std::ceil(s.available * cfg_.emergencyReserve)) : 0;
            if (s.reserved) reserved.push_back(s.name + " " + std::to_string(s.reserved));
            if (on && s.minimum > 0 && s.available <= s.minimum)
                shortages.push_back(s.name + " " + std::to_string(s.available) + "/" + std::to_string(s.minimum));
        }
        for (auto &s : shelters_)
            if (on && s.capacity > 0 && s.occupied * 10 >= s.capacity * 9)
                full.push_back(s.id + " " + std::to_string(s.occupied) + "/" + std::to_string(s.capacity));
    }
    std::string list;
    for (auto &r : reserved) list += (list.empty() ? "" : ", ") + r;
    emit("EMERGENCY", on ? "coordinated emergency mode ON; reserved for Critical incidents: " +
                               (list.empty() ? std::string("nothing") : list)
                         : "coordinated emergency mode OFF; reserves released");
    sendStatus({0, on ? "EMERGENCY" : "NORMAL", "", on ? "reserved " + list : "reserves released"});
    for (auto &s : shortages) {
        emit("SHORTAGE", s);
        sendStatus({0, "SHORTAGE", "", s});
    }
    for (auto &s : full) {
        emit("SHELTER_LIMIT", s);
        sendStatus({0, "SHELTER_LIMIT", s.substr(0, s.find(' ')), s});
    }
}

// ---------------------------------------------------------------- threads

void *ResourceRuntime::inventoryEntry(void *p) {
    auto *arg = static_cast<ThreadArg *>(p);
    ResourceRuntime *self = arg->self;
    delete arg;
    self->recordThread("inventory", "default attributes");
    self->inventoryLoop();
    return nullptr;
}

// Watches the stock. When an item first drops to its minimum, raise SIGUSR1.
void ResourceRuntime::inventoryLoop() {
    while (!stop_) {
        std::vector<std::string> newlyLow;
        {
            Lock lock(inventoryMutex_);
            for (auto &s : stock_) {
                bool low = s.minimum > 0 && s.available <= s.minimum;
                if (low && alerted_.insert(s.name).second)
                    newlyLow.push_back(s.name + " " + std::to_string(s.available) + "/" + std::to_string(s.minimum));
                if (!low) alerted_.erase(s.name);
            }
            for (auto &s : shelters_) {
                bool full = s.capacity > 0 && s.occupied * 10 >= s.capacity * 9;
                if (full && alerted_.insert("shelter " + s.id).second)
                    newlyLow.push_back("shelter " + s.id + " " + std::to_string(s.occupied) + "/" +
                                       std::to_string(s.capacity));
                if (!full) alerted_.erase("shelter " + s.id);
            }
        }
        if (!newlyLow.empty()) {
            {
                std::lock_guard<std::mutex> lock(infoMutex_);
                lowStock_.insert(lowStock_.end(), newlyLow.begin(), newlyLow.end());
            }
            if (cfg_.handleSignals) raiseLowStockAlert();  // SIGUSR1 -> signal thread
            else reportLowStock();
        }
        for (int waited = 0; waited < cfg_.inventoryScanMs && !stop_; waited += 50) ::usleep(50 * 1000);
    }
}

// What SIGUSR1 does: report the denials and new low-stock items queued
// since the last signal, on screen and to the Incident Manager's FIFO.
void ResourceRuntime::reportLowStock() {
    std::vector<std::string> denied, low;
    {
        std::lock_guard<std::mutex> lock(infoMutex_);
        denied.swap(shortages_);
        low.swap(lowStock_);
    }
    for (auto &d : denied) emit("ALERT", "request denied, " + d);
    for (auto &l : low) {
        emit("ALERT", "low stock: " + l + " (available/minimum)");
        sendStatus({0, "LOW_STOCK", "", l});
    }
    if (low.empty() && denied.empty()) emit("ALERT", "SIGUSR1 received; nothing new below minimum");
}

void *ResourceRuntime::listenerEntry(void *p) {
    auto *arg = static_cast<ThreadArg *>(p);
    ResourceRuntime *self = arg->self;
    delete arg;
    self->recordThread("dispatch FIFO listener", "default attributes");
    self->listenerLoop();
    return nullptr;
}

// Reads Fleet -> Resource dispatch lines and queues them as requests.
void ResourceRuntime::listenerLoop() {
    FifoLineReader &reader = dispatchReader_;  // opened in start()
    std::string error;
    while (!stop_) {
        std::vector<std::string> lines;
        if (!reader.poll(200, lines)) continue;
        for (auto &line : lines) {
            DispatchNeedsMessage msg;
            if (!parseDispatchNeeds(line, msg, error)) {
                emit("FIFO", "ignored bad dispatch line: " + error);
                continue;
            }
            {
                std::lock_guard<std::mutex> lock(infoMutex_);
                ++fifoReceived_;
            }
            if (msg.completed) {
                emit("FIFO", "from Fleet: incident " + std::to_string(msg.incidentId) + " completed by team " +
                                 std::to_string(msg.teamId));
                if (!release(msg.incidentId))
                    emit("FIFO", "incident " + std::to_string(msg.incidentId) + " held no supplies");
                continue;
            }
            emit("FIFO", "from Fleet: incident " + std::to_string(msg.incidentId) + ", team " +
                             std::to_string(msg.teamId) + ", needs " + formatResourceNeeds(msg.needs));
            AllocationRequest r;
            r.incidentId = msg.incidentId;
            r.teamId = msg.teamId;
            r.severity = msg.severity;
            r.location = msg.location;
            r.needs = msg.needs;
            r.maximum = msg.maximum;
            r.source = "fleet FIFO";
            submit(r);
        }
    }
}

void ResourceRuntime::sendStatus(const ResourceStatusMessage &message) {
    std::string error;
    bool ok = writeFifoLine(cfg_.statusFifo, serializeResourceStatus(message), error);
    std::lock_guard<std::mutex> lock(infoMutex_);
    (ok ? fifoDelivered_ : fifoUndelivered_)++;
}

void *ResourceRuntime::signalEntry(void *p) {
    auto *arg = static_cast<ThreadArg *>(p);
    ResourceRuntime *self = arg->self;
    delete arg;
    self->recordThread("signal", "default attributes");
    self->signalLoop();
    return nullptr;
}

// The handlers only write a byte to the self-pipe; the work happens here.
void ResourceRuntime::signalLoop() {
    while (!stop_) {
        pollfd pfd{resourceSignalFd(), POLLIN, 0};
        if (::poll(&pfd, 1, 200) <= 0) continue;
        for (ResourceSignal s; (s = readResourceSignal()) != ResourceSignal::None;) {
            if (s == ResourceSignal::LowStock) reportLowStock();
            if (s == ResourceSignal::Emergency) setEmergency(true);
            if (s == ResourceSignal::Shutdown) {
                emit("SIGNAL", "SIGINT received: shutting down cleanly");
                shutdownRequested_ = true;  // the owner calls stop()
            }
        }
    }
}

// ---------------------------------------------------------------- queries

std::vector<StockItem> ResourceRuntime::stock() const {
    Lock lock(inventoryMutex_);
    return stock_;
}

std::vector<ShelterSpace> ResourceRuntime::shelters() const {
    Lock lock(inventoryMutex_);
    return shelters_;
}

std::vector<AllocationOutcome> ResourceRuntime::outcomes() const {
    std::lock_guard<std::mutex> lock(infoMutex_);
    return outcomes_;
}

RuntimeTelemetry ResourceRuntime::telemetry() const {
    RuntimeTelemetry t;
    t.pid = getpid();
    t.pgid = getpgrp();
    if (running_) sem_getvalue(const_cast<sem_t *>(&slots_), &t.freeSlots);
    t.activeWorkers = activeWorkers_;
    t.maxConcurrentWorkers = maxWorkers_;
    {
        Lock lock(queueMutex_);
        t.queued = int(queue_.size());
    }
    {
        Lock lock(inventoryMutex_);
        t.emergency = emergency_;
    }
    std::lock_guard<std::mutex> lock(infoMutex_);
    t.threads = threads_;
    t.granted = granted_;
    t.refused = refused_;
    t.workerRuns = workerRuns_;
    t.workerFailures = workerFailures_;
    t.fifoReceived = fifoReceived_;
    t.fifoDelivered = fifoDelivered_;
    t.fifoUndelivered = fifoUndelivered_;
    t.lowStockSignals = lowStockSignalCount();
    t.shutdownSignals = shutdownSignalCount();
    t.emergencySignals = emergencySignalCount();
    return t;
}

} // namespace relief
