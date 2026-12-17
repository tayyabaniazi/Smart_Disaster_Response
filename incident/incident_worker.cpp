
#include <iostream>
#include <string>
#include <cstdlib>
#include <unistd.h>

using namespace std;

int main(int argc, char *argv[]) {

    if (argc < 6) {
        cerr << "Invalid incident information!" << endl;
        return 1;
    }

    int incidentID = atoi(argv[1]);

    string incidentType = argv[2];
    string location = argv[3];
    string priority = argv[4];

    int pipeWrite = atoi(argv[5]);

    cout << "\n===== INCIDENT WORKER PROCESS =====" << endl;
    cout << "Process started successfully!" << endl;
    cout << "Incident ID: " << incidentID << endl;
    cout << "Incident Type: " << incidentType << endl;
    cout << "Location: " << location << endl;
    cout << "Priority: " << priority << endl;

    string result =
        "Worker completed incident #" +
        to_string(incidentID) +
        " | Type: " + incidentType +
        " | Priority: " + priority;

    ssize_t bytes = write(
        pipeWrite,
        result.c_str(),
        result.length()
    );

    close(pipeWrite);

    if (bytes == -1) {
        perror("Pipe write failed");
        return 1;
    }

    cout << "Result sent to parent through pipe!" << endl;
    cout << "Incident worker completed!" << endl;

    return 0;
}
