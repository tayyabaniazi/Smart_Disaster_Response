#ifndef FIFO_PROTOCOL_H
#define FIFO_PROTOCOL_H

#include <algorithm>
#include <cctype>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#define DISASTER_FIFO_PATH "/tmp/disaster_incident_fifo"

struct FifoIncidentMessage {
    int incidentId = 0;
    std::string type;
    std::string location;
    std::string severity;
    std::string requirement;
};

inline std::string inferVehicleRequirement(const std::string& incidentType) {
    std::string lower = incidentType;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    if (lower.find("fire") != std::string::npos || lower.find("burn") != std::string::npos ||
        lower.find("explosion") != std::string::npos) {
        return "Fire Truck";
    }
    if (lower.find("medical") != std::string::npos || lower.find("ambulance") != std::string::npos ||
        lower.find("injury") != std::string::npos || lower.find("heart") != std::string::npos) {
        return "Ambulance";
    }
    if (lower.find("accident") != std::string::npos || lower.find("crash") != std::string::npos) {
        return "Ambulance";
    }
    if (lower.find("crime") != std::string::npos || lower.find("security") != std::string::npos ||
        lower.find("riot") != std::string::npos) {
        return "Police Vehicle";
    }
    if (lower.find("earthquake") != std::string::npos || lower.find("flood") != std::string::npos ||
        lower.find("landslide") != std::string::npos || lower.find("collapse") != std::string::npos) {
        return "Disaster Response Unit";
    }
    return "Rescue Vehicle";
}

inline std::string sanitizeFifoField(const std::string& val) {
    std::string clean = val;
    for (char& c : clean) {
        if (c == '|' || c == '\n' || c == '\r') {
            c = ' ';
        }
    }
    return clean;
}

inline std::string serializeFifoMessage(const FifoIncidentMessage& msg) {
    std::string req = msg.requirement.empty() ? inferVehicleRequirement(msg.type) : msg.requirement;
    std::ostringstream oss;
    oss << "ID:" << msg.incidentId
        << "|TYPE:" << sanitizeFifoField(msg.type)
        << "|LOCATION:" << sanitizeFifoField(msg.location)
        << "|SEVERITY:" << sanitizeFifoField(msg.severity)
        << "|REQUIREMENT:" << sanitizeFifoField(req) << "\n";
    return oss.str();
}

inline std::string trimFifoStr(const std::string& s) {
    size_t start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return "";
    size_t end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
}

inline bool parseFifoMessage(const std::string& raw, FifoIncidentMessage& outMsg, std::string& errorOut) {
    std::string line = trimFifoStr(raw);
    if (line.empty()) {
        errorOut = "Empty FIFO message";
        return false;
    }

    outMsg = FifoIncidentMessage{};
    std::stringstream ss(line);
    std::string token;

    while (std::getline(ss, token, '|')) {
        token = trimFifoStr(token);
        size_t colon = token.find(':');
        if (colon == std::string::npos) continue;
        std::string key = trimFifoStr(token.substr(0, colon));
        std::string val = trimFifoStr(token.substr(colon + 1));

        std::string upperKey = key;
        std::transform(upperKey.begin(), upperKey.end(), upperKey.begin(),
                       [](unsigned char c) { return static_cast<char>(std::toupper(c)); });

        if (upperKey == "ID" || upperKey == "INCIDENT ID") {
            try {
                outMsg.incidentId = std::stoi(val);
            } catch (...) {
                errorOut = "Invalid Incident ID in FIFO message";
                return false;
            }
        } else if (upperKey == "TYPE" || upperKey == "INCIDENT TYPE") {
            outMsg.type = val;
        } else if (upperKey == "LOCATION") {
            outMsg.location = val;
        } else if (upperKey == "SEVERITY" || upperKey == "PRIORITY") {
            outMsg.severity = val;
        } else if (upperKey == "REQUIREMENT" || upperKey == "RESPONSE REQUIREMENT") {
            outMsg.requirement = val;
        }
    }

    if (outMsg.incidentId <= 0 || outMsg.location.empty() || outMsg.severity.empty()) {
        errorOut = "Malformed FIFO message: missing ID, location, or severity";
        return false;
    }
    if (outMsg.type.empty()) {
        outMsg.type = "General Emergency";
    }
    if (outMsg.requirement.empty()) {
        outMsg.requirement = inferVehicleRequirement(outMsg.type);
    }
    return true;
}

