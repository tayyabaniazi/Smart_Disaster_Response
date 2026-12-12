
#ifndef INCIDENT_H
#define INCIDENT_H

#include <iostream>
#include <string>
using namespace std;

enum Priority {
    CRITICAL = 1,
        HIGH = 2,
            MEDIUM = 3,
                LOW = 4
                };

                enum Status {
                        PENDING,
                            IN_PROGRESS,
                                RESOLVED
                                };

                                struct Incident {
                                        int id;
                                            string type;
                                                string location;
                                                    string description;
                                                        Priority priority;
                                                            Status status;
                                                            };

                                                            void addIncident();
                                                            void displayIncidents();
                                                            void updateIncidentStatus();

                                                            string getPriorityName(Priority priority);
                                                            string getStatusName(Status status);
const Incident* getIncidents();
int getIncidentCount();
bool addIncidentRecord(const Incident& item);
void saveIncidents();
void loadIncidents();
                                                            #endif

                