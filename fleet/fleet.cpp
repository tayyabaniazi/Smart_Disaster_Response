#include "fleet.h"
#include "../incident/incident.h"

#include <algorithm>
#include <cctype>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <mutex>
#include <sstream>

using namespace std;

namespace {
constexpr int MAX_VEHICLES = 500;
Vehicle vehicles[MAX_VEHICLES];
int vehicleCount = 0;
string gVehiclesFile = "data/vehicles.txt";
std::mutex gFleetMutex;

string trimStr(const string& s) {
    size_t start = s.find_first_not_of(" \t\r\n");
    if (start == string::npos) return "";
    size_t end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
}

string nowTimeFormatted() {
    std::time_t t = std::time(nullptr);
    std::tm tmBuf {};
    localtime_r(&t, &tmBuf);
    std::ostringstream oss;
    oss << std::put_time(&tmBuf, "%Y-%m-%d %H:%M:%S");
    return oss.str();
}

void saveVehiclesLocked() {
    ofstream file(gVehiclesFile);
    if (!file) {
        cout << "Unable to save vehicles to " << gVehiclesFile << "\n";
        return;
    }

    for (int i = 0; i < vehicleCount; i++) {
        file << vehicles[i].id << " "
             << quoted(vehicles[i].type) << " "
             << quoted(vehicles[i].location) << " "
             << static_cast<int>(vehicles[i].status) << " "
             << vehicles[i].incidentId << " "
             << fixed << setprecision(1) << vehicles[i].estimatedResponseMin << " "
             << vehicles[i].completedDispatches << " "
             << quoted(vehicles[i].lastAssignedTime) << "\n";
    }
}
}  // namespace

double defaultResponseMinutesForType(const string& type) {
    string lower = type;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (lower.find("police") != string::npos) return 5.0;
    if (lower.find("ambulance") != string::npos) return 6.0;
    if (lower.find("fire") != string::npos) return 7.0;
    if (lower.find("rescue") != string::npos) return 9.0;
    if (lower.find("disaster") != string::npos) return 11.0;
    return 8.0;
}

bool validateVehicleInput(const string& type,
                          const string& location,
                          double estResponseMin,
                          string& errorOut) {
    if (trimStr(type).empty()) {
        errorOut = "Vehicle type cannot be empty.";
        return false;
    }
    if (trimStr(location).empty()) {
        errorOut = "Vehicle location cannot be empty.";
        return false;
    }
    if (estResponseMin <= 0.0 || estResponseMin > 240.0) {
        errorOut = "Estimated response time must be between 1 and 240 minutes.";
        return false;
    }
    return true;
}

void addVehicle() {
    Vehicle v;
    cout << "Enter vehicle type (Ambulance/Fire Truck/Rescue Vehicle/Police Vehicle/Disaster Response Unit): ";
    cin >> ws;
    getline(cin, v.type);

    cout << "Enter vehicle location: ";
    getline(cin, v.location);

    v.estimatedResponseMin = defaultResponseMinutesForType(v.type);
    int newId = 0;
    if (addVehicleRecord(v, &newId)) {
        cout << "Vehicle #" << newId << " added successfully!\n";
    } else {
        cout << "Failed to add vehicle (invalid input or limit reached).\n";
    }
}

void displayVehicles() {
    auto list = getVehiclesSnapshot();
    if (list.empty()) {
        cout << "No vehicles registered!\n";
        return;
    }

    for (const auto& v : list) {
        cout << "\nVehicle ID: " << v.id
             << "\nType: " << v.type
             << "\nLocation: " << v.location
             << "\nStatus: " << (v.status == AVAILABLE ? "Available" : "Assigned")
             << "\nEst. Response: " << v.estimatedResponseMin << " min"
             << "\nCompleted Dispatches: " << v.completedDispatches;
        if (v.status == ASSIGNED) {
            cout << "\nAssigned Incident ID: " << v.incidentId;
        }
        cout << "\n----------------------\n";
    }
}

void assignVehicle() {
    int id = 0, incidentId = 0;
    cout << "Enter vehicle ID: ";
    if (!(cin >> id)) {
        cin.clear();
        cin.ignore(numeric_limits<streamsize>::max(), '\n');
        cout << "Invalid vehicle ID!\n";
        return;
    }
    cout << "Enter incident ID: ";
    if (!(cin >> incidentId)) {
        cin.clear();
        cin.ignore(numeric_limits<streamsize>::max(), '\n');
        cout << "Invalid incident ID!\n";
        return;
    }

    if (assignVehicleRecord(id, incidentId, false)) {
        cout << "Vehicle assigned successfully!\n";
    } else {
        cout << "Assignment failed (vehicle unavailable/missing or invalid incident ID).\n";
    }
}

void releaseVehicle() {
    int id = 0;
    cout << "Enter vehicle ID: ";
    if (!(cin >> id)) {
        cin.clear();
        cin.ignore(numeric_limits<streamsize>::max(), '\n');
        cout << "Invalid vehicle ID!\n";
        return;
    }

    if (releaseVehicleRecord(id)) {
        cout << "Vehicle released successfully!\n";
    } else {
        cout << "Release failed (vehicle not found or already available).\n";
    }
}

void fleetMenu() {
    int choice = 0;
    do {
        cout << "\n===== FLEET MANAGEMENT =====\n";
        cout << "1. Add Vehicle\n";
        cout << "2. Display Vehicles\n";
        cout << "3. Assign Vehicle\n";
        cout << "4. Release Vehicle\n";
        cout << "5. Back to Main Menu\n";
        cout << "Enter choice: ";

        if (!(cin >> choice)) {
            cin.clear();
            cin.ignore(numeric_limits<streamsize>::max(), '\n');
            continue;
        }

        switch (choice) {
            case 1: addVehicle(); break;
            case 2: displayVehicles(); break;
            case 3: assignVehicle(); break;
            case 4: releaseVehicle(); break;
            case 5: cout << "Returning to Main Menu...\n"; break;
            default: cout << "Invalid choice!\n";
        }
    } while (choice != 5);
}