// ---------------------------------------------------------------------------
// Module 3 channels (Resource & Shelter Manager)
//
//   Fleet Dispatcher  --/tmp/disaster_dispatch_fifo-->  Resource Manager
//     INCIDENT:42|TEAM:7|SEVERITY:Critical|LOCATION:G-9|NEEDS:water=40,food=20|MAX:water=80,food=40
//     INCIDENT:42|TEAM:7|STATUS:COMPLETED       (team released: return the supplies)
//
//   Resource Manager  --/tmp/disaster_resource_fifo-->  Incident Manager
//     INCIDENT:42|STATUS:ALLOCATED|SHELTER:S1|DETAIL:water 40, food 20
//
// One message is one line. Lines are far shorter than PIPE_BUF (4096 bytes),
// so the kernel writes each line atomically even with several writers.
// ---------------------------------------------------------------------------
#define RESOURCE_DISPATCH_FIFO_PATH "/tmp/disaster_dispatch_fifo"
#define RESOURCE_STATUS_FIFO_PATH "/tmp/disaster_resource_fifo"

// Resource name and units, e.g. {"water", 40}. "shelter" means shelter places.
using ResourceNeeds = std::vector<std::pair<std::string, int>>;

struct DispatchNeedsMessage {
    int incidentId = 0;
    int teamId = 0;
    std::string severity;
    std::string location;
    ResourceNeeds needs;    // units wanted now
    ResourceNeeds maximum;  // worst-case total claim (Banker's "maximum")
    bool completed = false; // the team finished: release what the incident holds
};

// Status values: ALLOCATED, UNAVAILABLE, DEFERRED, FAILED, RELEASED,
// EMERGENCY, SHORTAGE, SHELTER_LIMIT, LOW_STOCK.
struct ResourceStatusMessage {
    int incidentId = 0;  // 0 = system-wide report
    std::string status;
    std::string shelter;
    std::string detail;
};

inline std::string formatResourceNeeds(const ResourceNeeds& needs) {
    std::string out;
    for (const auto& item : needs) {
        if (!out.empty()) out += ",";
        out += sanitizeFifoField(item.first) + "=" + std::to_string(item.second);
    }
    return out;
}

