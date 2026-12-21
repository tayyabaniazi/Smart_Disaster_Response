#include "experiment.h"
#include "banker.h"
#include "resource_runtime.h"
#include <chrono>
#include <fstream>
#include <random>
#include <sstream>
#include <unistd.h>

namespace relief {
namespace {
using Clock = std::chrono::steady_clock;

double msSince(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

const char *kNames[] = {"water", "food", "medical", "blankets"};
constexpr int kResources = 4;

// N incidents. Each holds up to half of a random maximum and asks for one
// more unit of each resource it still needs. Available stock is sized so
// most requests are safe, which is the expensive case for Banker's.
State workload(int n, Units &asks) {
    std::mt19937 rng(42 + n);
    std::uniform_int_distribution<int> maxDist(2, 10);
    State s;
    s.available.assign(kResources, 0);
    s.maximum.assign(n, Units(kResources));
    s.allocation.assign(n, Units(kResources));
    s.pending.assign(n, Units(kResources));
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < kResources; ++j) {
            s.maximum[i][j] = maxDist(rng);
            s.allocation[i][j] = std::uniform_int_distribution<int>(0, s.maximum[i][j] / 2)(rng);
            s.pending[i][j] = s.allocation[i][j] < s.maximum[i][j] ? 1 : 0;
        }
    for (int j = 0; j < kResources; ++j) s.available[j] = 10 + n / 2;
    asks.assign(n, 0);
    return s;
}

double timeBanker(const State &s) {
    auto start = Clock::now();
    for (size_t i = 0; i < s.maximum.size(); ++i) {
        Verdict v = simulate(s, int(i), s.pending[i]);
        (void)v;
    }
    return msSince(start);
}

double timeGraph(const State &s) {
    auto start = Clock::now();
    Graph g = analyze(s);
    (void)g;
    return msSince(start);
}

double timeRuntime(const State &s) {
    RuntimeConfig cfg;
    cfg.handleSignals = false;
    cfg.listenForDispatches = false;
    cfg.dispatchFifo = "/tmp/resource_experiment_dispatch_" + std::to_string(getpid());
    cfg.statusFifo = "/tmp/resource_experiment_status_" + std::to_string(getpid());
    cfg.inventoryScanMs = 60000;
    ResourceRuntime rt(cfg);
    for (int j = 0; j < kResources; ++j) rt.addStock({kNames[j], 1000000, 0, false});
    std::string error;
    if (!rt.start(error)) return -1;
    auto start = Clock::now();
    for (size_t i = 0; i < s.maximum.size(); ++i) {
        AllocationRequest r;
        r.incidentId = int(i) + 1;
        for (int j = 0; j < kResources; ++j) {
            if (s.pending[i][j]) r.needs.push_back({kNames[j], s.pending[i][j]});
            r.maximum.push_back({kNames[j], s.maximum[i][j]});
        }
        if (r.needs.empty()) r.needs.push_back({kNames[0], 1});
        rt.submit(r);
    }
    rt.waitIdle(600000);
    double ms = msSince(start);
    rt.stop();
    return ms;
}
} // namespace

std::vector<ExperimentRow> runAllocationExperiment(const std::vector<int> &counts, int repeats, bool withWorkers) {
    std::vector<ExperimentRow> rows;
    repeats = std::max(1, repeats);
    for (int n : counts) {
        Units asks;
        State s = workload(n, asks);
        ExperimentRow row;
        row.requests = n;
        for (int r = 0; r < repeats; ++r) {
            row.bankerMs += timeBanker(s) / repeats;
            row.graphMs += timeGraph(s) / repeats;
            if (withWorkers) row.runtimeMs += timeRuntime(s) / repeats;
        }
        rows.push_back(row);
    }
    return rows;
}

bool writeExperimentCsv(const std::string &path, const std::vector<ExperimentRow> &rows, std::string &error) {
    std::ofstream out(path);
    if (!out) return error = "cannot write " + path, false;
    out << "requests,banker_ms,graph_ms,runtime_ms\n";
    for (auto &r : rows) out << r.requests << ',' << r.bankerMs << ',' << r.graphMs << ',' << r.runtimeMs << '\n';
    return true;
}

bool readExperimentCsv(const std::string &path, std::vector<ExperimentRow> &rows, std::string &error) {
    std::ifstream in(path);
    if (!in) return error = "no results yet (" + path + ")", false;
    rows.clear();
    std::string line;
    std::getline(in, line);  // header
    while (std::getline(in, line)) {
        std::istringstream ss(line);
        ExperimentRow r;
        char c1, c2, c3;
        if (ss >> r.requests >> c1 >> r.bankerMs >> c2 >> r.graphMs >> c3 >> r.runtimeMs) rows.push_back(r);
    }
    if (rows.empty()) return error = "no rows in " + path, false;
    return true;
}

} // namespace relief
