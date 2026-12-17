#ifndef FIFO_MANAGER_H
#define FIFO_MANAGER_H

#include "incident.h"
#include "../common/communication/fifo_protocol.h"
#include <string>
#include <vector>

struct FifoTransferResult {
    bool success = false;
    std::string fifoPath;
    std::string payload;
    std::string errorMessage;
    std::string timestamp;
};

bool ensureDisasterFifoExists(const char* fifoPath, std::string& errorOut);
FifoTransferResult sendIncidentToFleetDetailed(const Incident& incident,
                                              const char* fifoPath = DISASTER_FIFO_PATH);
bool sendIncidentToFleet(const Incident& incident);
std::vector<FifoTransferResult> getFifoSendHistory();

#endif
