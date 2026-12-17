#include "round_robin.h"

#include <algorithm>
#include <deque>
#include <sstream>

RoundRobinResult runFleetRoundRobin(std::vector<FleetDispatchJob> jobs, int timeQuantum) {
    RoundRobinResult result;
    result.timeQuantum = std::max(1, timeQuantum);
    if (jobs.empty()) return result;

    std::stable_sort(jobs.begin(), jobs.end(), [](const FleetDispatchJob& a, const FleetDispatchJob& b) {
        if (a.arrivalTime != b.arrivalTime) return a.arrivalTime < b.arrivalTime;
        return a.jobId < b.jobId;
    });

    struct State {
        FleetDispatchJob job;
        int remaining = 0;
        int firstStart = -1;
        int completion = 0;
        bool inQueue = false;
        bool done = false;
    };

    std::vector<State> states;
    states.reserve(jobs.size());
    for (auto& j : jobs) {
        if (j.burstTime < 1) j.burstTime = 1;
        State s;
        s.job = j;
        s.remaining = j.burstTime;
        states.push_back(s);
    }

    std::deque<size_t> readyQueue;
    int currentTime = states[0].job.arrivalTime;
    size_t completedCount = 0;
    std::ostringstream orderStream;

    auto enqueueArrivals = [&](int upTo) {
        for (size_t i = 0; i < states.size(); i++) {
            if (!states[i].done && !states[i].inQueue && states[i].job.arrivalTime <= upTo) {
                readyQueue.push_back(i);
                states[i].inQueue = true;
            }
        }
    };

    enqueueArrivals(currentTime);

    while (completedCount < states.size()) {
        if (readyQueue.empty()) {
            int nextArrival = -1;
            for (const auto& s : states) {
                if (!s.done && (nextArrival == -1 || s.job.arrivalTime < nextArrival)) {
                    nextArrival = s.job.arrivalTime;
                }
            }
            currentTime = nextArrival;
            enqueueArrivals(currentTime);
            continue;
        }

        size_t idx = readyQueue.front();
        readyQueue.pop_front();
        State& st = states[idx];

        if (st.firstStart == -1) {
            st.firstStart = currentTime;
        }

        int slice = std::min(result.timeQuantum, st.remaining);
        int sliceStart = currentTime;
        currentTime += slice;
        st.remaining -= slice;

        RoundRobinSlice s;
        s.jobId = st.job.jobId;
        s.incidentId = st.job.incidentId;
        s.label = st.job.label;
        s.startTime = sliceStart;
        s.endTime = currentTime;
        s.executedUnits = slice;
        s.remainingAfter = st.remaining;
        result.slices.push_back(s);

        if (orderStream.tellp() > 0) orderStream << " -> ";
        orderStream << "Inc#" << st.job.incidentId << "(" << sliceStart << "-" << currentTime << ")";

        // Newly arrived jobs enter ready queue before the rotated current job
        enqueueArrivals(currentTime);

        if (st.remaining == 0) {
            st.done = true;
            st.completion = currentTime;
            completedCount++;

            RoundRobinJobStats stats;
            stats.jobId = st.job.jobId;
            stats.incidentId = st.job.incidentId;
            stats.label = st.job.label;
            stats.arrivalTime = st.job.arrivalTime;
            stats.burstTime = st.job.burstTime;
            stats.firstStartTime = st.firstStart;
            stats.completionTime = st.completion;
            stats.turnaroundTime = stats.completionTime - stats.arrivalTime;
            stats.waitingTime = stats.turnaroundTime - stats.burstTime;
            result.completedJobs.push_back(stats);
        } else {
            readyQueue.push_back(idx);
        }
    }

    double sumWait = 0.0;
    double sumTurn = 0.0;
    for (const auto& j : result.completedJobs) {
        sumWait += j.waitingTime;
        sumTurn += j.turnaroundTime;
    }
    result.averageWaitingTime = sumWait / static_cast<double>(result.completedJobs.size());
    result.averageTurnaroundTime = sumTurn / static_cast<double>(result.completedJobs.size());
    result.totalServiceTime = currentTime;
    result.executionOrder = orderStream.str();
    return result;
}
