#include "incident_manager.h"
#include "signal_manager.h"
#include "../common/logging/event_logger.h"

bool registerIncidentWithAlerts(const Incident& input,
                                int* assignedIdOut,
                                bool* signalSentOut,
                                std::string* errorOut) {
    std::string err;
    if (!validateIncidentInput(input.type, input.location, input.description,
                               static_cast<int>(input.priority), err)) {
        if (errorOut) *errorOut = err;
        return false;
    }

    int newId = 0;
    if (!addIncidentRecord(input, &newId)) {
        if (errorOut) *errorOut = "Unable to register incident (capacity limit reached).";
        return false;
    }

    if (assignedIdOut) *assignedIdOut = newId;

    bool sigSent = false;
    if (input.priority == CRITICAL || input.priority == HIGH) {
        sigSent = sendPriorityAlert();
        EventLogger::instance().log(
            "SIGNAL", "WARN",
            "SIGUSR1 priority alert raised for Incident #" + std::to_string(newId) +
                " (" + getPriorityName(input.priority) + ")"
        );
    }
    if (signalSentOut) *signalSentOut = sigSent;

    return true;
}
