#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <unistd.h>

namespace {
bool writeAll(int fd, const char* data, size_t len) {
    size_t written = 0;
    while (written < len) {
        ssize_t n = ::write(fd, data + written, len - written);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        written += static_cast<size_t>(n);
    }
    return true;
}
}  // namespace

int main(int argc, char* argv[]) {
    if (argc < 7) {
        std::cerr << "Usage: dispatch_worker <incident_id> <vehicle_id> <vehicle_type> <location> <severity> <pipe_write_fd>\n";
        return 1;
    }

    int incidentId = std::atoi(argv[1]);
    int vehicleId = std::atoi(argv[2]);
    std::string vehicleType = argv[3];
    std::string location = argv[4];
    std::string severity = argv[5];
    int pipeWriteFd = std::atoi(argv[6]);

    if (incidentId <= 0 || vehicleId <= 0 || pipeWriteFd < 0) {
        std::cerr << "Invalid dispatch worker arguments.\n";
        return 2;
    }

    pid_t myPid = ::getpid();
    pid_t parentPid = ::getppid();

    std::string etaNote = "Standard dispatch route";
    if (severity == "Critical") etaNote = "Priority lights-and-siren dispatch";
    else if (severity == "High") etaNote = "Rapid response dispatch";

    std::string payload =
        "DISPATCH_OK|INC=" + std::to_string(incidentId) +
        "|VEH=" + std::to_string(vehicleId) +
        "|TYPE=" + vehicleType +
        "|LOC=" + location +
        "|SEV=" + severity +
        "|PID=" + std::to_string(myPid) +
        "|PPID=" + std::to_string(parentPid) +
        "|NOTE=" + etaNote;

    bool ok = writeAll(pipeWriteFd, payload.c_str(), payload.size());
    ::close(pipeWriteFd);

    if (!ok) {
        std::cerr << "Pipe write failed: " << std::strerror(errno) << "\n";
        return 3;
    }
    return 0;
}
