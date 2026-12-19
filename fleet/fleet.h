#ifndef FLEET_H
#define FLEET_H

#include <iostream>
#include <string>
#include <vector>

using namespace std;

enum VehicleStatus {
    AVAILABLE = 0,
    ASSIGNED = 1
};

struct Vehicle {
    int id = 0;
    string type;
    string location;
    VehicleStatus status = AVAILABLE;
    int incidentId = 0;
    double estimatedResponseMin = 8.0;
    int completedDispatches = 0;
    string lastAssignedTime;
};

void addVehicle();
void displayVehicles();
void assignVehicle();
void releaseVehicle();
void fleetMenu();

const Vehicle* getVehicles();
int getVehicleCount();
std::vector<Vehicle> getVehiclesSnapshot();
bool getVehicleById(int vehicleId, Vehicle& outVehicle);

bool validateVehicleInput(const string& type,
                          const string& location,
                          double estResponseMin,
                          string& errorOut);

double defaultResponseMinutesForType(const string& type);

bool addVehicleRecord(const Vehicle& item, int* assignedIdOut = nullptr);
bool assignVehicleRecord(int vehicleId, int incidentId, bool allowExternalIncident = true);
bool releaseVehicleRecord(int vehicleId);

void setVehiclesDataFile(const string& path);
string getVehiclesDataFile();
void clearVehiclesInMemory();

void saveVehicles();
void loadVehicles();

#endif
