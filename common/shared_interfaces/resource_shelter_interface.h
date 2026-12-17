#ifndef RESOURCE_SHELTER_INTERFACE_H
#define RESOURCE_SHELTER_INTERFACE_H

#include <string>

/**
 * Clean integration boundary for Member 3 (Zille)'s Resource & Shelter Manager.
 * Intentionally unimplemented here: Zille owns the concrete implementation.
 */
struct ResourceAllocationRequest {
    int incidentId = 0;
    std::string location;
    std::string severity;
    int estimatedPeopleAffected = 0;
};

class IResourceShelterModule {
public:
    virtual ~IResourceShelterModule() = default;
    virtual bool requestShelterAndSupplies(const ResourceAllocationRequest& req, std::string& statusOut) = 0;
    virtual std::string moduleName() const = 0;
};

#endif
