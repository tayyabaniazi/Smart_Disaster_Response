#ifndef PROCESS_MANAGER_H
#define PROCESS_MANAGER_H

#include "incident.h"
#include <string>
#include <sys/types.h>
#include <vector>

struct WorkerProcessResult {
    bool success = false;
    pid_t parentPid = 0;
    pid_t childPid = 0;
    int incidentId = 0;
    int exitCode = -1;
    int termSignal = 0;
    long long durationMs = 0;
    std::string workerOutput;
    std::string errorMessage;
    std::string timestamp;
};

WorkerProcessResult runIncidentWorkerDetailed(const Incident& incident);
bool runIncidentWorker(const Incident& incident);

std::vector<WorkerProcessResult> getWorkerProcessHistory();
void setWorkerExecutablePath(const std::string& path);
std::string getWorkerExecutablePath();

#endif