const Vehicle* getVehicles() {
    return vehicles;
}

int getVehicleCount() {
    std::lock_guard<std::mutex> lock(gFleetMutex);
    return vehicleCount;
}

std::vector<Vehicle> getVehiclesSnapshot() {
    std::lock_guard<std::mutex> lock(gFleetMutex);
    return std::vector<Vehicle>(vehicles, vehicles + vehicleCount);
}

bool getVehicleById(int vehicleId, Vehicle& outVehicle) {
    std::lock_guard<std::mutex> lock(gFleetMutex);
    for (int i = 0; i < vehicleCount; i++) {
        if (vehicles[i].id == vehicleId) {
            outVehicle = vehicles[i];
            return true;
        }
    }
    return false;
}

bool addVehicleRecord(const Vehicle& item, int* assignedIdOut) {
    double est = item.estimatedResponseMin > 0.0 ? item.estimatedResponseMin
                                                 : defaultResponseMinutesForType(item.type);
    string err;
    if (!validateVehicleInput(item.type, item.location, est, err)) {
        return false;
    }

    Vehicle saved;
    {
        std::lock_guard<std::mutex> lock(gFleetMutex);
        if (vehicleCount >= MAX_VEHICLES) {
            return false;
        }

        int maxId = 0;
        for (int i = 0; i < vehicleCount; i++) {
            if (vehicles[i].id > maxId) maxId = vehicles[i].id;
        }

        saved = item;
        saved.id = maxId + 1;
        saved.type = trimStr(item.type);
        saved.location = trimStr(item.location);
        saved.status = AVAILABLE;
        saved.incidentId = 0;
        saved.estimatedResponseMin = est;
        saved.completedDispatches = 0;
        saved.lastAssignedTime = "";

        vehicles[vehicleCount++] = saved;
        saveVehiclesLocked();
    }

    if (assignedIdOut) *assignedIdOut = saved.id;
    return true;
}

bool assignVehicleRecord(int vehicleId, int incidentId, bool allowExternalIncident) {
    if (vehicleId <= 0 || incidentId <= 0) return false;

    if (!allowExternalIncident) {
        const Incident* incs = getIncidents();
        int incCount = getIncidentCount();
        bool incidentFound = false;
        for (int i = 0; i < incCount; i++) {
            if (incs[i].id == incidentId) {
                incidentFound = true;
                break;
            }
        }
        if (!incidentFound) return false;
    }

    std::lock_guard<std::mutex> lock(gFleetMutex);
    for (int i = 0; i < vehicleCount; i++) {
        if (vehicles[i].id == vehicleId) {
            if (vehicles[i].status == ASSIGNED) {
                return false;  // Prevent assigning one vehicle to multiple incidents
            }
            vehicles[i].status = ASSIGNED;
            vehicles[i].incidentId = incidentId;
            vehicles[i].lastAssignedTime = nowTimeFormatted();
            saveVehiclesLocked();
            return true;
        }
    }
    return false;
}

bool releaseVehicleRecord(int vehicleId) {
    if (vehicleId <= 0) return false;

    std::lock_guard<std::mutex> lock(gFleetMutex);
    for (int i = 0; i < vehicleCount; i++) {
        if (vehicles[i].id == vehicleId) {
            if (vehicles[i].status == AVAILABLE) {
                return false;
            }
            vehicles[i].status = AVAILABLE;
            vehicles[i].incidentId = 0;
            vehicles[i].completedDispatches++;
            saveVehiclesLocked();
            return true;
        }
    }
    return false;
}

void setVehiclesDataFile(const string& path) {
    std::lock_guard<std::mutex> lock(gFleetMutex);
    gVehiclesFile = path;
}

string getVehiclesDataFile() {
    std::lock_guard<std::mutex> lock(gFleetMutex);
    return gVehiclesFile;
}

void clearVehiclesInMemory() {
    std::lock_guard<std::mutex> lock(gFleetMutex);
    vehicleCount = 0;
}

void saveVehicles() {
    std::lock_guard<std::mutex> lock(gFleetMutex);
    saveVehiclesLocked();
}

void loadVehicles() {
    std::lock_guard<std::mutex> lock(gFleetMutex);
    ifstream file(gVehiclesFile);
    if (!file) return;

    vehicleCount = 0;
    string line;

    while (vehicleCount < MAX_VEHICLES && std::getline(file, line)) {
        if (trimStr(line).empty()) continue;
        stringstream row(line);
        Vehicle v;
        int status = 0;

        if (!(row >> v.id >> quoted(v.type) >> quoted(v.location) >> status >> v.incidentId)) {
            continue;
        }
        if (v.id <= 0 || status < 0 || status > 1) {
            continue;
        }

        v.status = static_cast<VehicleStatus>(status);
        v.estimatedResponseMin = defaultResponseMinutesForType(v.type);
        v.completedDispatches = 0;

        double est = 0.0;
        int completed = 0;
        if (row >> est >> completed) {
            if (est > 0.0) v.estimatedResponseMin = est;
            if (completed >= 0) v.completedDispatches = completed;
            row >> std::ws;
            if (row.peek() == '"') {
                row >> quoted(v.lastAssignedTime);
            }
        }

        bool dup = false;
        for (int i = 0; i < vehicleCount; i++) {
            if (vehicles[i].id == v.id) {
                dup = true;
                break;
            }
        }
        if (dup) continue;

        vehicles[vehicleCount++] = v;
    }
}
