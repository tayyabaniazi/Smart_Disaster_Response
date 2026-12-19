#pragma once
#include <string>
#include <vector>
namespace relief {
using Units = std::vector<int>;
using Matrix = std::vector<Units>;
struct State {
    Units available;
    Matrix maximum, allocation, pending;
    Matrix need() const;
};
struct Verdict {
    bool safe;
    Units sequence;
    std::string reason;
};
Verdict safety(const State &);
Verdict simulate(State state, int client, const Units &request);

struct Edge {
    int client, resource, units;
    bool request;
};
struct Graph {
    std::vector<Edge> edges;
    // Node indices: clients followed by resources. First node repeated at end.
    Units cycle, deadlocked, shortages;
    bool singleInstance = true;
};
Graph analyze(const State &);
} // namespace relief
