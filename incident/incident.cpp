#include "incident.h"
#include "../common/logging/event_logger.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <mutex>
#include <sstream>

using namespace std;

namespace {
constexpr int MAX_INCIDENTS = 1000;
Incident incidents[MAX_INCIDENTS];
int incidentCount = 0;
string gIncidentsFile = "data/incidents.txt";
std::mutex gIncidentsMutex;

string formatEpoch(long long epoch) {
    if (epoch <= 0) return "";
    std::time_t t = static_cast<std::time_t>(epoch);
    std::tm tmBuf {};
    localtime_r(&t, &tmBuf);
    std::ostringstream oss;
    oss << std::put_time(&tmBuf, "%Y-%m-%d %H:%M:%S");
    return oss.str();
}

long long currentEpochSec() {
    return static_cast<long long>(std::time(nullptr));
}

string trimCopy(const string& s) {
    size_t start = s.find_first_not_of(" \t\r\n");
    if (start == string::npos) return "";
    size_t end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
}

void saveIncidentsLocked() {
    ofstream file(gIncidentsFile);
    if (!file) {
        EventLogger::instance().log("INCIDENT", "ERROR", "Unable to open incidents file for writing: " + gIncidentsFile);
        return;
    }

    for (int i = 0; i < incidentCount; i++) {
        file << incidents[i].id << " "
             << quoted(incidents[i].type) << " "
             << quoted(incidents[i].location) << " "
             << quoted(incidents[i].description) << " "
             << static_cast<int>(incidents[i].priority) << " "
             << static_cast<int>(incidents[i].status) << " "
             << incidents[i].registrationEpoch << " "
             << incidents[i].startEpoch << " "
             << incidents[i].completionEpoch << " "
             << fixed << setprecision(2) << incidents[i].waitingTimeSec << " "
             << fixed << setprecision(2) << incidents[i].turnaroundTimeSec << " "
             << incidents[i].estimatedBurstSec << " "
             << quoted(incidents[i].registrationTime) << " "
             << fixed << setprecision(5) << incidents[i].latitude << " "
             << fixed << setprecision(5) << incidents[i].longitude << " "
             << (incidents[i].hasCoordinates ? 1 : 0) << " "
             << incidents[i].affectedPeople << " "
             << (incidents[i].casualtiesReported ? 1 : 0) << " "
             << quoted(incidents[i].agencyId.empty() ? string("EOC_CENTRAL") : incidents[i].agencyId) << " "
             << incidents[i].duplicateOfId << "\n";
    }
}
}  // namespace

int defaultBurstForPriority(Priority priority) {
    switch (priority) {
        case CRITICAL: return 12;
        case HIGH: return 9;
        case MEDIUM: return 6;
        case LOW: return 4;
        default: return 6;
    }
}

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

bool validateCoordinates(double lat, double lon, string& errorOut) {
    if (std::isnan(lat) || std::isnan(lon) || lat < -90.0 || lat > 90.0 || lon < -180.0 || lon > 180.0) {
        errorOut = "Coordinates must have latitude in [-90, 90] and longitude in [-180, 180].";
        return false;
    }
    return true;
}

bool validateIncidentInput(const string& type,
                           const string& location,
                           const string& description,
                           int priorityVal,
                           string& errorOut) {
    string t = trimCopy(type);
    string l = trimCopy(location);
    string d = trimCopy(description);

    if (t.empty() || t.size() > 100) {
        errorOut = "Incident type is required (1-100 characters).";
        return false;
    }
    if (l.empty() || l.size() > 160) {
        errorOut = "Incident location is required (1-160 characters).";
        return false;
    }
    if (d.size() < 3 || d.size() > 2000) {
        errorOut = "Incident description must be between 3 and 2000 characters.";
        return false;
    }
    if (priorityVal < 1 || priorityVal > 4) {
        errorOut = "Priority must be between 1 (Critical) and 4 (Low).";
        return false;
    }
    return true;
}

bool validateIncidentExtended(const Incident& item, string& errorOut) {
    if (!validateIncidentInput(item.type, item.location, item.description,
                               static_cast<int>(item.priority), errorOut)) {
        return false;
    }
    if (item.hasCoordinates && !validateCoordinates(item.latitude, item.longitude, errorOut)) {
        return false;
    }
    if (item.affectedPeople < 0 || item.affectedPeople > 1000000) {
        errorOut = "Affected people count must be between 0 and 1,000,000.";
        return false;
    }
    return true;
}

