#ifndef SIGNAL_MANAGER_H
#define SIGNAL_MANAGER_H

#include <string>
#include <vector>

struct SignalEventRecord {
    int signalNumber = 0;
    std::string signalName;
    std::string description;
    std::string timestamp;
};

void setupSignalHandlers();
void cleanupSignalManager();

bool sendPriorityAlert();
bool requestGracefulShutdown();

bool isShutdownRequested();
bool consumePriorityAlertFlag();

int getSignalReadFd();
bool readPendingSignalByte(int& signalOut);

int getSigusr1Count();
int getSigintCount();
void recordSignalEvent(int signalNumber, const std::string& description);
std::vector<SignalEventRecord> getSignalHistory();

#endif
