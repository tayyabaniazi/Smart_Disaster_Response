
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
