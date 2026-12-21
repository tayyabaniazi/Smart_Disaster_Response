#pragma once
// Spec M6 experiment for Module 3.
//   X: number of resource requests
//   Y: allocation processing time (ms)
//
// For each request count N it builds the same random workload (fixed seed):
// N incidents, 4 resource types, each incident holding part of its maximum
// and asking for more. Then it times
//   A  Banker's algorithm: a safety check (simulate) for every one of the N
//      requests, as the runtime does before each grant          O(N^2 m) each
//   B  Resource-allocation-graph detection: one analyze() over all N waiting
//      requests (cycle search + reduction)
//   W  (optional) the full runtime path: the N requests through
//      ResourceRuntime, each in a forked allocation_worker, 3 at a time
#include <string>
#include <vector>

namespace relief {

struct ExperimentRow {
    int requests = 0;
    double bankerMs = 0;   // Algorithm A, all N requests
    double graphMs = 0;    // Algorithm B, one detection pass over N requests
    double runtimeMs = 0;  // end to end with worker processes (0 if skipped)
};

std::vector<ExperimentRow> runAllocationExperiment(const std::vector<int> &counts, int repeats,
                                                   bool withWorkers);
bool writeExperimentCsv(const std::string &path, const std::vector<ExperimentRow> &rows, std::string &error);
bool readExperimentCsv(const std::string &path, std::vector<ExperimentRow> &rows, std::string &error);

} // namespace relief
