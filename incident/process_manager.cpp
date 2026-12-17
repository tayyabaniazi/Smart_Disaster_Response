
#include "process_manager.h"

#include <iostream>
#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <string>

using namespace std;

bool runIncidentWorker(const Incident& incident) {

    int pipeFD[2];

    if (pipe(pipeFD) == -1) {
        perror("Pipe creation failed");
        return false;
    }

    pid_t pid = fork();

    if (pid < 0) {
        perror("Fork failed");
        close(pipeFD[0]);
        close(pipeFD[1]);
        return false;
    }

    if (pid == 0) {

        close(pipeFD[0]);

        cout << "\nChild process created!" << endl;

        string id = to_string(incident.id);
        string priority = getPriorityName(incident.priority);
        string fd = to_string(pipeFD[1]);

        execl(
            "./incident_worker",
            "incident_worker",
            id.c_str(),
            incident.type.c_str(),
            incident.location.c_str(),
            priority.c_str(),
            fd.c_str(),
            (char*)nullptr
        );

        perror("Exec failed");
        close(pipeFD[1]);
        _exit(127);
    }

    close(pipeFD[1]);

    cout << "\nParent process waiting for worker data..." << endl;

    char buffer[1024];
    string workerResult;

    ssize_t bytesRead;

    while ((bytesRead = read(pipeFD[0], buffer, sizeof(buffer))) > 0) {
        workerResult.append(buffer, bytesRead);
    }

    close(pipeFD[0]);

    if (bytesRead == -1) {
        perror("Pipe read failed");
    }

    int status;
    pid_t waited;

    do {
        waited = waitpid(pid, &status, 0);
    } while (waited == -1 && errno == EINTR);

    if (waited == -1) {
        perror("Waitpid failed");
        return false;
    }

    if (bytesRead == -1) {
        return false;
    }

    if (WIFEXITED(status) && WEXITSTATUS(status) == 0) {

        cout << "\n===== DATA RECEIVED BY PARENT =====" << endl;
        cout << workerResult << endl;

        cout << "Child process completed and reaped!" << endl;

        return true;
    }

    cout << "Child process failed!" << endl;
    return false;
}
