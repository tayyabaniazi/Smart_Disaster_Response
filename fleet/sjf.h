#ifndef SJF_H
#define SJF_H

#include "round_robin.h"
#include <string>
#include <vector>

struct SJFJobDecision {
    int jobId = 0;
    int incidentId = 0;
    std::string label;
    int arrivalTime = 0;
    int burstTime = 0;
    int startTime = 0;
    int completionTime = 0;
    int waitingTime = 0;
    int turnaroundTime = 0;
    std::string decisionReason;
};

struct SJFResult {
    std::vector<SJFJobDecision> schedule;
    std::string executionOrder;
    double averageWaitingTime = 0.0;
    double averageTurnaroundTime = 0.0;
    int totalServiceTime = 0;
};

SJFResult runFleetSJF(std::vector<FleetDispatchJob> jobs);

#endif
