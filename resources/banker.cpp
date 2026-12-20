#include "banker.h"
#include <algorithm>
#include <functional>
#include <stdexcept>
namespace relief {
Matrix State::need() const {
    if (maximum.size() != allocation.size())
        throw std::invalid_argument("Mismatched client counts");
    for (int x : available)
        if (x < 0)
            throw std::invalid_argument("Negative availability");
    Matrix n = maximum;
    for (size_t i = 0; i < n.size(); ++i) {
        if (n[i].size() != available.size() || allocation[i].size() != available.size())
            throw std::invalid_argument("Invalid resource dimensions");
        for (size_t j = 0; j < available.size(); ++j) {
            if (allocation[i][j] < 0 || allocation[i][j] > n[i][j])
                throw std::invalid_argument("Invalid allocation or claim");
            n[i][j] -= allocation[i][j];
        }
    }
    return n;
}
namespace {
// Safety uses all remaining claims. Detection uses only actual waits.
Units reduce(const State &s, const Matrix &demand, bool holdersOnly, Units &sequence) {
    std::vector<long long> work(s.available.begin(), s.available.end());
    std::vector<bool> finish(demand.size(), false);
    if (holdersOnly)
        for (size_t i = 0; i < finish.size(); ++i)
            finish[i] = std::all_of(s.allocation[i].begin(), s.allocation[i].end(),
                                    [](int x) { return x == 0; });
    bool progress;
    do {
        progress = false;
        for (size_t i = 0; i < finish.size(); ++i) {
            if (finish[i])
                continue;
            size_t j = 0;
            while (j < work.size() && demand[i][j] <= work[j])
                ++j;
            if (j != work.size())
                continue;
            for (j = 0; j < work.size(); ++j)
                work[j] += s.allocation[i][j];
            finish[i] = true;
            progress = true;
            sequence.push_back(i);
        }
    } while (progress);
    Units left;
    for (size_t i = 0; i < finish.size(); ++i)
        if (!finish[i])
            left.push_back(i);
    return left;
}
} // namespace
Verdict safety(const State &s) {
    Units seq;
    if (reduce(s, s.need(), false, seq).empty())
        return {true, seq, "Safe"};
    return {false, {}, "Unsafe: no completion sequence for all claims"};
}
Verdict simulate(State s, int i, const Units &ask) {
    auto need = s.need();
    if (i < 0 || size_t(i) >= need.size() || ask.size() != s.available.size())
        throw std::invalid_argument("Invalid request dimensions");
    for (size_t j = 0; j < ask.size(); ++j) {
        if (ask[j] < 0 || ask[j] > need[i][j])
            return {false, {}, "Request outside remaining need"};
        if (ask[j] > s.available[j])
            return {false, {}, "Insufficient available stock"};
        s.available[j] -= ask[j];
        s.allocation[i][j] += ask[j];
    }
    return safety(s);
}
Graph analyze(const State &s) {
    const auto need = s.need();
    if (s.pending.size() != need.size())
        throw std::invalid_argument("Missing request rows");
    Graph g;
    const int n = need.size(), m = s.available.size();
    std::vector<Units> adj(n + m);
    std::vector<long long> total(s.available.begin(), s.available.end());
    for (int i = 0; i < n; ++i) {
        if (int(s.pending[i].size()) != m)
            throw std::invalid_argument("Invalid pending dimensions");
        for (int j = 0; j < m; ++j) {
            int a = s.allocation[i][j], p = s.pending[i][j];
            if (p < 0 || p > need[i][j])
                throw std::invalid_argument("Invalid outstanding request");
            if (a) {
                adj[n + j].push_back(i);
                g.edges.push_back({i, j, a, false});
                total[j] += a;
            }
            if (p) {
                adj[i].push_back(n + j);
                g.edges.push_back({i, j, p, true});
            }
        }
    }
    for (auto t : total)
        if (t != 1)
            g.singleInstance = false;
    Units path, color(n + m);
    std::function<bool(int)> dfs = [&](int v) {
        if (color[v] == 2)
            return false;
        if (color[v] == 1) {
            g.cycle.assign(std::find(path.begin(), path.end(), v), path.end());
            g.cycle.push_back(v);
            return true;
        }
        color[v] = 1;
        path.push_back(v);
        for (int u : adj[v])
            if (dfs(u))
                return true;
        path.pop_back();
        color[v] = 2;
        return false;
    };
    for (int i = 0; i < n; ++i)
        if (dfs(i))
            break;
    // Impossible demands (e.g. expired inventory) are shortages. Do not
    // attribute waits for missing units to circular hold-and-wait.
    State possible = s;
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < m; ++j)
            if (s.pending[i][j] > total[j] - s.allocation[i][j]) {
                g.shortages.push_back(i);
                possible.pending[i] = Units(m);
                break;
            }
    Units seq;
    g.deadlocked = reduce(possible, possible.pending, true, seq);
    return g;
}
} // namespace relief
