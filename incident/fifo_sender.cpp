#include "../common/communication/fifo_protocol.h"
#include "fifo_manager.h"

#include <cstdlib>
#include <iostream>
#include <string>

using namespace std;

int main(int argc, char* argv[]) {
    if (argc < 4) {
        cerr << "Usage: fifo_sender <incident_id> <location> <severity> [type]\n";
        return 1;
    }

    Incident inc;
    inc.id = std::atoi(argv[1]);
    inc.location = argv[2];
    std::string sev = argv[3];
    inc.type = argc >= 5 ? argv[4] : "General Emergency";

    if (sev == "Critical" || sev == "1") inc.priority = CRITICAL;
    else if (sev == "High" || sev == "2") inc.priority = HIGH;
    else if (sev == "Medium" || sev == "3") inc.priority = MEDIUM;
    else inc.priority = LOW;

    auto res = sendIncidentToFleetDetailed(inc, DISASTER_FIFO_PATH);
    if (!res.success) {
        cerr << "FIFO send error: " << res.errorMessage << "\n";
        return 1;
    }

    cout << "Sent via " << res.fifoPath << ": " << res.payload;
    return 0;
}
