#pragma once
#include "city_gpu.h"

// Model-space sill centres and the bottom of each window's storey (Y increases down).
struct BalconySite {
    int x, y, z, storeyBottom;
};
struct AwningSite {
    int x, z, top, bottom, yaw, halfWidth;
    bool alternate;
};
struct FacadeAttachments {
    CityMesh balconyMesh;
    std::vector<BalconySite> balconies;
    std::vector<AwningSite> awnings;
    float tangentX{}, tangentZ{};
};
void QuestInitFacadeMaterials(const std::array<const char*, 128>& areaPages);
void QuestBuildFacade(int model, const CityMesh& source, bool alternate, CityMesh& detailed,
                      std::vector<CityVertex>& vertices, FacadeAttachments& attachments);
CityMesh QuestBuildAwning(int halfWidth, std::vector<CityVertex>& vertices);
bool QuestFacadeDetailsEnabled();
bool QuestSetFacadeDetails(bool enabled);
