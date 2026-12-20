#ifndef RESOURCE_SHELTER_INTERFACE_H
#define RESOURCE_SHELTER_INTERFACE_H

#include <string>
#include <vector>

/**
 * Clean integration boundary for Member 3 (Zille)'s Resource & Shelter Manager.
 * Supply quantities are explicit. Incident details come from the live record.
 */
struct SupplyLine {
    std::string resourceId;
    int units = 0;
    int maximum = 0;
};

struct ResourceAllocationRequest {
    int incidentId = 0;
    std::string location;
    std::string severity;
    int estimatedPeopleAffected = 0;
    std::string shelterId;
    std::vector<SupplyLine> supplies;
};

class IResourceShelterModule {
public:
    virtual ~IResourceShelterModule() = default;
    virtual bool requestShelterAndSupplies(const ResourceAllocationRequest& req, std::string& statusOut) = 0;
    virtual std::string moduleName() const = 0;
};

#endif
