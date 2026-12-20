#ifndef INCIDENT_MANAGER_H
#define INCIDENT_MANAGER_H

#include "incident.h"
#include <string>

/**
 * Coordinates incident registration, alert generation, and SIGUSR1 notification.
 */
bool registerIncidentWithAlerts(const Incident& input,
                                int* assignedIdOut = nullptr,
                                bool* signalSentOut = nullptr,
                                std::string* errorOut = nullptr);

#endif
