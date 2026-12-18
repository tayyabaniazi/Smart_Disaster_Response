#include "env_config.h"

#include <cstdlib>
#include <fstream>
#include <sstream>

namespace {
std::string trimCfg(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n\"'");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n\"'");
    return s.substr(a, b - a + 1);
}
}  // namespace

EnvConfig& EnvConfig::instance() {
    static EnvConfig inst;
    return inst;
}

void EnvConfig::loadDotEnvIfPresent(const std::string& path) {
    std::ifstream in(path);
    if (!in.is_open()) return;
    std::string line;
    while (std::getline(in, line)) {
        std::string t = trimCfg(line);
        if (t.empty() || t[0] == '#') continue;
        size_t eq = t.find('=');
        if (eq == std::string::npos) continue;
        std::string k = trimCfg(t.substr(0, eq));
        std::string v = trimCfg(t.substr(eq + 1));
        if (!k.empty() && std::getenv(k.c_str()) == nullptr) {
            ::setenv(k.c_str(), v.c_str(), 0);
        }
    }
}

std::string EnvConfig::getVar(const std::string& name, const std::string& defaultVal) const {
    const char* val = std::getenv(name.c_str());
    if (!val || std::string(val).empty()) return defaultVal;
    return std::string(val);
}

bool EnvConfig::hasVar(const std::string& name) const {
    const char* val = std::getenv(name.c_str());
    return val != nullptr && std::string(val).find_first_not_of(" \t\r\n") != std::string::npos;
}

int EnvConfig::externalRefreshIntervalSec() const {
    std::string raw = getVar("EOC_UPDATE_INTERVAL_SEC", "180");
    try {
        int sec = std::stoi(raw);
        return (sec >= 30 && sec <= 3600) ? sec : 180;
    } catch (...) {
        return 180;
    }
}

std::string EnvConfig::databasePath() const {
    return getVar("EOC_DB_PATH", "data/eoc.db");
}

std::vector<ProviderConfigStatus> EnvConfig::getProviderStatuses() const {
    return {
        {
            "Open-Meteo Weather & Alerts",
            "Weather",
            false,
            true,
            "",
            "https://api.open-meteo.com/v1/forecast",
            "Public API (no API key required; rate-limited respectfully)"
        },
        {
            "Open-Meteo Flood Monitoring",
            "Flood & River Discharge",
            false,
            true,
            "",
            "https://flood-api.open-meteo.com/v1/flood",
            "Public GloFAS river discharge API (no API key required)"
        },
        {
            "USGS Earthquake Hazards Feed",
            "Earthquakes",
            false,
            true,
            "",
            "https://earthquake.usgs.gov/earthquakes/feed/v1.0/summary/all_day.geojson",
            "Official USGS GeoJSON real-time feed (no API key required)"
        },
        {
            "OpenStreetMap Nominatim",
            "Geocoding",
            false,
            true,
            "",
            "https://nominatim.openstreetmap.org/search",
            "Public geocoding with 1 req/sec rate limit + local verified city fallback"
        },
        {
            "OSRM Public Routing",
            "Routing & ETA",
            false,
            true,
            "",
            "https://router.project-osrm.org/route/v1/driving",
            "Public road-distance & travel-time estimator (no live road-closure feed)"
        },
        {
            "OpenWeatherMap Severe Alerts",
            "Weather (Optional Key)",
            true,
            hasVar("OPENWEATHER_API_KEY"),
            "OPENWEATHER_API_KEY",
            "https://api.openweathermap.org/data/3.0/onecall",
            hasVar("OPENWEATHER_API_KEY") ? "API key detected in environment" : "NOT CONFIGURED (set OPENWEATHER_API_KEY)"
        },
        {
            "TomTom Live Traffic Incidents",
            "Traffic & Closures (Optional Key)",
            true,
            hasVar("TOMTOM_API_KEY"),
            "TOMTOM_API_KEY",
            "https://api.tomtom.com/traffic/services/5/incidentDetails",
            hasVar("TOMTOM_API_KEY") ? "API key detected in environment" : "NOT CONFIGURED (set TOMTOM_API_KEY)"
        },
        {
            "External LLM Copilot/NLP",
            "AI Enhancement (Optional Key)",
            true,
            hasVar("OPENAI_API_KEY") || hasVar("GEMINI_API_KEY"),
            "OPENAI_API_KEY / GEMINI_API_KEY",
            "Optional external LLM endpoint",
            (hasVar("OPENAI_API_KEY") || hasVar("GEMINI_API_KEY"))
                ? "External LLM key detected"
                : "NOT CONFIGURED — running transparent local NLP/heuristic AI Engine"
        }
    };
}
