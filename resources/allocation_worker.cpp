// allocation_worker: the child program the Resource Manager starts with
// fork() + exec() for every allocation request (spec M1).
//
// stdin  (pipe from the manager): the Banker state and the request, see
//        allocation_protocol.h
// stdout (pipe to the manager):   one verdict line
// exit code: 0 = verdict written, 2 = bad input
//
// It runs Algorithm A (Banker's safety check on the state after the grant)
// and Algorithm B (resource-allocation-graph detection on the current waits).
#include "allocation_protocol.h"
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <iterator>
#include <thread>

using namespace relief;

static std::string joinUnits(const Units &u) {
    std::string out;
    for (int x : u) out += (out.empty() ? "" : ",") + std::to_string(x);
    return out;
}

int main() {
    std::string input((std::istreambuf_iterator<char>(std::cin)), std::istreambuf_iterator<char>());

    // Test hook: lets tests kill the worker while it is running.
    if (const char *delay = std::getenv("RESOURCE_WORKER_DELAY_MS"))
        std::this_thread::sleep_for(std::chrono::milliseconds(std::atoi(delay)));

    auto start = std::chrono::steady_clock::now();
    AllocationJob job;
    std::string error;
    if (!decodeJob(input, job, error)) {
        std::cout << "ERROR|reason=" << error << "\n";
        return 2;
    }
    try {
        Verdict verdict = simulate(job.state, job.client, job.request);  // Algorithm A
        Graph graph = analyze(job.state);                                // Algorithm B
        long long us = std::chrono::duration_cast<std::chrono::microseconds>(
                           std::chrono::steady_clock::now() - start).count();
        if (verdict.safe)
            std::cout << "SAFE|sequence=" << joinUnits(verdict.sequence);
        else
            std::cout << "UNSAFE|reason=" << verdict.reason;
        std::cout << "|deadlocked=" << joinUnits(graph.deadlocked) << "|us=" << us << "\n";
    } catch (const std::exception &e) {
        std::cout << "ERROR|reason=" << e.what() << "\n";
        return 2;
    }
    return 0;
}
