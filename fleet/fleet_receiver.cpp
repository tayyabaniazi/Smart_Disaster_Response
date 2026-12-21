#include "dispatch_manager.h"
#include "fleet.h"

#include <csignal>
#include <iostream>
#include <string>
#include <unistd.h>

namespace {
volatile sig_atomic_t gStopRequested = 0;
volatile sig_atomic_t gDispatchSignalCount = 0;

void handleSignal(int sig) {
    if (sig == SIGINT) {
        gStopRequested = 1;
    } else if (sig == SIGUSR1) {
        gDispatchSignalCount = gDispatchSignalCount + 1;
    }
}
}  // namespace

int main(int argc, char* argv[]) {
    struct sigaction sa {};
    sa.sa_handler = handleSignal;
    sigemptyset(&sa.sa_mask);
    ::sigaction(SIGINT, &sa, nullptr);
    ::sigaction(SIGUSR1, &sa, nullptr);

    loadVehicles();

    FleetDispatchManager manager;
    if (argc >= 2 && std::string(argv[1]) == "--sjf") {
        manager.setPolicy(DISPATCH_SJF);
    } else {
        manager.setPolicy(DISPATCH_ROUND_ROBIN);
    }

    manager.setDispatchCallback([](const IncomingDispatchRequest& rec) {
        std::cout << "\n===== FLEET DISPATCHER EVENT =====\n"
                  << "Incident #" << rec.incidentId << " [" << rec.incidentType << "]\n"
                  << "Location: " << rec.location << " | Severity: " << rec.severity << "\n"
                  << "Requirement: " << rec.requiredVehicleType << "\n"
                  << "Outcome: " << rec.status << " | " << rec.notes << "\n";
    });

    std::string err;
    if (!manager.startFifoReceiver(DISASTER_FIFO_PATH, &err)) {
        std::cerr << "Failed to start Fleet FIFO receiver: " << err << "\n";
        return 1;
    }

    std::cout << "Fleet Dispatcher listening on " << DISASTER_FIFO_PATH
              << " (Policy: " << (manager.getPolicy() == DISPATCH_SJF ? "SJF" : "Round Robin")
              << "). Press Ctrl+C to stop.\n";

    while (!gStopRequested) {
        ::usleep(200000);
    }

    std::cout << "\nShutting down Fleet Dispatcher cleanly...\n";
    manager.stopFifoReceiver();
    saveVehicles();
    return 0;
}
