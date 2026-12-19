#ifndef ROUND_ROBIN_H
#define ROUND_ROBIN_H

#include <string>
#include <vector>

struct FleetDispatchJob {
    int jobId = 0;
    int incidentId = 0;
    std::string label;
    std::string location;
    std::string requirement;
    int arrivalTime = 0;
    int burstTime = 1;
    int priority = 3;
};

struct RoundRobinSlice {
    int jobId = 0;
    int incidentId = 0;
    std::string label;
    int startTime = 0;
    int endTime = 0;
    int executedUnits = 0;
    int remainingAfter = 0;
};

struct RoundRobinJobStats {
    int jobId = 0;
    int incidentId = 0;
    std::string label;
    int arrivalTime = 0;
    int burstTime = 0;
    int firstStartTime = 0;
    int completionTime = 0;
    int waitingTime = 0;
    int turnaroundTime = 0;
};

struct RoundRobinResult {
    int timeQuantum = 2;
    std::vector<RoundRobinSlice> slices;
    std::vector<RoundRobinJobStats> completedJobs;
    std::string executionOrder;
    double averageWaitingTime = 0.0;
    double averageTurnaroundTime = 0.0;
    int totalServiceTime = 0;
};

RoundRobinResult runFleetRoundRobin(std::vector<FleetDispatchJob> jobs, int timeQuantum);

#endif
