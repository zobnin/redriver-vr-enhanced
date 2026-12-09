#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

// Packed disc geometry, shared by every placement of a model and both eyes.
struct CityVertex {
    short x, y, z;
    uint8_t u, v, page, palette, shade, wireWeight{};
    int8_t roadEdgeX{}, roadEdgeZ{}, roadEdgeY{};
};
enum CityShade { cityAmbient = 32, cityRoad, cityFoliage, cityLitSprite, cityWater, cityGrass, cityOpenWater, cityTree, cityLitTree, cityTrunk, cityLitTrunk, cityCanvasTop, cityCanvasHem, cityCanvasUnderside, cityFlag, cityRoadPaint };
// Untextured road faces store disc RGB in the u, v and palette bytes.
constexpr uint8_t cityUntextured = 255;
constexpr uint8_t cityRoadOverlay = 64;
constexpr uint8_t cityNoSunShadow = 128; // Decorative attachments omit the sun-map lookup.
struct CityInstance {
    float x, y, z, yaw;
    uint32_t group{}; // Eye pass: 0 for ordinary scenery, otherwise 16-bit facade opacity. Shadow pass: caster footprint.
};
constexpr uint32_t citySolidFacade = 65535;
struct CityFacadeBatch {
    struct Section { int mesh; CityInstance placement; };
    std::vector<Section> sections;
    std::vector<std::size_t> groupEnds; // Back to front. Each group forms one closed silhouette.
};
struct CityMesh {
    int first{}, count{};
    int shadowCount = -1; // Architectural shell precedes optional attachments.
    bool tree{};
    std::vector<CityInstance> visible, casters, farBuildings;
};

struct CabinFillVertex { float x, y, z; uint8_t shade; };
namespace Windscreen { struct Vertex; }
void QuestDrawWindscreen(const std::vector<Windscreen::Vertex>& vertices);
bool QuestPrepareCabinSilhouette();
void QuestDrawCabinSilhouette(const std::vector<CabinFillVertex>& vertices);
bool QuestUploadCity(const std::vector<CityVertex>& vertices, const std::array<const char*, 128>& areaPages);
void QuestReleaseCityGPU();
struct QuestEyeLights;
constexpr int questShadowHalfWidth = 16384;
constexpr int questShadowSize = 1536;
struct SunProjection {
    float x, z, slopeX, slopeZ; // light-space centre on the world Y=0 plane
};
using ShadowPoint = std::array<float, 4>; // World XYZ and the one-based vehicle slot.
void QuestPrepareSunShadows();
bool QuestSunShadowMapActive();
bool QuestRenderSunShadows(const SunProjection& projection, CityMesh* meshes, int count, bool refreshBuildings,
                           const SunProjection& farSun, bool refreshFar,
                           const std::vector<ShadowPoint>& cars, const std::vector<ShadowPoint>* ceilings);
bool QuestCarInShadowMap(int id);
const std::vector<ShadowPoint>& QuestCarShadowMesh(const SunProjection& projection);
void QuestSunShadowUniforms(QuestEyeLights& eye);
void QuestRenderCityMeshes(CityMesh* meshes, int count, int waterIndex, const std::vector<std::array<short, 4>>& waterCorners,
                           const CityFacadeBatch& fading, const QuestEyeLights& lights);
void QuestBlendCityFacades(const CityMesh* meshes, const CityFacadeBatch& fading);
