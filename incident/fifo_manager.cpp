
#include "fifo_manager.h"

#include <iostream>
#include <string>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cerrno>

using namespace std;

bool sendIncidentToFleet(const Incident& incident) {

    const char* fifoPath = "/tmp/incident_fifo";

    if (mkfifo(fifoPath, 0666) == -1 && errno != EEXIST) {
        perror("FIFO creation failed");
        return false;
    }

    int fd = open(fifoPath, O_WRONLY | O_NONBLOCK);

    if (fd == -1) {
        cerr << "Fleet Dispatcher is not running!" << endl;
        return false;
    }

    string message =
        "Incident ID: " + to_string(incident.id) +
        " | Location: " + incident.location +
        " | Severity: " + getPriorityName(incident.priority);

    ssize_t result = write(fd, message.c_str(), message.length());

    close(fd);

    if (result == -1) {
        perror("FIFO write failed");
        return false;
    }

    cout << "Incident sent to Fleet Dispatcher!" << endl;

    return true;
}