void addIncident() {
    Incident item;
    cout << "Enter incident type: ";
    cin >> ws;
    getline(cin, item.type);

    cout << "Enter location: ";
    getline(cin, item.location);

    cout << "Enter description: ";
    getline(cin, item.description);

    int p = 0;
    cout << "Priority (1-Critical, 2-High, 3-Medium, 4-Low): ";
    if (!(cin >> p)) {
        cin.clear();
        cin.ignore(numeric_limits<streamsize>::max(), '\n');
        cout << "Invalid priority input!\n";
        return;
    }

    string err;
    if (!validateIncidentInput(item.type, item.location, item.description, p, err)) {
        cout << "Validation failed: " << err << "\n";
        return;
    }

    item.priority = static_cast<Priority>(p);
    item.status = PENDING;

    int newId = 0;
    if (addIncidentRecord(item, &newId)) {
        cout << "Incident #" << newId << " added successfully!\n";
    } else {
        cout << "Failed to add incident (capacity limit reached).\n";
    }
}

void displayIncidents() {
    auto list = getIncidentsSnapshot();
    if (list.empty()) {
        cout << "No incidents found!\n";
        return;
    }

    for (const auto& inc : list) {
        cout << "\nID: " << inc.id
             << "\nType: " << inc.type
             << "\nLocation: " << inc.location
             << "\nDescription: " << inc.description
             << "\nPriority: " << getPriorityName(inc.priority)
             << "\nStatus: " << getStatusName(inc.status)
             << "\nRegistered: " << inc.registrationTime
             << "\n-------------------------\n";
    }
}

void updateIncidentStatus() {
    int id = 0;
    cout << "Enter incident ID: ";
    if (!(cin >> id)) {
        cin.clear();
        cin.ignore(numeric_limits<streamsize>::max(), '\n');
        cout << "Invalid ID!\n";
        return;
    }

    int s = 0;
    cout << "1. Pending\n2. In Progress\n3. Resolved\nEnter new status: ";
    if (!(cin >> s) || s < 1 || s > 3) {
        cin.clear();
        cin.ignore(numeric_limits<streamsize>::max(), '\n');
        cout << "Invalid status!\n";
        return;
    }

    if (updateIncidentStatusById(id, static_cast<Status>(s - 1))) {
        cout << "Status updated successfully!\n";
    } else {
        cout << "Incident not found!\n";
    }
}

const Incident* getIncidents() {
    return incidents;
}

int getIncidentCount() {
    std::lock_guard<std::mutex> lock(gIncidentsMutex);
    return incidentCount;
}

std::vector<Incident> getIncidentsSnapshot() {
    std::lock_guard<std::mutex> lock(gIncidentsMutex);
    return std::vector<Incident>(incidents, incidents + incidentCount);
}

bool getIncidentById(int id, Incident& outIncident) {
    std::lock_guard<std::mutex> lock(gIncidentsMutex);
    for (int i = 0; i < incidentCount; i++) {
        if (incidents[i].id == id) {
            outIncident = incidents[i];
            return true;
        }
    }
    return false;
}

bool addIncidentRecord(const Incident& item, int* assignedIdOut) {
    string err;
    if (!validateIncidentExtended(item, err)) {
        EventLogger::instance().log("INCIDENT", "WARN", "Rejected invalid incident: " + err);
        return false;
    }

    Incident savedItem;
    {
        std::lock_guard<std::mutex> lock(gIncidentsMutex);
        if (incidentCount >= MAX_INCIDENTS) {
            EventLogger::instance().log("INCIDENT", "ERROR", "Incident storage capacity reached.");
            return false;
        }

        int maxId = 0;
        for (int i = 0; i < incidentCount; i++) {
            if (incidents[i].id > maxId) maxId = incidents[i].id;
        }

        savedItem = item;
        savedItem.type = trimCopy(item.type);
        savedItem.location = trimCopy(item.location);
        savedItem.description = trimCopy(item.description);
        savedItem.id = maxId + 1;
        savedItem.status = PENDING;
        if (savedItem.agencyId.empty()) savedItem.agencyId = "EOC_CENTRAL";

        if (savedItem.registrationEpoch <= 0) {
            savedItem.registrationEpoch = currentEpochSec();
        }
        if (savedItem.registrationTime.empty()) {
            savedItem.registrationTime = formatEpoch(savedItem.registrationEpoch);
        }
        if (savedItem.estimatedBurstSec <= 0) {
            savedItem.estimatedBurstSec = defaultBurstForPriority(savedItem.priority);
        }

        incidents[incidentCount++] = savedItem;
        saveIncidentsLocked();
    }

    if (assignedIdOut) *assignedIdOut = savedItem.id;

    EventLogger::instance().log(
        "INCIDENT", "INFO",
        "Registered Incident #" + to_string(savedItem.id) + " [" + savedItem.type +
            "] at " + savedItem.location + " (Priority: " + getPriorityName(savedItem.priority) + ")"
    );
    return true;
}

