
#include "incident.h"
#include <iostream>
using namespace std;

int main() {
    int choice;

        do {
    cout << "\n===== SMART DISASTER RESPONSE SYSTEM =====\n";
    cout << "1. Add Incident\n";
   cout << "2. Display Incidents\n";
                                        cout << "3. Update Incident Status\n";
                                                cout << "4. Exit\n";
                                                        cout << "Enter choice: ";
                                                                cin >> choice;

                                                                        switch (choice) {
                                                                                    case 1:
                                                                                                    addIncident();
                                                                                                                    break;

                                                                                                                                case 2:
                                                                                                                                                displayIncidents();
                                                                                                                                                                break;

                                                                                                                                                                            case 3:
                                                                                                                                                                                            updateIncidentStatus();
                                                                                                                                                                                                            break;

                                                                                                                                                                                                                        case 4:
                                                                                                                                                                                                                                        cout << "Exiting System...\n";
                                                                                                                                                                                                                                                        break;

                                                                                                                                                                                                                                                                    default:
                                                                                                                                                                                                                                                                                    cout << "Invalid Choice!\n";
                                                                                                                                                                                                                                                                                            }

                                                                                                                                                                                                                                                                                                } while (choice != 4);

                                                                                                                                                                                                                                                                                                    return 0;
                             }
