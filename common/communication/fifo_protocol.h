#ifndef FIFO_PROTOCOL_H
#define FIFO_PROTOCOL_H

#include <algorithm>
#include <cctype>
#include <sstream>
#include <string>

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

#endif
