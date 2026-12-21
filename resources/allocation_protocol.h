#pragma once
// Text format between the Resource Manager and the allocation worker.
//
// Manager -> worker (written to the worker's stdin through a pipe):
//   RESOURCES 3
//   AVAILABLE 10 6 4
//   CLIENTS 2
//   CLIENT 0 MAX 8 4 2 ALLOC 2 1 0
//   CLIENT 1 MAX 4 4 4 ALLOC 0 0 0
//   REQUEST 1 4 2 1          (client index, then units per resource)
//   END
//
// Worker -> manager (one line on the worker's stdout, the other pipe):
//   SAFE|sequence=1,0|deadlocked=|us=42
//   UNSAFE|reason=Unsafe: no completion sequence for all claims|us=40
//   ERROR|reason=...
#include "banker.h"
#include <cstdlib>
#include <sstream>
#include <string>

namespace relief {

struct AllocationJob {
    State state;  // pending is filled by the worker
    int client = 0;
    Units request;
};

struct WorkerVerdict {
    bool parsed = false;
    bool safe = false;
    std::string sequence;
    std::string deadlocked;
    std::string reason;
    long long micros = 0;
};

inline std::string encodeJob(const AllocationJob &job) {
    std::ostringstream o;
    const auto &s = job.state;
    o << "RESOURCES " << s.available.size() << "\nAVAILABLE";
    for (int x : s.available) o << ' ' << x;
    o << "\nCLIENTS " << s.maximum.size() << "\n";
    for (size_t i = 0; i < s.maximum.size(); ++i) {
        o << "CLIENT " << i << " MAX";
        for (int x : s.maximum[i]) o << ' ' << x;
        o << " ALLOC";
        for (int x : s.allocation[i]) o << ' ' << x;
        o << "\n";
    }
    o << "REQUEST " << job.client;
    for (int x : job.request) o << ' ' << x;
    o << "\nEND\n";
    return o.str();
}

inline bool decodeJob(const std::string &text, AllocationJob &job, std::string &error) {
    std::istringstream in(text);
    std::string word;
    size_t m = 0, n = 0;
    auto readRow = [&](Units &row) {
        row.assign(m, 0);
        for (auto &x : row)
            if (!(in >> x)) return false;
        return true;
    };
    job = AllocationJob{};
    if (!(in >> word >> m) || word != "RESOURCES") return error = "missing RESOURCES", false;
    if (!(in >> word) || word != "AVAILABLE" || !readRow(job.state.available))
        return error = "bad AVAILABLE", false;
    if (!(in >> word >> n) || word != "CLIENTS") return error = "missing CLIENTS", false;
    job.state.maximum.resize(n);
    job.state.allocation.resize(n);
    for (size_t i = 0; i < n; ++i) {
        size_t index;
        std::string maxWord, allocWord;
        if (!(in >> word >> index >> maxWord) || word != "CLIENT" || index != i || maxWord != "MAX" ||
            !readRow(job.state.maximum[i]) || !(in >> allocWord) || allocWord != "ALLOC" ||
            !readRow(job.state.allocation[i]))
            return error = "bad CLIENT line " + std::to_string(i), false;
    }
    if (!(in >> word >> job.client) || word != "REQUEST" || !readRow(job.request))
        return error = "bad REQUEST", false;
    if (!(in >> word) || word != "END") return error = "missing END", false;
    job.state.pending.assign(n, Units(m, 0));
    if (job.client < 0 || size_t(job.client) >= n) return error = "request client out of range", false;
    job.state.pending[job.client] = job.request;
    return true;
}

inline bool parseVerdict(const std::string &line, WorkerVerdict &v) {
    v = WorkerVerdict{};
    std::istringstream in(line);
    std::string head, field;
    if (!std::getline(in, head, '|')) return false;
    if (head != "SAFE" && head != "UNSAFE" && head != "ERROR") return false;
    v.safe = head == "SAFE";
    while (std::getline(in, field, '|')) {
        size_t eq = field.find('=');
        if (eq == std::string::npos) continue;
        std::string key = field.substr(0, eq), val = field.substr(eq + 1);
        while (!val.empty() && (val.back() == '\n' || val.back() == '\r')) val.pop_back();
        if (key == "sequence") v.sequence = val;
        else if (key == "deadlocked") v.deadlocked = val;
        else if (key == "reason") v.reason = val;
        else if (key == "us") v.micros = std::atoll(val.c_str());
    }
    v.parsed = head != "ERROR";
    if (head == "ERROR" && v.reason.empty()) v.reason = "worker reported an error";
    return true;
}

} // namespace relief
