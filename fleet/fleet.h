
#ifndef FLEET_H
#define FLEET_H

#include <iostream>
#include <string>
using namespace std;

enum VehicleStatus {
    AVAILABLE,
    ASSIGNED
};

struct Vehicle {
    int id;
    string type;
    string location;
    VehicleStatus status;
    int incidentId;
};

void addVehicle();
void displayVehicles();
void assignVehicle();
void releaseVehicle();
void fleetMenu();

const Vehicle* getVehicles();
int getVehicleCount();
const Vehicle* getVehicles();
int getVehicleCount();

bool addVehicleRecord(const Vehicle& item);
bool assignVehicleRecord(int vehicleId, int incidentId);
bool releaseVehicleRecord(int vehicleId);

void saveVehicles();
void loadVehicles();
#endif
