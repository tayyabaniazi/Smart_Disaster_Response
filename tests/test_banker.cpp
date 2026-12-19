#include "resources/banker.h"
#include <cassert>
#include <iostream>
#include <stdexcept>
using namespace relief;
int main() {
    State empty{{0}, {}, {}, {}};
    assert(safety(empty).safe && analyze(empty).edges.empty());
    State s{{1, 1}, {{3, 2}, {2, 2}}, {{2, 1}, {0, 1}}, {{0, 0}, {1, 0}}};
    assert(s.need() == Matrix({{1, 1}, {2, 1}}));
    assert(safety(s).sequence == Units({0, 1}));
    assert(!simulate(s, 1, {1, 0}).safe && s.available[0] == 1);
    assert(!simulate(s, 1, {2, 0}).safe);
    assert(!simulate(s, 0, {0, 2}).safe);
    assert(simulate(s, 0, {1, 1}).safe);
    assert(analyze(s).deadlocked.empty());
    State ring{{0, 0}, {{1, 1}, {1, 1}}, {{1, 0}, {0, 1}}, {{0, 1}, {1, 0}}};
    auto g = analyze(ring);
    assert(!safety(ring).safe && g.singleInstance && g.cycle.size() == 5 &&
           g.deadlocked == Units({0, 1}));
    ring.available[0] = 1;
    g = analyze(ring);
    assert(!g.singleInstance && !g.cycle.empty() && g.deadlocked.empty());
    ring.maximum[1][0] = 2;
    ring.pending[1][0] = 2;
    assert(analyze(ring).deadlocked.size() == 2);
    ring.pending[1][0] = 0;
    assert(!safety(ring).safe && analyze(ring).deadlocked.empty());
    ring.maximum[0].pop_back();
    try {
        safety(ring);
        assert(false);
    } catch (const std::invalid_argument &) {
    }
    std::cout << "Banker and graph tests passed\n";
}
