#include "scheduler.h"
#include "../common/logging/event_logger.h"

#include <algorithm>
#include <deque>
#include <numeric>
#include <sstream>

namespace {
struct SimJob {
    int id;
    std::string type;
    Priority priority;
    int arrival;
    int burst;
    int remaining;
    int firstStart = -1;
    int completion = 0;
    bool done = false;
    size_t originalIdx = 0;
};

std::vector<SimJob> buildJobs(const std::vector<Incident>& items) {
    std::vector<SimJob> jobs;
    jobs.reserve(items.size());
    for (size_t i = 0; i < items.size(); i++) {
        SimJob j;
        j.id = items[i].id;
        j.type = items[i].type;
        j.priority = items[i].priority;
        // Use deterministic staggered arrival based on registration order if timestamps are equal
        j.arrival = static_cast<int>(i) * 2;
        j.burst = items[i].estimatedBurstSec > 0 ? items[i].estimatedBurstSec
                                                 : defaultBurstForPriority(items[i].priority);
        j.remaining = j.burst;
        j.originalIdx = i;
        jobs.push_back(j);
    }
    return jobs;
}

void computeAverages(ScheduleExecutionResult& res) {
    if (res.steps.empty()) {
        res.averageWaitingTime = 0.0;
        res.averageTurnaroundTime = 0.0;
        res.totalDuration = 0;
        return;
    }
    double sumWait = 0.0;
    double sumTurn = 0.0;
    int maxComp = 0;
    for (const auto& s : res.steps) {
        sumWait += s.waitingTime;
        sumTurn += s.turnaroundTime;
        if (s.completionTime > maxComp) maxComp = s.completionTime;
    }
    res.averageWaitingTime = sumWait / static_cast<double>(res.steps.size());
    res.averageTurnaroundTime = sumTurn / static_cast<double>(res.steps.size());
    res.totalDuration = maxComp;
}
}  // namespace

bool processNextFCFS(Incident &processedIncident, std::string* selectionReason) {
    auto list = getIncidentsSnapshot();

    for (const auto& inc : list) {
        if (inc.status == PENDING) {
            processedIncident = inc;
            if (updateIncidentStatusById(inc.id, IN_PROGRESS)) {
                getIncidentById(inc.id, processedIncident);
                std::string reason =
                    "FCFS selected Incident #" + std::to_string(inc.id) + " (" + inc.type +
                    ") — earliest pending arrival in FIFO queue.";
                if (selectionReason) *selectionReason = reason;
                EventLogger::instance().log("SCHEDULER", "INFO", reason);
                return true;
            }
            return false;
        }
    }

    if (selectionReason) *selectionReason = "No pending incidents in queue.";
    return false;
}

bool processNextPriority(Incident &processedIncident, std::string* selectionReason) {
    auto list = getIncidentsSnapshot();
    int selectedIndex = -1;
    int pendingCount = 0;

    for (int i = 0; i < static_cast<int>(list.size()); i++) {
        if (list[i].status != PENDING) continue;
        pendingCount++;
        if (selectedIndex == -1 ||
            static_cast<int>(list[i].priority) < static_cast<int>(list[selectedIndex].priority)) {
            selectedIndex = i;
        }
    }

    if (selectedIndex == -1) {
        if (selectionReason) *selectionReason = "No pending incidents in queue.";
        return false;
    }

    const Incident& chosen = list[selectedIndex];
    if (updateIncidentStatusById(chosen.id, IN_PROGRESS)) {
        getIncidentById(chosen.id, processedIncident);
        std::string reason =
            "Priority Scheduler selected Incident #" + std::to_string(chosen.id) + " (" +
            chosen.type + ", Priority: " + getPriorityName(chosen.priority) +
            ") out of " + std::to_string(pendingCount) +
            " pending incident(s) — highest urgency (tie-broken by arrival order).";
        if (selectionReason) *selectionReason = reason;
        EventLogger::instance().log("SCHEDULER", "INFO", reason);
        return true;
    }

    return false;
}

ScheduleExecutionResult simulateFCFSSchedule(const std::vector<Incident>& items) {
    ScheduleExecutionResult res;
    res.algorithmName = "FCFS";
    auto jobs = buildJobs(items);

    int time = 0;
    for (const auto& j : jobs) {
        if (time < j.arrival) time = j.arrival;
        ScheduledIncidentStep step;
        step.incidentId = j.id;
        step.type = j.type;
        step.priority = j.priority;
        step.arrivalTime = j.arrival;
        step.burstTime = j.burst;
        step.startTime = time;
        step.completionTime = time + j.burst;
        step.turnaroundTime = step.completionTime - step.arrivalTime;
        step.waitingTime = step.turnaroundTime - step.burstTime;
        step.reason = "Arrived at t=" + std::to_string(j.arrival) + ", dispatched in FIFO order";
        time = step.completionTime;
        res.steps.push_back(step);
    }

    computeAverages(res);
    res.summary = "FCFS executed " + std::to_string(res.steps.size()) + " incidents strictly by arrival order.";
    return res;
}

