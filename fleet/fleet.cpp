
#include "fleet.h"
#include "../incident/incident.h"
#include <fstream>
#include <iomanip>
using namespace std;

Vehicle vehicles[100];
int vehicleCount = 0;

void addVehicle() {
    if (vehicleCount >= 100) {
        cout << "Vehicle limit reached!\n";
        return;
    }

    Vehicle v;

    v.id = vehicleCount + 1;

    cout << "Enter vehicle type: ";
    cin >> ws;
    getline(cin, v.type);

    cout << "Enter vehicle location: ";
    getline(cin, v.location);

    v.status = AVAILABLE;
    v.incidentId = 0;

    vehicles[vehicleCount] = v;
    vehicleCount++;

    saveVehicles();

    cout << "Vehicle added successfully!\n";
}

void displayVehicles() {
    if (vehicleCount == 0) {
        cout << "No vehicles registered!\n";
        return;
    }

    for (int i = 0; i < vehicleCount; i++) {
        cout << "\nVehicle ID: " << vehicles[i].id;
        cout << "\nType: " << vehicles[i].type;
        cout << "\nLocation: " << vehicles[i].location;
        cout << "\nStatus: ";

        if (vehicles[i].status == AVAILABLE)
            cout << "Available";
        else
            cout << "Assigned";

        if (vehicles[i].status == ASSIGNED)
            cout << "\nIncident ID: " << vehicles[i].incidentId;

        cout << "\n----------------------\n";
    }
}

void assignVehicle() {
    int id, incidentId;

    cout << "Enter vehicle ID: ";
    cin >> id;

    if (id < 1 || id > vehicleCount) {
        cout << "Vehicle not found!\n";
        return;
    }

    if (vehicles[id - 1].status == ASSIGNED) {
        cout << "Vehicle already assigned!\n";
        return;
    }

    cout << "Enter incident ID: ";
    cin >> incidentId;

    if (incidentId < 1 || incidentId > getIncidentCount()) {
        cout << "Incident not found!\n";
        return;
    }

    vehicles[id - 1].status = ASSIGNED;
    vehicles[id - 1].incidentId = incidentId;

    saveVehicles();

    cout << "Vehicle assigned successfully!\n";
}

void releaseVehicle() {
    int id;

    cout << "Enter vehicle ID: ";
    cin >> id;

    if (id < 1 || id > vehicleCount) {
        cout << "Vehicle not found!\n";
        return;
    }

    vehicles[id - 1].status = AVAILABLE;
    vehicles[id - 1].incidentId = 0;

    saveVehicles();

    cout << "Vehicle released successfully!\n";
}

void fleetMenu() {
    int choice;

    do {
        cout << "\n===== FLEET MANAGEMENT =====\n";
        cout << "1. Add Vehicle\n";
        cout << "2. Display Vehicles\n";
        cout << "3. Assign Vehicle\n";
        cout << "4. Release Vehicle\n";
        cout << "5. Back to Main Menu\n";
        cout << "Enter choice: ";

        cin >> choice;

        switch (choice) {
            case 1:
                addVehicle();
                break;

            case 2:
                displayVehicles();
                break;

            case 3:
                assignVehicle();
                break;

            case 4:
                releaseVehicle();
                break;

            case 5:
                cout << "Returning to Main Menu...\n";
                break;

            default:
                cout << "Invalid choice!\n";
        }

    } while (choice != 5);
}

// GUI Backend Functions

const Vehicle* getVehicles() {
    return vehicles;
}

int getVehicleCount() {
    return vehicleCount;
}

bool addVehicleRecord(const Vehicle& item) {
    if (vehicleCount >= 100) {
        return false;
    }

    Vehicle newVehicle = item;
    newVehicle.id = vehicleCount + 1;
    newVehicle.status = AVAILABLE;
    newVehicle.incidentId = 0;

    vehicles[vehicleCount] = newVehicle;
    vehicleCount++;

    saveVehicles();

    return true;
}

bool assignVehicleRecord(int vehicleId, int incidentId) {
    if (vehicleId < 1 || vehicleId > vehicleCount)
        return false;

    if (incidentId < 1 || incidentId > getIncidentCount())
        return false;

    if (vehicles[vehicleId - 1].status == ASSIGNED)
        return false;

    vehicles[vehicleId - 1].status = ASSIGNED;
    vehicles[vehicleId - 1].incidentId = incidentId;

    saveVehicles();

    return true;
}

bool releaseVehicleRecord(int vehicleId) {
    if (vehicleId < 1 || vehicleId > vehicleCount)
        return false;

    if (vehicles[vehicleId - 1].status == AVAILABLE)
        return false;

    vehicles[vehicleId - 1].status = AVAILABLE;
    vehicles[vehicleId - 1].incidentId = 0;

    saveVehicles();

    return true;
}

// Save Vehicles

void saveVehicles() {
    ofstream file("data/vehicles.txt");

    if (!file) {
        cout << "Unable to save vehicles!\n";
        return;
    }

    for (int i = 0; i < vehicleCount; i++) {
        file << vehicles[i].id << " "
             << quoted(vehicles[i].type) << " "
             << quoted(vehicles[i].location) << " "
             << static_cast<int>(vehicles[i].status) << " "
             << vehicles[i].incidentId << "\n";
    }
}

// Load Vehicles

void loadVehicles() {
    ifstream file("data/vehicles.txt");

    if (!file)
        return;

    vehicleCount = 0;

    while (vehicleCount < 100) {
        Vehicle v;
        int status;

        if (!(file >> v.id
                  >> quoted(v.type)
                  >> quoted(v.location)
                  >> status
                  >> v.incidentId))
            break;

        if (status < 0 || status > 1)
            continue;

        v.status = static_cast<VehicleStatus>(status);

        vehicles[vehicleCount] = v;
        vehicleCount++;
    }
}
