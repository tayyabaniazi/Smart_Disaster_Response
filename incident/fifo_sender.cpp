
#include <iostream>
#include <string>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cerrno>

using namespace std;

int main(int argc, char* argv[]) {

    const char* fifoPath = "/tmp/incident_fifo";

    if (argc < 4) {
        cerr << "Invalid incident information!" << endl;
        return 1;
    }

    if (mkfifo(fifoPath, 0666) == -1 && errno != EEXIST) {
        perror("FIFO creation failed");
        return 1;
    }

    int fd = open(fifoPath, O_WRONLY);

    if (fd == -1) {
        perror("FIFO open failed");
        return 1;
    }

    string message =
        string("Incident ID: ") + argv[1] +
        " | Location: " + argv[2] +
        " | Severity: " + argv[3];

    ssize_t result = write(fd, message.c_str(), message.length());

    close(fd);

    if (result == -1) {
        perror("FIFO write failed");
        return 1;
    }

    cout << "Incident information sent successfully!" << endl;

    return 0;
}
