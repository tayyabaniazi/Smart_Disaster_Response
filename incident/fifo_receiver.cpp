
#include <iostream>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cerrno>

using namespace std;

int main() {

    const char* fifoPath = "/tmp/incident_fifo";

    if (mkfifo(fifoPath, 0666) == -1 && errno != EEXIST) {
        perror("FIFO creation failed");
        return 1;
    }

    cout << "Fleet Dispatcher waiting for incidents..." << endl;

    int fd = open(fifoPath, O_RDONLY);

    if (fd == -1) {
        perror("FIFO open failed");
        return 1;
    }

    char buffer[1024];

    ssize_t bytes = read(fd, buffer, sizeof(buffer) - 1);

    if (bytes > 0) {

        buffer[bytes] = '\0';

        cout << "\n===== FLEET DISPATCHER =====" << endl;
        cout << "New incident received!" << endl;
        cout << buffer << endl;
    }

    close(fd);

    return bytes > 0 ? 0 : 1;
}
