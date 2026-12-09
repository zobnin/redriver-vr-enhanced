#pragma once
#include <array>
#include "enhancements/settings.h"

// Included after driver2.h. The disc stores positions modulo 65536.
constexpr int questSceneryRadius = 28; // map cells
bool QuestSceneryInView(const VECTOR_NOPAD& position, int boundingRadius);
bool QuestEyeSphereInView(const VECTOR_NOPAD& position, int radius);
void QuestDrawRigidMesh(MODEL* model, unsigned colour);
int QuestTranslateScenery(const VECTOR_NOPAD& position);
int QuestPlaceScenery(const CELL_OBJECT& object, int& previousRotation);
void QuestInitScenery();
// Three double-sided sheets, 120 degrees apart in the game's 64-step yaw table.
constexpr std::array<int, 3> questTreePanels = {0, 21, 43};
inline SVECTOR QuestTreeVertex(SVECTOR v, int face, int corner)
{
    // The first quad is the crown, with its upper edge at corners 0 and 1.
    // Splay the tops away from the shared trunk so the crown has depth from above.
    if (face == 0 && corner < 2) v.vz += ABS(v.vx) / 3;
    return v;
}
bool QuestTreeSprite(const MODEL* model);
unsigned QuestTreeStyle(const CELL_OBJECT& object);
int QuestTreeYaw(const CELL_OBJECT& object);
void QuestDrawTree(const CELL_OBJECT& object, MODEL* model, unsigned colour, SVECTOR* shadowVertices);
void DrawCityEventModels();
void QuestBatchCityEvent(int model, const VECTOR_NOPAD& position, int yaw);
void QuestDrawStreetWires();
void QuestDrawBridgeUnderside(MODEL* model, int yaw);
void QuestDrawBridgeGirderInterior(MODEL* model);
void QuestDrawWater();
float QuestOceanBackdropStrength();
void QuestWaterUniforms(float (&data)[6][4]);
bool QuestWaterMaterial(int page, int palette);
bool QuestBeachSandMaterial(int page, int palette);
constexpr int cityViewMetres = 320;
inline int CityViewRadius(int city) { return cityViewMetres * CityUnitsPerMetre(city); }
// The far sun map also covers the offset of its snapped centre and sloping streets.
inline int FarShadowHalfWidth(int city) { return (cityViewMetres + 64) * CityUnitsPerMetre(city); }
const VECTOR& DriveViewCentre();
void QuestInitCity();
bool QuestCarHasSunShadow(int id);
bool QuestHasCity();
bool QuestStreetHeight(float x, float z, int& y);
bool QuestHavanaOpenWater(int x, int z, int groundY);
bool QuestCityObjectExists(int region, int packedIndex, bool skipSubmitted = false);
struct QuestEyeLights;
void QuestDrawCity(const QuestEyeLights& lights, bool mirror);
void QuestDrawFadingFacades();
bool QuestCityModel(int type);
bool QuestCityOwnsModel(const CELL_OBJECT& object);
bool QuestBuildingShadowReceiver(const CELL_OBJECT& object);
bool QuestBatchGround(const CELL_OBJECT& object, int index);
bool QuestWindDeformedModel(int type);
void QuestClearSubmittedScenery();
bool QuestScenerySubmitted(int index);
void QuestMarkScenerySubmitted(int index);
struct QuestWallHit {
    float fraction = 1.f, normalX{}, normalZ{};
};
QuestWallHit QuestTraceBuildingWalls(const VECTOR_NOPAD& from, const VECTOR_NOPAD& to);
// Highest solid surface in renderer coordinates (Y down), or INT_MAX for open sky.
int QuestRainSurfaceY(int x, int z);
float QuestAircraftClearanceY(float x, float z);
float QuestTrafficWaterY(float x, float z);
bool QuestWaterMask(int region, const short* map, int bytes, uint32_t (&rows)[32]);
VECTOR_NOPAD QuestWaterPosition(int region, int x, int z);
std::array<short, 4> QuestWaterCornerOffsets(const VECTOR_NOPAD& center);
struct QuestWorldQuad;
void QuestBeginSceneryEye();
QuestWorldQuad& QuestAddWorldQuad(OTTYPE* bucket);
QuestWorldQuad& QuestAddLampQuad();
QuestWorldQuad& QuestAddEffectQuad();
void DrawSmokeBillboard(const VECTOR& eye, int radius, const POLY_FT4& material);
void QuestDrawEffectSprites();
bool QuestDrawBreakableGlass(int model, const short (&rotation)[3][3], const VECTOR& eye);
