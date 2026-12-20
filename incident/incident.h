#ifndef INCIDENT_H
#define INCIDENT_H

#include <ctime>
#include <iostream>
#include <string>
#include <vector>

using namespace std;

enum Priority {
    CRITICAL = 1,
    HIGH = 2,
    MEDIUM = 3,
    LOW = 4
};

enum Status {
    PENDING = 0,
    IN_PROGRESS = 1,
    RESOLVED = 2
};

struct Incident {
    int id = 0;
    string type;
    string location;
    string description;
    Priority priority = MEDIUM;
    Status status = PENDING;
    string registrationTime;
    long long registrationEpoch = 0;
    long long startEpoch = 0;
    long long completionEpoch = 0;
    double waitingTimeSec = 0.0;
    double turnaroundTimeSec = 0.0;
    int estimatedBurstSec = 6;

    // Platform upgrade fields (backward compatible defaults)
    double latitude = 0.0;
    double longitude = 0.0;
    bool hasCoordinates = false;
    int affectedPeople = 0;
    bool casualtiesReported = false;
    string agencyId = "EOC_CENTRAL";
    int duplicateOfId = 0;
};

void addIncident();
void displayIncidents();
void updateIncidentStatus();

string getPriorityName(Priority priority);
string getStatusName(Status status);
int defaultBurstForPriority(Priority priority);

const Incident* getIncidents();
int getIncidentCount();
std::vector<Incident> getIncidentsSnapshot();
bool getIncidentById(int id, Incident& outIncident);

bool validateCoordinates(double lat, double lon, string& errorOut);
bool validateIncidentInput(const string& type,
                           const string& location,
                           const string& description,
                           int priorityVal,
                           string& errorOut);
bool validateIncidentExtended(const Incident& item, string& errorOut);

bool addIncidentRecord(const Incident& item, int* assignedIdOut = nullptr);
bool updateIncidentStatusById(int id, Status status);
bool updateIncidentPriorityById(int id, Priority newPriority);
bool updateIncidentCoordinatesById(int id, double lat, double lon);
bool updateIncidentAgencyById(int id, const string& agencyId);
bool linkDuplicateIncident(int duplicateId, int primaryId);
bool completeIncidentById(int id, string* errorOut = nullptr);

void setIncidentsDataFile(const string& path);
string getIncidentsDataFile();
void clearIncidentsInMemory();

void saveIncidents();
void loadIncidents();

#endif