bool updateIncidentStatusById(int id, Status status) {
    bool found = false;
    string logMsg;

    {
        std::lock_guard<std::mutex> lock(gIncidentsMutex);
        for (int i = 0; i < incidentCount; i++) {
            if (incidents[i].id == id) {
                long long now = currentEpochSec();
                incidents[i].status = status;

                if (status == IN_PROGRESS && incidents[i].startEpoch == 0) {
                    incidents[i].startEpoch = now;
                    if (incidents[i].registrationEpoch > 0) {
                        incidents[i].waitingTimeSec =
                            static_cast<double>(std::max<long long>(0, now - incidents[i].registrationEpoch));
                    }
                } else if (status == RESOLVED) {
                    if (incidents[i].startEpoch == 0) incidents[i].startEpoch = now;
                    incidents[i].completionEpoch = now;
                    if (incidents[i].registrationEpoch > 0) {
                        incidents[i].turnaroundTimeSec =
                            static_cast<double>(std::max<long long>(1, now - incidents[i].registrationEpoch));
                    }
                }

                saveIncidentsLocked();
                found = true;
                logMsg = "Incident #" + to_string(id) + " status updated to " + getStatusName(status);
                break;
            }
        }
    }

    if (found) EventLogger::instance().log("INCIDENT", "INFO", logMsg);
    return found;
}

bool updateIncidentPriorityById(int id, Priority newPriority) {
    if (static_cast<int>(newPriority) < 1 || static_cast<int>(newPriority) > 4) return false;
    std::lock_guard<std::mutex> lock(gIncidentsMutex);
    for (int i = 0; i < incidentCount; i++) {
        if (incidents[i].id == id) {
            incidents[i].priority = newPriority;
            saveIncidentsLocked();
            EventLogger::instance().log("INCIDENT", "INFO",
                                        "Incident #" + to_string(id) + " priority updated to " + getPriorityName(newPriority));
            return true;
        }
    }
    return false;
}

bool updateIncidentCoordinatesById(int id, double lat, double lon) {
    string err;
    if (!validateCoordinates(lat, lon, err)) return false;
    std::lock_guard<std::mutex> lock(gIncidentsMutex);
    for (int i = 0; i < incidentCount; i++) {
        if (incidents[i].id == id) {
            incidents[i].latitude = lat;
            incidents[i].longitude = lon;
            incidents[i].hasCoordinates = true;
            saveIncidentsLocked();
            return true;
        }
    }
    return false;
}

bool updateIncidentAgencyById(int id, const string& agencyId) {
    if (trimCopy(agencyId).empty()) return false;
    std::lock_guard<std::mutex> lock(gIncidentsMutex);
    for (int i = 0; i < incidentCount; i++) {
        if (incidents[i].id == id) {
            incidents[i].agencyId = trimCopy(agencyId);
            saveIncidentsLocked();
            return true;
        }
    }
    return false;
}

bool linkDuplicateIncident(int duplicateId, int primaryId) {
    if (duplicateId <= 0 || primaryId <= 0 || duplicateId == primaryId) return false;
    std::lock_guard<std::mutex> lock(gIncidentsMutex);
    bool primaryExists = false;
    int dupIdx = -1;
    for (int i = 0; i < incidentCount; i++) {
        if (incidents[i].id == primaryId) primaryExists = true;
        if (incidents[i].id == duplicateId) dupIdx = i;
    }
    if (!primaryExists || dupIdx == -1) return false;
    incidents[dupIdx].duplicateOfId = primaryId;
    saveIncidentsLocked();
    EventLogger::instance().log("INCIDENT", "INFO",
                                "Linked Incident #" + to_string(duplicateId) + " as related/duplicate of #" + to_string(primaryId));
    return true;
}