// "water=40,food=20" -> {{"water",40},{"food",20}}. Names are lower-cased.
inline bool parseResourceNeeds(const std::string& text, ResourceNeeds& out, std::string& errorOut) {
    out.clear();
    std::stringstream ss(text);
    std::string part;
    while (std::getline(ss, part, ',')) {
        part = trimFifoStr(part);
        if (part.empty()) continue;
        size_t eq = part.find('=');
        if (eq == std::string::npos) {
            errorOut = "Resource entry without '=': " + part;
            return false;
        }
        std::string name = trimFifoStr(part.substr(0, eq));
        std::transform(name.begin(), name.end(), name.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        int units = 0;
        try {
            size_t used = 0;
            units = std::stoi(part.substr(eq + 1), &used);
            if (trimFifoStr(part.substr(eq + 1 + used)).size() != 0) throw 0;
        } catch (...) {
            errorOut = "Invalid unit count in: " + part;
            return false;
        }
        if (name.empty() || units < 0) {
            errorOut = "Invalid resource entry: " + part;
            return false;
        }
        bool merged = false;
        for (auto& existing : out) {
            if (existing.first == name) {
                existing.second += units;
                merged = true;
            }
        }
        if (!merged) out.push_back({name, units});
    }
    return true;
}

inline int unitsOf(const ResourceNeeds& needs, const std::string& name) {
    for (const auto& item : needs)
        if (item.first == name) return item.second;
    return 0;
}

// Rough first estimate a dispatcher can attach to an assignment. The worst
// case claim is twice this, because an incident can grow after arrival.
inline ResourceNeeds estimateResourceNeeds(const std::string& incidentType, const std::string& severity) {
    std::string t = incidentType, s = severity;
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    ResourceNeeds base;
    if (t.find("flood") != std::string::npos) {
        base = {{"water", 40}, {"food", 30}, {"medical", 10}, {"shelter", 25}};
    } else if (t.find("earthquake") != std::string::npos || t.find("collapse") != std::string::npos) {
        base = {{"water", 30}, {"food", 30}, {"medical", 20}, {"shelter", 40}};
    } else if (t.find("fire") != std::string::npos || t.find("explosion") != std::string::npos) {
        base = {{"water", 20}, {"medical", 15}, {"shelter", 10}};
    } else if (t.find("medical") != std::string::npos || t.find("accident") != std::string::npos) {
        base = {{"medical", 10}};
    } else {
        base = {{"water", 10}, {"food", 10}, {"medical", 5}};
    }

    double factor = 1.0;
    if (s == "critical" || s == "1") factor = 2.0;
    else if (s == "high" || s == "2") factor = 1.5;
    else if (s == "low" || s == "4") factor = 0.5;

    for (auto& item : base) item.second = std::max(1, static_cast<int>(item.second * factor));
    return base;
}

inline ResourceNeeds worstCaseClaim(const ResourceNeeds& needs) {
    ResourceNeeds out = needs;
    for (auto& item : out) item.second *= 2;
    return out;
}

inline std::string serializeDispatchNeeds(const DispatchNeedsMessage& msg) {
    std::ostringstream oss;
    if (msg.completed) {
        oss << "INCIDENT:" << msg.incidentId << "|TEAM:" << msg.teamId << "|STATUS:COMPLETED\n";
        return oss.str();
    }
    oss << "INCIDENT:" << msg.incidentId
        << "|TEAM:" << msg.teamId
        << "|SEVERITY:" << sanitizeFifoField(msg.severity)
        << "|LOCATION:" << sanitizeFifoField(msg.location)
        << "|NEEDS:" << formatResourceNeeds(msg.needs);
    if (!msg.maximum.empty()) oss << "|MAX:" << formatResourceNeeds(msg.maximum);
    oss << "\n";
    return oss.str();
}

// Splits "KEY:value|KEY:value" into upper-case keys and trimmed values.
template <class F>
inline void forEachFifoField(const std::string& line, F onField) {
    std::stringstream ss(trimFifoStr(line));
    std::string token;
    while (std::getline(ss, token, '|')) {
        size_t colon = token.find(':');
        if (colon == std::string::npos) continue;
        std::string key = trimFifoStr(token.substr(0, colon));
        std::transform(key.begin(), key.end(), key.begin(),
                       [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        onField(key, trimFifoStr(token.substr(colon + 1)));
    }
}

inline bool parseDispatchNeeds(const std::string& raw, DispatchNeedsMessage& out, std::string& errorOut) {
    out = DispatchNeedsMessage{};
    bool ok = true;
    forEachFifoField(raw, [&](const std::string& key, const std::string& val) {
        if (!ok) return;
        try {
            if (key == "INCIDENT" || key == "ID") out.incidentId = std::stoi(val);
            else if (key == "TEAM") out.teamId = std::stoi(val);
            else if (key == "SEVERITY") out.severity = val;
            else if (key == "LOCATION") out.location = val;
            else if (key == "NEEDS") ok = parseResourceNeeds(val, out.needs, errorOut);
            else if (key == "MAX") ok = parseResourceNeeds(val, out.maximum, errorOut);
            else if (key == "STATUS") out.completed = val == "COMPLETED" || val == "completed";
        } catch (...) {
            errorOut = "Invalid number in field " + key + ": " + val;
            ok = false;
        }
    });
    if (!ok) return false;
    if (out.completed && out.incidentId > 0) return true;
    if (out.incidentId <= 0 || out.needs.empty()) {
        errorOut = "Dispatch message needs INCIDENT and NEEDS";
        return false;
    }
    if (out.severity.empty()) out.severity = "Medium";
    // The maximum claim can never be below what is asked for now.
    for (const auto& need : out.needs) {
        bool found = false;
        for (auto& max : out.maximum) {
            if (max.first == need.first) {
                max.second = std::max(max.second, need.second);
                found = true;
            }
        }
        if (!found) out.maximum.push_back(need);
    }
    return true;
}

inline std::string serializeResourceStatus(const ResourceStatusMessage& msg) {
    std::ostringstream oss;
    oss << "INCIDENT:" << msg.incidentId
        << "|STATUS:" << sanitizeFifoField(msg.status);
    if (!msg.shelter.empty()) oss << "|SHELTER:" << sanitizeFifoField(msg.shelter);
    oss << "|DETAIL:" << sanitizeFifoField(msg.detail) << "\n";
    return oss.str();
}

inline bool parseResourceStatus(const std::string& raw, ResourceStatusMessage& out, std::string& errorOut) {
    out = ResourceStatusMessage{};
    bool ok = true;
    forEachFifoField(raw, [&](const std::string& key, const std::string& val) {
        if (key == "INCIDENT") {
            try {
                out.incidentId = std::stoi(val);
            } catch (...) {
                ok = false;
            }
        } else if (key == "STATUS") out.status = val;
        else if (key == "SHELTER") out.shelter = val;
        else if (key == "DETAIL") out.detail = val;
    });
    if (!ok || out.status.empty() || out.incidentId < 0) {
        errorOut = "Malformed resource status message";
        return false;
    }
    return true;
}

#endif
