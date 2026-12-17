
#include "scheduler.h"

bool processNextFCFS(Incident &processedIncident) {
    const Incident* incidents = getIncidents();
    int count = getIncidentCount();

    for (int i = 0; i < count; i++) {
        if (incidents[i].status == PENDING) {
            processedIncident = incidents[i];

            if (updateIncidentStatusById(
                    incidents[i].id, IN_PROGRESS)) {

                processedIncident.status = IN_PROGRESS;
                return true;
            }

            return false;
        }
    }

    return false;
}

bool processNextPriority(Incident &processedIncident) {
    const Incident* incidents = getIncidents();
    int count = getIncidentCount();

    int selectedIndex = -1;

    for (int i = 0; i < count; i++) {
        if (incidents[i].status != PENDING) {
            continue;
        }

        if (selectedIndex == -1 ||
            incidents[i].priority < incidents[selectedIndex].priority) {

            selectedIndex = i;
        }
    }

    if (selectedIndex == -1) {
        return false;
    }

    processedIncident = incidents[selectedIndex];

    if (updateIncidentStatusById(
            processedIncident.id, IN_PROGRESS)) {

        processedIncident.status = IN_PROGRESS;
        return true;
    }

    return false;
}
