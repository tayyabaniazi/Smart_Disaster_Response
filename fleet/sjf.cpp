#include "sjf.h"

#include <algorithm>
#include <sstream>

SJFResult runFleetSJF(std::vector<FleetDispatchJob> jobs) {
    SJFResult result;
    if (jobs.empty()) return result;

    for (auto& j : jobs) {
        if (j.burstTime < 1) j.burstTime = 1;
    }

    std::vector<bool> done(jobs.size(), false);
    int currentTime = 0;
    size_t completedCount = 0;
    std::ostringstream orderStream;

    // Start at earliest arrival if > 0
    int earliest = jobs[0].arrivalTime;
    for (const auto& j : jobs) {
        if (j.arrivalTime < earliest) earliest = j.arrivalTime;
    }
    currentTime = earliest;

    while (completedCount < jobs.size()) {
        int bestIdx = -1;
        int readyCount = 0;

        for (size_t i = 0; i < jobs.size(); i++) {
            if (done[i] || jobs[i].arrivalTime > currentTime) continue;
            readyCount++;
            if (bestIdx == -1 ||
                jobs[i].burstTime < jobs[bestIdx].burstTime ||
                (jobs[i].burstTime == jobs[bestIdx].burstTime &&
                 (jobs[i].arrivalTime < jobs[bestIdx].arrivalTime ||
                  (jobs[i].arrivalTime == jobs[bestIdx].arrivalTime &&
                   jobs[i].jobId < jobs[bestIdx].jobId)))) {
                bestIdx = static_cast<int>(i);
            }
        }

        if (bestIdx == -1) {
            int nextArr = -1;
            for (size_t i = 0; i < jobs.size(); i++) {
                if (!done[i] && (nextArr == -1 || jobs[i].arrivalTime < nextArr)) {
                    nextArr = jobs[i].arrivalTime;
                }
            }
            currentTime = nextArr;
            continue;
        }

        const auto& chosen = jobs[bestIdx];
        SJFJobDecision dec;
        dec.jobId = chosen.jobId;
        dec.incidentId = chosen.incidentId;
        dec.label = chosen.label;
        dec.arrivalTime = chosen.arrivalTime;
        dec.burstTime = chosen.burstTime;
        dec.startTime = currentTime;
        dec.completionTime = currentTime + chosen.burstTime;
        dec.turnaroundTime = dec.completionTime - dec.arrivalTime;
        dec.waitingTime = dec.turnaroundTime - dec.burstTime;
        dec.decisionReason = "Selected Incident #" + std::to_string(chosen.incidentId) +
                             " (shortest burst=" + std::to_string(chosen.burstTime) + "m among " +
                             std::to_string(readyCount) + " ready dispatch job(s))";

        if (orderStream.tellp() > 0) orderStream << " -> ";
        orderStream << "Inc#" << chosen.incidentId << "(" << dec.startTime << "-" << dec.completionTime << ")";

        currentTime = dec.completionTime;
        done[bestIdx] = true;
        completedCount++;
        result.schedule.push_back(dec);
    }

    double sumWait = 0.0;
    double sumTurn = 0.0;
    for (const auto& d : result.schedule) {
        sumWait += d.waitingTime;
        sumTurn += d.turnaroundTime;
    }
    result.averageWaitingTime = sumWait / static_cast<double>(result.schedule.size());
    result.averageTurnaroundTime = sumTurn / static_cast<double>(result.schedule.size());
    result.totalServiceTime = currentTime;
    result.executionOrder = orderStream.str();
    return result;
}
