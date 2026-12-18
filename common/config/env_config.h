#ifndef ENV_CONFIG_H
#define ENV_CONFIG_H

#include <string>
#include <vector>

struct ProviderConfigStatus {
    std::string providerName;
    std::string category;
    bool requiresKey = false;
    bool configured = false;
    std::string envVarName;
    std::string endpointSummary;
    std::string notes;
};

class EnvConfig {
public:
    static EnvConfig& instance();

    void loadDotEnvIfPresent(const std::string& path = ".env");
    std::string getVar(const std::string& name, const std::string& defaultVal = "") const;
    bool hasVar(const std::string& name) const;

    int externalRefreshIntervalSec() const;
    std::string databasePath() const;

    std::vector<ProviderConfigStatus> getProviderStatuses() const;

private:
    EnvConfig() = default;
};

#endif
