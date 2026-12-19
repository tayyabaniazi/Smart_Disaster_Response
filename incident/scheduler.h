#ifndef SCHEDULER_H
#define SCHEDULER_H

#include "incident.h"
#include <string>
#include <vector>

struct ScheduledIncidentStep {
    int incidentId = 0;
    std::string type;
    Priority priority = MEDIUM;
    int arrivalTime = 0;
    int burstTime = 0;
    int startTime = 0;
    int completionTime = 0;
    int waitingTime = 0;
    int turnaroundTime = 0;
    std::string reason;
};

struct ScheduleExecutionResult {
    std::string algorithmName;
    std::vector<ScheduledIncidentStep> steps;
    double averageWaitingTime = 0.0;
    double averageTurnaroundTime = 0.0;
    int totalDuration = 0;
    std::string summary;
};

struct ExperimentDataPoint {
    int incidentCount = 0;
    double fcfsAvgWait = 0.0;
    double priorityAvgWait = 0.0;
    double rrAvgWait = 0.0;
    double sjfAvgWait = 0.0;
    double fcfsAvgTurnaround = 0.0;
    double priorityAvgTurnaround = 0.0;
    double rrAvgTurnaround = 0.0;
    double sjfAvgTurnaround = 0.0;
};

struct ExperimentReport {
    int rrQuantum = 4;
    std::vector<ExperimentDataPoint> points;
    std::string bestAlgorithm;
    std::string analysisExplanation;
};

bool processNextFCFS(Incident &processedIncident, std::string* selectionReason = nullptr);
bool processNextPriority(Incident &processedIncident, std::string* selectionReason = nullptr);

ScheduleExecutionResult simulateFCFSSchedule(const std::vector<Incident>& items);
ScheduleExecutionResult simulatePrioritySchedule(const std::vector<Incident>& items);
ScheduleExecutionResult simulateRoundRobinSchedule(const std::vector<Incident>& items, int quantum);
ScheduleExecutionResult simulateSJFSchedule(const std::vector<Incident>& items);

std::vector<Incident> generateExperimentWorkload(int count, unsigned int seed = 42);
ExperimentReport runSchedulingComparisonExperiment(const std::vector<int>& counts, int rrQuantum = 4);

#endif
