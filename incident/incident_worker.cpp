#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <unistd.h>

using namespace std;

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
    if (argc < 6) {
        cerr << "Usage: incident_worker <id> <type> <location> <priority> <pipe_write_fd>\n";
        return 1;
    }

    int incidentID = std::atoi(argv[1]);
    string incidentType = argv[2];
    string location = argv[3];
    string priority = argv[4];
    int pipeWrite = std::atoi(argv[5]);

    if (incidentID <= 0 || pipeWrite < 0) {
        cerr << "Invalid incident worker arguments.\n";
        return 2;
    }

    pid_t myPid = ::getpid();
    pid_t parentPid = ::getppid();

    string triageTier = "Standard Response";
    if (priority == "Critical") triageTier = "Immediate Tier-1 Life-Safety Dispatch";
    else if (priority == "High") triageTier = "Urgent Tier-2 Rapid Response";
    else if (priority == "Medium") triageTier = "Scheduled Tier-3 Response";

    string result =
        "WORKER_OK|ID=" + to_string(incidentID) +
        "|PID=" + to_string(myPid) +
        "|PPID=" + to_string(parentPid) +
        "|TYPE=" + incidentType +
        "|LOC=" + location +
        "|PRIORITY=" + priority +
        "|STATUS=PROCESSED" +
        "|TIER=" + triageTier;

    bool ok = writeAll(pipeWrite, result.c_str(), result.size());
    ::close(pipeWrite);

    if (!ok) {
        cerr << "Pipe write failed: " << std::strerror(errno) << "\n";
        return 3;
    }

    return 0;
}
