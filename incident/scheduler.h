
#ifndef SCHEDULER_H
#define SCHEDULER_H

#include "incident.h"

bool processNextFCFS(Incident &processedIncident);
bool processNextPriority(Incident &processedIncident);

#endif
