#ifndef RESOURCE_STATUS_RECEIVER_H
#define RESOURCE_STATUS_RECEIVER_H

// Incident Manager side of the Resource -> Incident named FIFO (spec section 4:
// allocation confirmation, unavailable-resource alert, incident support status).
// A background pthread reads /tmp/disaster_resource_fifo, which the Resource
// Manager process creates, and keeps the messages for the GUI.
#include "../common/communication/fifo_protocol.h"
#include <string>
#include <vector>

struct ResourceStatusRecord {
    std::string timestamp;
    ResourceStatusMessage message;  // incidentId 0 = system-wide report
};

bool startResourceStatusReceiver(const std::string& fifoPath = RESOURCE_STATUS_FIFO_PATH,
                                 std::string* errorOut = nullptr);
void stopResourceStatusReceiver();
bool isResourceStatusReceiverRunning();

std::vector<ResourceStatusRecord> getResourceStatusHistory();
// Latest status for one incident ("ALLOCATED", "UNAVAILABLE", ...), or "".
std::string getLatestResourceStatus(int incidentId);
// Number of messages received so far (lets the GUI notice new ones).
long long getResourceStatusCount();

#endif