ScheduleExecutionResult simulatePrioritySchedule(const std::vector<Incident>& items) {
    ScheduleExecutionResult res;
    res.algorithmName = "Priority";
    auto jobs = buildJobs(items);

    int time = 0;
    size_t completed = 0;

    while (completed < jobs.size()) {
        int best = -1;
        for (size_t i = 0; i < jobs.size(); i++) {
            if (jobs[i].done || jobs[i].arrival > time) continue;
            if (best == -1 ||
                static_cast<int>(jobs[i].priority) < static_cast<int>(jobs[best].priority) ||
                (jobs[i].priority == jobs[best].priority && jobs[i].arrival < jobs[best].arrival)) {
                best = static_cast<int>(i);
            }
        }

        if (best == -1) {
            int nextArrival = -1;
            for (const auto& j : jobs) {
                if (!j.done && (nextArrival == -1 || j.arrival < nextArrival)) {
                    nextArrival = j.arrival;
                }
            }
            time = nextArrival;
            continue;
        }

        auto& chosen = jobs[best];
        ScheduledIncidentStep step;
        step.incidentId = chosen.id;
        step.type = chosen.type;
        step.priority = chosen.priority;
        step.arrivalTime = chosen.arrival;
        step.burstTime = chosen.burst;
        step.startTime = time;
        step.completionTime = time + chosen.burst;
        step.turnaroundTime = step.completionTime - step.arrivalTime;
        step.waitingTime = step.turnaroundTime - step.burstTime;
        step.reason = "Highest ready priority (" + getPriorityName(chosen.priority) + ")";
        time = step.completionTime;
        chosen.done = true;
        completed++;
        res.steps.push_back(step);
    }

    computeAverages(res);
    res.summary = "Priority Scheduling dispatched Critical/High emergencies before lower severities.";
    return res;
}

ScheduleExecutionResult simulateRoundRobinSchedule(const std::vector<Incident>& items, int quantum) {
    ScheduleExecutionResult res;
    res.algorithmName = "Round Robin (q=" + std::to_string(std::max(1, quantum)) + ")";
    if (quantum < 1) quantum = 1;

    auto jobs = buildJobs(items);
    if (jobs.empty()) return res;

    std::deque<int> ready;
    std::vector<bool> inQueue(jobs.size(), false);
    int time = jobs[0].arrival;
    size_t completed = 0;

    auto enqueueArrived = [&](int upToTime) {
        for (size_t i = 0; i < jobs.size(); i++) {
            if (!jobs[i].done && !inQueue[i] && jobs[i].arrival <= upToTime) {
                ready.push_back(static_cast<int>(i));
                inQueue[i] = true;
            }
        }
    };

    enqueueArrived(time);

    while (completed < jobs.size()) {
        if (ready.empty()) {
            int nextArr = -1;
            for (const auto& j : jobs) {
                if (!j.done && (nextArr == -1 || j.arrival < nextArr)) nextArr = j.arrival;
            }
            time = nextArr;
            enqueueArrived(time);
            continue;
        }

        int idx = ready.front();
        ready.pop_front();
        auto& job = jobs[idx];

        if (job.firstStart == -1) job.firstStart = time;
        int slice = std::min(quantum, job.remaining);
        int sliceStart = time;
        time += slice;
        job.remaining -= slice;

        enqueueArrived(time);

        if (job.remaining == 0) {
            job.done = true;
            job.completion = time;
            completed++;

            ScheduledIncidentStep step;
            step.incidentId = job.id;
            step.type = job.type;
            step.priority = job.priority;
            step.arrivalTime = job.arrival;
            step.burstTime = job.burst;
            step.startTime = job.firstStart;
            step.completionTime = job.completion;
            step.turnaroundTime = job.completion - job.arrival;
            step.waitingTime = step.turnaroundTime - job.burst;
            step.reason = "Finished after final " + std::to_string(slice) + "s quantum slice at t=" + std::to_string(sliceStart);
            res.steps.push_back(step);
        } else {
            ready.push_back(idx);
        }
    }

    computeAverages(res);
    res.summary = "Round Robin rotated all ready tasks with quantum q=" + std::to_string(quantum) + ".";
    return res;
}

ScheduleExecutionResult simulateSJFSchedule(const std::vector<Incident>& items) {
    ScheduleExecutionResult res;
    res.algorithmName = "SJF (Non-Preemptive)";
    auto jobs = buildJobs(items);

    int time = 0;
    size_t completed = 0;

    while (completed < jobs.size()) {
        int best = -1;
        for (size_t i = 0; i < jobs.size(); i++) {
            if (jobs[i].done || jobs[i].arrival > time) continue;
            if (best == -1 ||
                jobs[i].burst < jobs[best].burst ||
                (jobs[i].burst == jobs[best].burst && jobs[i].arrival < jobs[best].arrival)) {
                best = static_cast<int>(i);
            }
        }

        if (best == -1) {
            int nextArr = -1;
            for (const auto& j : jobs) {
                if (!j.done && (nextArr == -1 || j.arrival < nextArr)) nextArr = j.arrival;
            }
            time = nextArr;
            continue;
        }

        auto& chosen = jobs[best];
        ScheduledIncidentStep step;
        step.incidentId = chosen.id;
        step.type = chosen.type;
        step.priority = chosen.priority;
        step.arrivalTime = chosen.arrival;
        step.burstTime = chosen.burst;
        step.startTime = time;
        step.completionTime = time + chosen.burst;
        step.turnaroundTime = step.completionTime - step.arrivalTime;
        step.waitingTime = step.turnaroundTime - step.burstTime;
        step.reason = "Shortest burst (" + std::to_string(chosen.burst) + "s) among ready incidents";
        time = step.completionTime;
        chosen.done = true;
        completed++;
        res.steps.push_back(step);
    }

    computeAverages(res);
    res.summary = "Non-preemptive SJF selected the shortest service duration at every dispatch point.";
    return res;
}

