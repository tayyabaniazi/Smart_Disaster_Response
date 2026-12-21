// End-to-end test of the two Module 3 FIFOs with the real Fleet and Incident code:
//   Fleet assigns a team -> dispatch FIFO -> Resource runtime allocates
//   (fork/exec worker) -> resource FIFO -> Incident receiver sees ALLOCATED;
//   Fleet releases the team -> COMPLETED -> supplies returned -> RELEASED.
#include "fleet/dispatch_manager.h"
#include "fleet/fleet.h"
#include "incident/resource_status_receiver.h"
#include "resources/resource_runtime.h"
#include "resources/worker_runner.h"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <iostream>
#include <thread>
#include <unistd.h>

using namespace relief;

namespace {
const char *kDispatch = "/tmp/test_links_dispatch_fifo";
const char *kStatus = "/tmp/test_links_status_fifo";
const char *kVehicles = "tests/tmp_links_vehicles.txt";

template <class F> bool eventually(F condition, int ms = 5000) {
    for (int waited = 0; waited < ms; waited += 20) {
        if (condition()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return condition();
}

int water(const ResourceRuntime &rt) {
    for (auto &s : rt.stock())
        if (s.name == "water") return s.available;
    return -1;
}
} // namespace

int main() {
    setAllocationWorkerPath("./allocation_worker");
    ::unlink(kDispatch);
    ::unlink(kStatus);
    std::remove(kVehicles);
    setVehiclesDataFile(kVehicles);
    clearVehiclesInMemory();
    Vehicle unit;
    unit.type = "Disaster Response Unit";
    unit.location = "Islamabad";
    unit.estimatedResponseMin = 6.0;
    int unitId = 0;
    assert(addVehicleRecord(unit, &unitId));

    RuntimeConfig cfg;
    cfg.dispatchFifo = kDispatch;
    cfg.statusFifo = kStatus;
    ResourceRuntime rt(cfg);
    rt.addStock({"water", 200, 20, true});
    rt.addStock({"food", 200, 20, true});
    rt.addStock({"medical", 100, 10, true});
    rt.addShelter({"S1", 200, 0});
    std::string err;
    assert(rt.start(err));
    assert(startResourceStatusReceiver(kStatus, &err));

    FleetDispatchManager fleet;
    fleet.setResourceForwarding(true, kDispatch);
    IncomingDispatchRequest rec;
    assert(fleet.dispatchIncidentRequest(77, "Flood", "Islamabad", "High", "", rec));
    assert(rec.assignedVehicleId == unitId);
    auto sent = fleet.getResourceForwardHistory();
    assert(sent.size() == 1 && sent[0].delivered && !sent[0].completed);
    assert(sent[0].payload.find("NEEDS:water=60") != std::string::npos);  // flood, High = 1.5 x 40

    assert(eventually([] { return getLatestResourceStatus(77) == "ALLOCATED"; }));
    assert(water(rt) == 140);
    std::cout << "PASS Fleet assignment -> dispatch FIFO -> allocation -> resource FIFO -> Incident" << std::endl;

    assert(fleet.releaseVehicleAndRetry(unitId));
    assert(fleet.getResourceForwardHistory().back().completed);
    assert(eventually([] { return getLatestResourceStatus(77) == "RELEASED"; }));
    assert(water(rt) == 200);
    std::cout << "PASS team released -> COMPLETED -> supplies returned -> Incident sees RELEASED" << std::endl;

    rt.stop();  // Resource Manager goes away: Fleet must keep dispatching
    assert(fleet.dispatchIncidentRequest(78, "Fire", "Islamabad", "Medium", "Disaster Response Unit", rec));
    auto last = fleet.getResourceForwardHistory().back();
    assert(!last.delivered && last.error.find("does not exist") != std::string::npos);
    assert(::access(kDispatch, F_OK) == -1);  // Fleet never creates the FIFO itself
    std::cout << "PASS Resource Manager offline: dispatch still works, message only logged" << std::endl;

    stopResourceStatusReceiver();
    std::remove(kVehicles);
    std::cout << "All module link tests passed." << std::endl;
    return 0;
}
