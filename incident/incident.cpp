
#include "incident.h"
#include <iostream>
#include <limits>
#include <fstream>
#include <iomanip>
using namespace std;

Incident incidents[100];
int incidentCount = 0;

string getPriorityName(Priority priority) {
    switch (priority) {
        case CRITICAL: return "Critical";
        case HIGH: return "High";
        case MEDIUM: return "Medium";
        case LOW: return "Low";
        default: return "Unknown";
    }
}

string getStatusName(Status status) {
    switch (status) {
        case PENDING: return "Pending";
        case IN_PROGRESS: return "In Progress";
        case RESOLVED: return "Resolved";
        default: return "Unknown";
    }
}

void addIncident() {
    if (incidentCount >= 100) {
        cout << "Incident limit reached!\n";
        return;
    }

    Incident item;

    item.id = incidentCount + 1;

    cout << "Enter incident type: ";
    cin >> ws;
    getline(cin, item.type);

    cout << "Enter location: ";
    getline(cin, item.location);

    cout << "Enter description: ";
    getline(cin, item.description);

    int p;

    cout << "Priority (1-Critical, 2-High, 3-Medium, 4-Low): ";
    cin >> p;

    if (p < 1 || p > 4) {
        cout << "Invalid priority!\n";
        return;
    }

    item.priority = static_cast<Priority>(p);
    item.status = PENDING;

    incidents[incidentCount] = item;
    incidentCount++;

    saveIncidents();

    cout << "Incident added successfully!\n";
}

void displayIncidents() {
    if (incidentCount == 0) {
        cout << "No incidents found!\n";
        return;
    }

    for (int i = 0; i < incidentCount; i++) {
        cout << "\nID: " << incidents[i].id;
        cout << "\nType: " << incidents[i].type;
        cout << "\nLocation: " << incidents[i].location;
        cout << "\nDescription: " << incidents[i].description;
        cout << "\nPriority: " << getPriorityName(incidents[i].priority);
        cout << "\nStatus: " << getStatusName(incidents[i].status);
        cout << "\n-------------------------\n";
    }
}

void updateIncidentStatus() {
    int id;

    cout << "Enter incident ID: ";
    cin >> id;

    for (int i = 0; i < incidentCount; i++) {
        if (incidents[i].id == id) {
            int s;

            cout << "1. Pending\n";
            cout << "2. In Progress\n";
            cout << "3. Resolved\n";
            cout << "Enter new status: ";
            cin >> s;

            if (s < 1 || s > 3) {
                cout << "Invalid status!\n";
                return;
            }

            if (updateIncidentStatusById(id, static_cast<Status>(s - 1))) {
                cout << "Status updated successfully!\n";
            }

            return;
        }
    }

    cout << "Incident not found!\n";
}

const Incident* getIncidents() {
    return incidents;
}

int getIncidentCount() {
    return incidentCount;
}

bool addIncidentRecord(const Incident& item) {
    if (incidentCount >= 100) {
        return false;
    }

    Incident newItem = item;
    newItem.id = incidentCount + 1;

    incidents[incidentCount] = newItem;
    incidentCount++;

    saveIncidents();

    return true;
}

bool updateIncidentStatusById(int id, Status status) {
    for (int i = 0; i < incidentCount; i++) {
        if (incidents[i].id == id) {
            incidents[i].status = status;
            saveIncidents();
            return true;
        }
    }

    return false;
}

void saveIncidents() {
    ofstream file("data/incidents.txt");

    if (!file) {
        cout << "Unable to save incidents!\n";
        return;
    }

    for (int i = 0; i < incidentCount; i++) {
        file << incidents[i].id << " "
             << quoted(incidents[i].type) << " "
             << quoted(incidents[i].location) << " "
             << quoted(incidents[i].description) << " "
             << static_cast<int>(incidents[i].priority) << " "
             << static_cast<int>(incidents[i].status) << "\n";
    }
}

void loadIncidents() {
    ifstream file("data/incidents.txt");

    if (!file)
        return;

    incidentCount = 0;

    while (incidentCount < 100) {
        Incident item;
        int priority, status;

        if (!(file >> item.id
                  >> quoted(item.type)
                  >> quoted(item.location)
                  >> quoted(item.description)
                  >> priority
                  >> status))
            break;

        if (priority < 1 || priority > 4 || status < 0 || status > 2)
            continue;

        item.priority = static_cast<Priority>(priority);
        item.status = static_cast<Status>(status);

        incidents[incidentCount] = item;
        incidentCount++;
    }
}