std::vector<Incident> generateExperimentWorkload(int count, unsigned int seed) {
    static const char* types[] = {"Fire", "Medical Emergency", "Earthquake", "Flood", "Traffic Accident"};
    static const char* locs[] = {"Islamabad", "Rawalpindi", "Lahore", "Peshawar", "Karachi"};
    static const int bursts[] = {14, 5, 18, 8, 3, 11, 4, 9, 6, 15};

    std::vector<Incident> workload;
    workload.reserve(count);
    unsigned int state = seed;

    for (int i = 0; i < count; i++) {
        state = state * 1664525u + 1013904223u;
        Incident inc;
        inc.id = i + 1;
        inc.type = types[(state >> 4) % 5];
        inc.location = locs[(state >> 8) % 5];
        inc.description = "Benchmark incident #" + std::to_string(i + 1);
        inc.priority = static_cast<Priority>(((state >> 12) % 4) + 1);
        inc.status = PENDING;
        inc.estimatedBurstSec = bursts[(state >> 16) % 10];
        workload.push_back(inc);
    }
    return workload;
}

ExperimentReport runSchedulingComparisonExperiment(const std::vector<int>& counts, int rrQuantum) {
    ExperimentReport report;
    report.rrQuantum = std::max(1, rrQuantum);

    double totalFcfs = 0.0, totalPrio = 0.0, totalRr = 0.0, totalSjf = 0.0;

    for (int n : counts) {
        if (n <= 0) continue;
        auto workload = generateExperimentWorkload(n, 42u + static_cast<unsigned int>(n));

        auto fcfs = simulateFCFSSchedule(workload);
        auto prio = simulatePrioritySchedule(workload);
        auto rr = simulateRoundRobinSchedule(workload, report.rrQuantum);
        auto sjf = simulateSJFSchedule(workload);

        ExperimentDataPoint pt;
        pt.incidentCount = n;
        pt.fcfsAvgWait = fcfs.averageWaitingTime;
        pt.priorityAvgWait = prio.averageWaitingTime;
        pt.rrAvgWait = rr.averageWaitingTime;
        pt.sjfAvgWait = sjf.averageWaitingTime;
        pt.fcfsAvgTurnaround = fcfs.averageTurnaroundTime;
        pt.priorityAvgTurnaround = prio.averageTurnaroundTime;
        pt.rrAvgTurnaround = rr.averageTurnaroundTime;
        pt.sjfAvgTurnaround = sjf.averageTurnaroundTime;

        totalFcfs += pt.fcfsAvgWait;
        totalPrio += pt.priorityAvgWait;
        totalRr += pt.rrAvgWait;
        totalSjf += pt.sjfAvgWait;

        report.points.push_back(pt);
    }

    if (!report.points.empty()) {
        double k = static_cast<double>(report.points.size());
        double avgF = totalFcfs / k;
        double avgP = totalPrio / k;
        double avgR = totalRr / k;
        double avgS = totalSjf / k;

        struct AlgScore { const char* name; double val; };
        AlgScore scores[] = {{"FCFS", avgF}, {"Priority", avgP}, {"Round Robin", avgR}, {"SJF", avgS}};
        const AlgScore* best = &scores[0];
        for (int i = 1; i < 4; i++) {
            if (scores[i].val < best->val) best = &scores[i];
        }
        report.bestAlgorithm = best->name;

        std::ostringstream oss;
        oss << "Across workloads X=[";
        for (size_t i = 0; i < report.points.size(); i++) {
            if (i > 0) oss << ", ";
            oss << report.points[i].incidentCount;
        }
        oss << "], " << best->name << " achieved the lowest mean waiting time ("
            << best->val << "s). ";
        oss << "SJF is mathematically optimal for minimizing average waiting time when burst estimates are known; "
            << "Priority Scheduling prioritizes Critical emergencies (preventing life-safety delay on severe incidents) "
            << "though low-priority jobs wait longer; Round Robin (q=" << report.rrQuantum
            << ") eliminates starvation and bounds initial response time at the cost of higher completion-based wait; "
            << "FCFS is simple and starvation-free but suffers the convoy effect behind long incidents.";
        report.analysisExplanation = oss.str();
    }

    EventLogger::instance().log("SCHEDULER", "INFO", "Completed X-vs-Y scheduling comparison experiment across " +
                                std::to_string(report.points.size()) + " dataset sizes.");
    return report;
}