bool completeIncidentById(int id, string* errorOut) {
    Incident current;
    if (!getIncidentById(id, current)) {
        if (errorOut) *errorOut = "Incident #" + to_string(id) + " not found.";
        return false;
    }
    if (current.status == RESOLVED) {
        if (errorOut) *errorOut = "Incident #" + to_string(id) + " is already resolved.";
        return false;
    }
    if (current.status != IN_PROGRESS) {
        if (errorOut) *errorOut = "Only In Progress incidents can be completed.";
        return false;
    }
    return updateIncidentStatusById(id, RESOLVED);
}

void setIncidentsDataFile(const string& path) {
    std::lock_guard<std::mutex> lock(gIncidentsMutex);
    gIncidentsFile = path;
}

string getIncidentsDataFile() {
    std::lock_guard<std::mutex> lock(gIncidentsMutex);
    return gIncidentsFile;
}

void clearIncidentsInMemory() {
    std::lock_guard<std::mutex> lock(gIncidentsMutex);
    incidentCount = 0;
}

void saveIncidents() {
    std::lock_guard<std::mutex> lock(gIncidentsMutex);
    saveIncidentsLocked();
}

void loadIncidents() {
    std::lock_guard<std::mutex> lock(gIncidentsMutex);
    ifstream file(gIncidentsFile);
    if (!file) {
        EventLogger::instance().log("INCIDENT", "WARN", "Incidents file not found (" + gIncidentsFile + "); starting empty.");
        return;
    }

    incidentCount = 0;
    string line;
    int corruptCount = 0;

    while (incidentCount < MAX_INCIDENTS && std::getline(file, line)) {
        if (trimCopy(line).empty()) continue;

        stringstream row(line);
        Incident item;
        int priority = 0;
        int status = 0;

        if (!(row >> item.id
                  >> quoted(item.type)
                  >> quoted(item.location)
                  >> quoted(item.description)
                  >> priority
                  >> status)) {
            corruptCount++;
            continue;
        }

        if (item.id <= 0 || priority < 1 || priority > 4 || status < 0 || status > 2) {
            corruptCount++;
            continue;
        }

        item.priority = static_cast<Priority>(priority);
        item.status = static_cast<Status>(status);
        item.estimatedBurstSec = defaultBurstForPriority(item.priority);

        long long regEpoch = 0, startEp = 0, compEp = 0;
        double waitSec = 0.0, turnSec = 0.0;
        int burst = item.estimatedBurstSec;
        string regStr;

        if (row >> regEpoch >> startEp >> compEp >> waitSec >> turnSec >> burst) {
            item.registrationEpoch = regEpoch;
            item.startEpoch = startEp;
            item.completionEpoch = compEp;
            item.waitingTimeSec = waitSec;
            item.turnaroundTimeSec = turnSec;
            if (burst > 0) item.estimatedBurstSec = burst;
            row >> std::ws;
            if (row.peek() == '"') {
                row >> quoted(regStr);
                item.registrationTime = regStr;
            }
            double lat = 0.0, lon = 0.0;
            int hasCoord = 0, aff = 0, cas = 0, dupId = 0;
            string ag;
            if (row >> lat >> lon >> hasCoord >> aff >> cas >> quoted(ag) >> dupId) {
                item.latitude = lat;
                item.longitude = lon;
                item.hasCoordinates = (hasCoord != 0);
                item.affectedPeople = std::max(0, aff);
                item.casualtiesReported = (cas != 0);
                item.agencyId = ag.empty() ? "EOC_CENTRAL" : ag;
                item.duplicateOfId = dupId;
            }
        }

        if (item.registrationTime.empty()) {
            item.registrationTime = item.registrationEpoch > 0 ? formatEpoch(item.registrationEpoch) : "Legacy Record";
        }

        bool dup = false;
        for (int i = 0; i < incidentCount; i++) {
            if (incidents[i].id == item.id) {
                dup = true;
                break;
            }
        }
        if (dup) {
            corruptCount++;
            continue;
        }

        incidents[incidentCount++] = item;
    }

    if (corruptCount > 0) {
        EventLogger::instance().log(
            "INCIDENT", "WARN",
            "Skipped " + to_string(corruptCount) + " malformed or duplicate incident record(s) while loading."
        );
    }
    EventLogger::instance().log("INCIDENT", "INFO", "Loaded " + to_string(incidentCount) + " incident(s) from " + gIncidentsFile);
}
