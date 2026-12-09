#include <algorithm>
#include <climits>
#include "driver2.h"
#include "driver1/runtime/materials.h"
#include "scenery.h"
#include "tree_variation.h"
#include "settings.h"
#include "streets.h"
#include "C/event.h"
#include "C/models.h"
#include "world_quad.h"
#include "drive.h"
#include "light_gpu.h"
#include "C/sky.h"
#include <cmath>
#include "C/camera.h"
#include "C/draw.h"
#include "C/dr2roads.h"
#include "C/main.h"
#include "C/map.h"
#include "C/mission.h"
#include "C/spool.h"
#include "C/system.h"
#include "C/texture.h"
#include "ASM/rndrasm.h"

extern MATRIX frustrum_matrix;

bool QuestSceneryInView(const VECTOR_NOPAD& position, int boundingRadius)
{
    const int dx = position.vx - camera_position.vx;
    const int dz = position.vz - camera_position.vz;
    for (const auto& plane : frustrum_matrix.m) {
        if (FIXED(plane[0] * dx + plane[2] * dz) < -80 - boundingRadius)
            return false;
    }
    return true;
}

static bool eyeSphereInView(const VECTOR& eye, int radius)
{
    // A pitched eye can see water or a raised bridge outside the horizontal map frustum.
    const int extent = 2 * eye.vz + 3 * radius;
    return eye.vz >= -radius && ABS(eye.vx) <= extent && ABS(eye.vy) <= extent;
}

bool QuestEyeSphereInView(const VECTOR_NOPAD& position, int radius)
{
    VECTOR eye{};
    VecSubtract(&eye, &position, &camera_position);
    Apply_Inv_CameraMatrix(&eye);
    return eyeSphereInView(eye, radius);
}

int QuestTranslateScenery(const VECTOR_NOPAD& position)
{
    VECTOR relative{};
    VecSubtract(&relative, &position, &camera_position);
    Apply_Inv_CameraMatrix(&relative);
    gte_SetTransVector(&relative);
    return relative.vz + ABS(relative.vx);
}

int QuestPlaceScenery(const CELL_OBJECT& object, int& previousRotation)
{
    if (previousRotation != object.yang) {
        previousRotation = object.yang;
        gte_SetRotMatrix(&CompoundMatrix[previousRotation]);
    }
    return QuestTranslateScenery(object.pos);
}

namespace {
constexpr int roadCell = 1024;
constexpr int roadGridOffset = roadCell / 2;
constexpr int waterTile = 2 * roadCell;
constexpr int regionTiles = 32;
constexpr int tileRadius = 1450; // bounding sphere of a 2048-unit square
// Render Y grows downwards. Chicago's embankment models are placed at 751.
// The sloping bank meets the vertical retaining wall at local Y=-514.
constexpr int chicagoRiverY = 751 - 514;
// The sand tops are at 751 and their short vertical edges end at 768.
constexpr int chicagoLakeY = 760;
constexpr int havanaSeaY = 104; // The sea wall slopes from Y=-16 to 111.

int chicagoWaterHeight(int x, int z)
{
    // The main channel runs west of the lakefront. Its eastern arm follows
    // Z=0 past the last drawbridge (X=128000) before opening into the lake.
    // Keep the divides inland and grade the water through the river mouth.
    const int mainChannelEdge = -128 * roadCell - std::max(0, z) / 8;
    const int fromMainChannel = x - mainChannelEdge;
    const int fromEastArm = std::max(x - 128 * roadCell, std::abs(z) - 16 * roadCell);
    constexpr int outletLength = 32 * roadCell;
    const int distance = std::clamp(std::min(fromMainChannel, fromEastArm), 0, outletLength);
    return chicagoRiverY + (chicagoLakeY - chicagoRiverY) * distance / outletLength;
}
struct WaterRegion {
    int id = -1;
    uint32_t rows[regionTiles]{};
};
WaterRegion waterRegions[4];
TEXTURE_DETAILS waterTexture{};
TEXTURE_DETAILS beachSand{};
TEXTURE_DETAILS chicagoTree{};
TEXTURE_DETAILS bridgeSteel{};
bool hasWaterTexture;

bool mappedWater(short reference, const sdPlane* planes, int count)
{
    // Chicago's moving bridge planes also describe a river underneath the deck.
    if ((reference & 0xe000) || reference >= count) return false;
    const int surface = planes[reference].surface;
    return surface == SURF_WATER || surface == SURF_DEEPWATER || (GameLevel == 0 && surface >= 16 && surface < 32);
}

// A missing collision cell can also be an inaccessible city block. Before
// extending open water, reserve the footprint of roads which pass below it.
struct WaterRoadMap {
    const sdPlane* planes;
    int planeCount;
    const short* levels;
    int levelCount;
    const sdNode* nodes;
    int nodeCount;

    bool lowRoadPlane(int ref, VECTOR pos, int waterY) const {
        if (ref & 0x4000) {
            ref = QuestBspPlane(nodes, nodeCount, ref & 0x3fff, roadCell / 2, roadCell / 2);
        }
        if (unsigned(ref) >= unsigned(planeCount)) return false;
        auto plane = planes[ref];
        if (plane.surface < 32 && plane.surface != SURF_ALLEY) return false;
        if ((plane.surface & 0xe000) == 0x4000 && !plane.b &&
            !IS_CURVED_SURFACE(plane.surface - 32)) return false;
        // Test the downhill corner as well as the centre on sloping approaches.
        if (-sdHeightOnPlane(&pos, &plane) >= waterY) return true;
        if (!plane.b || (!plane.a && !plane.c)) return false;
        if (plane.a) pos.vx += ((plane.a < 0) == (plane.b < 0) ? 1 : -1) * (roadCell / 2 - 1);
        if (plane.c) pos.vz += ((plane.c < 0) == (plane.b < 0) ? 1 : -1) * (roadCell / 2 - 1);
        return -sdHeightOnPlane(&pos, &plane) >= waterY;
    }

    bool lowRoad(short ref, VECTOR pos, int waterY) const {
        if (ref == -1) return false;
        if ((ref & 0x6000) != 0x2000) return lowRoadPlane(ref, pos, waterY);
        // Sunken highways often share a collision cell with an upper street.
        for (int i = ref & 0x1fff; i + 1 < levelCount; i += 2) {
            if (lowRoadPlane(levels[i + 1], pos, waterY)) return true;
            if (levels[i] == SHRT_MIN) break;
        }
        return false;
    }
};

QuestWorldQuad& drawWorldPanel(const SVECTOR (&corners)[4], const UV_INFO (&uv)[4],
                              unsigned short page, unsigned short palette, unsigned int light, QuestWorldQuad* packet = nullptr)
{
    VECTOR eye[4];
    int depth = 0;
    for (int j = 0; j < 4; ++j) {
        gte_ldv0(&corners[j]);
        gte_rtv0tr();
        gte_stlvnl(&eye[j]);
        depth += eye[j].vz;
    }
    auto& quad = packet ? *packet : QuestAddWorldQuad(current->ot + std::clamp(depth / 32, 1, OTSIZE - 3));
    quad.tpage = page;
    quad.clut = palette;
    quad.tag.pad0 = light & 255;
    quad.tag.pad1 = (light >> 8) & 255;
    quad.tag.pad2 = (light >> 16) & 255;
    for (int j = 0; j < 4; ++j) {
        quad.points[j] = {float(eye[j].vx), float(eye[j].vy), float(eye[j].vz)};
        quad.uv[j][0] = uv[j].u;
        quad.uv[j][1] = uv[j].v;
    }
    return quad;
}
} // namespace

float QuestTrafficWaterY(float x, float z) {
    if (GameLevel == 0) return chicagoWaterHeight(int(x), int(z));
    return GameLevel == 1 ? havanaSeaY : 0.f;
}

bool QuestWaterMask(int region, const short* map, int bytes, uint32_t (&rows)[32])
{
    if (bytes < 8 || map[0] != 2 || map[1] < 8 + 64*64*2 || map[1] > map[2] ||
        map[2] > map[3] || map[3] > bytes || (map[1] & 3) || (map[2] & 1) || (map[3] & 3)) return false;
    const auto* data = reinterpret_cast<const char*>(map);
    WaterRoadMap road{reinterpret_cast<const sdPlane*>(data + map[1]), (map[2] - map[1]) / int(sizeof(sdPlane)),
                      map + map[2] / 2, (map[3] - map[2]) / 2,
                      reinterpret_cast<const sdNode*>(data + map[3]), (bytes - map[3]) / int(sizeof(sdNode))};
    uint32_t wet[regionTiles]{};
    uint32_t mapped[regionTiles]{};
    for (int z = 0; z < regionTiles; ++z) {
        for (int x = 0; x < regionTiles; ++x) {
            const short* cell = map + 4 + z * 2 * 64 + x * 2;
            for (int offset : {0, 1, 64, 65}) {
                if (mappedWater(cell[offset], road.planes, road.planeCount))
                    mapped[z] |= 1u << x;
                if (cell[offset] == -1)
                    wet[z] |= 1u << x;
            }
        }
        wet[z] |= mapped[z];
    }
    if (IsDriver1City(GameLevel)) {
        std::copy_n(mapped, regionTiles, rows);
        return true;
    }
    // The collision map stops at the shallows. Extend the surface beneath
    // the bank meshes, whose geometry defines the visible shoreline.
    for (int z = 0; z < regionTiles; ++z) {
        uint32_t row = 0;
        for (int dz = MAX(0, z - 2); dz <= MIN(regionTiles - 1, z + 2); ++dz)
            row |= wet[dz];
        rows[z] = row | (row << 1) | (row >> 1) | (row << 2) | (row >> 2);
        // Only inferred water can spill onto a road. Keep mapped water at crossings.
        for (uint32_t candidates = rows[z] & ~mapped[z]; candidates; candidates &= candidates - 1) {
            const int x = __builtin_ctz(candidates);
            const auto tile = QuestWaterPosition(region, x, z);
            const short* cell = map + 4 + z * 2 * 64 + x * 2;
            for (int i = 0; i < 4; ++i) {
                VECTOR pos{tile.vx + ((i & 1) ? roadCell/2 : -roadCell/2), 0,
                           tile.vz + ((i & 2) ? roadCell/2 : -roadCell/2)};
                const int y = GameLevel == 1 ? tile.vy : chicagoWaterHeight(pos.vx, pos.vz);
                if (road.lowRoad(cell[(i & 1) + (i >> 1) * 64], pos, y)) {
                    rows[z] &= ~(1u << x);
                    break;
                }
            }
        }
    }
    return true;
}

VECTOR_NOPAD QuestWaterPosition(int id, int x, int z)
{
    const int cx = ((id % regions_across) * regionTiles + x) * waterTile - units_across_halved + roadGridOffset + roadCell;
    const int cz = ((id / regions_across) * regionTiles + z) * waterTile - units_down_halved + roadGridOffset + roadCell;
    return {cx, int(QuestTrafficWaterY(cx, cz)), cz};
}

std::array<short, 4> QuestWaterCornerOffsets(const VECTOR_NOPAD& center)
{
    if (GameLevel != 0) return {};
    std::array<short, 4> heights;
    for (int i = 0; i < 4; ++i) {
        const int x = center.vx + ((i & 1) ? roadCell : -roadCell);
        const int z = center.vz + ((i & 2) ? roadCell : -roadCell);
        heights[i] = chicagoWaterHeight(x, z) - center.vy;
    }
    return heights;
}

void QuestInitScenery()
{
    CityTrees::configure(EnhancementEnabled(Enhancement::trees) ? GetEnhancementSettings().treeVariation : 0);
    for (auto& region : waterRegions) region.id = -1;
    waterTexture = {};
    GetTextureDetails(IsDriver1City(GameLevel) ? (char*)importedMaterials(GameLevel).water : (char*)"SEA", &waterTexture, 0);
    hasWaterTexture = waterTexture.coords.u0 != waterTexture.coords.u1;
    beachSand = {};
    if (GameLevel == 0 && !gDemoLevel)
        GetTextureDetails("SAND", &beachSand, 0);
    chicagoTree = {};
    if (GameLevel == 0 || IsDriver1City(GameLevel))
        GetTextureDetails(IsDriver1City(GameLevel) ? (char*)importedMaterials(GameLevel).tree : (char*)"TREE02", &chicagoTree, 0);
    bridgeSteel = {};
    if (GameLevel == 0 && !gDemoLevel)
        GetTextureDetails("EL1", &bridgeSteel, 0);
}

bool QuestTreeSprite(const MODEL* model)
{
    if (!(model->shape_flags & SHAPE_FLAG_SPRITE)) return false;
    if (model->flags2 & MODEL_FLAG_TREE) return true;
    // The broad-canopied Chicago tree lacks the tree flag on the disc.
    if (!model->num_polys || chicagoTree.coords.u0 == chicagoTree.coords.u1) return false;
    const auto* p = GET_RELOC_MODEL_DATA(PL_POLYFT4, model, poly_block);
    return p->texture_set == chicagoTree.texture_page && p->texture_id == chicagoTree.texture_number;
}

int QuestTreeYaw(const CELL_OBJECT& object)
{
    return CityTrees::yaw(object.pos.vx, object.pos.vz, object.yang);
}

void QuestDrawTree(const CELL_OBJECT& object, MODEL* model, unsigned colour, SVECTOR* shadowVertices)
{
    const auto* verts = GET_MODEL_DATA(SVECTOR, model, vertices);
    const auto* geometry = model->instance_number < 0 ? model : modelpointers[model->instance_number];
    if (!geometry->num_vertices) return;
    const int root = std::max_element(verts, verts + geometry->num_vertices,
                                     [](const SVECTOR& a, const SVECTOR& b) { return a.vy < b.vy; })->vy;
    const unsigned style = QuestTreeStyle(object);
    const auto& shape = CityTrees::shapes[style & 63];
    const int heading = QuestTreeYaw(object);
    const float bend = QuestWindStrength() * sinf(QuestWindPhase() + object.pos.vx*.00023f + object.pos.vz*.00017f)
                       * shape.height * shape.flex;
    const float dx = shape.lean * matrixtable[heading].m[0][0] / ONE + bend;
    const float dz = shape.lean * matrixtable[heading].m[2][0] / ONE + .42f*bend;
    // DrawSprites has already set the eye-space translation for this object.
    for (int panel : questTreePanels) {
        gte_SetRotMatrix(&CompoundMatrix[(heading + panel) & 63]);
        const auto* cursor = GET_MODEL_DATA(unsigned char, model, poly_block);
        for (int i = 0; i < model->num_polys; ++i) {
            const auto* p = reinterpret_cast<const PL_POLYFT4*>(cursor);
            const int kind = *cursor & 31;
            cursor += PolySizes[kind];
            if (kind != 21 && kind != 11) continue;
            SVECTOR corners[] = {QuestTreeVertex(verts[p->v0], i, 0), QuestTreeVertex(verts[p->v1], i, 1),
                                       verts[p->v2], verts[p->v3]};
            float rise[4];
            for (int j = 0; j < 4; ++j) {
                auto& v = corners[j];
                rise[j] = root - v.vy;
                const float width = 1.f + shape.width * std::min(rise[j] / 160.f, 1.f);
                v.vx = std::lround(v.vx * width);
                v.vz = std::lround(v.vz * width);
                v.vy = std::lround(root - rise[j] * shape.height);
            }
            // The legacy sprite projector consumes one sheet in its own axes.
            // Give it the same deformed outline and keep its existing draw budget.
            if (shadowVertices && panel == 0) {
                const unsigned indices[] = {p->v0, p->v1, p->v2, p->v3};
                for (int j = 0; j < 4; ++j) {
                    auto& v = shadowVertices[indices[j]];
                    v = corners[j];
                    // The projector maps sheet X to world Z and sheet Z to world X.
                    v.vx += std::lround(rise[j] * dz);
                    v.vz += std::lround(rise[j] * dx);
                }
            }
            const UV_INFO uv[] = {p->uv0, p->uv1, p->uv2, p->uv3};
            auto& q = drawWorldPanel(corners, uv, texture_pages[p->texture_set], texture_cluts[p->texture_set][p->texture_id], colour);
            const int tint = (style >> 6) & 3;
            if (i == 0 && tint) {
                q.tag.code = questTreeCrownCode;
                q.tag.pgxp_index = tint;
            }
            for (int j=0; j<4; ++j) {
                const auto& r = inv_camera_matrix.m;
                q.points[j].x += rise[j]*(dx*r[0][0] + dz*r[0][2])/ONE;
                q.points[j].y += rise[j]*(dx*r[1][0] + dz*r[1][2])/ONE;
                q.points[j].z += rise[j]*(dx*r[2][0] + dz*r[2][2])/ONE;
            }
        }
    }
}

void QuestDrawRigidMesh(MODEL* model, unsigned colour)
{
    const auto* verts = GET_MODEL_DATA(SVECTOR, model, vertices);
    const auto* cursor = GET_MODEL_DATA(unsigned char, model, poly_block);
    for (int i = 0; i < model->num_polys; ++i) {
        const auto* f = reinterpret_cast<const PL_POLYFT4*>(cursor);
        const int kind = *cursor & 31;
        cursor += PolySizes[kind];
        if ((kind | 1) != 11 && (kind | 1) != 21 && (kind | 1) != 23) continue;
        // Repeat the last corner for triangular PS1 faces in the world strip.
        const bool triangle = (kind & 1) == 0;
        const SVECTOR corners[] = {verts[f->v0], verts[f->v1], verts[f->v2], verts[triangle ? f->v2 : f->v3]};
        const UV_INFO* tex = (kind | 1) == 23 ? &reinterpret_cast<const POLYGT4*>(f)->uv0 : &f->uv0;
        const UV_INFO uv[] = {tex[0], tex[1], tex[2], tex[triangle ? 2 : 3]};
        drawWorldPanel(corners, uv, texture_pages[f->texture_set], texture_cluts[f->texture_set][f->texture_id], colour);
    }
}

static void drawRigidEvent(const EVENT& ev, unsigned id)
{
    if (ev.model < 0 || ev.model >= MAX_MODEL_SLOTS) return;
    MODEL* model = modelpointers[ev.model];
    VECTOR_NOPAD p;
    MATRIX local, transform;
    int angle;
    const auto* rotor = GetRigidEventPose(ev, id, p, local, angle);
    if (!model || !model->num_vertices) {
        if (local.m[1][1] == ONE) QuestBatchCityEvent(ev.model, p, ratan2(local.m[0][2], local.m[0][0]));
        return;
    }
    const int radius = CityViewRadius(GameLevel) + model->bounding_sphere;
    const float dx = p.vx - camera_position.vx, dz = p.vz - camera_position.vz;
    if (dx*dx + dz*dz > float(radius)*radius || !QuestEyeSphereInView(p, model->bounding_sphere)) return;
    MulMatrix0(&inv_camera_matrix, &local, &transform);
    gte_SetRotMatrix(&transform);
    QuestTranslateScenery(p);
    QuestDrawRigidMesh(model, combointensity);
    if (rotor) {
        SVECTOR corners[4];
        GetHelicopterRotorCorners(angle, corners);
        const auto& t = rotor->coords;
        const UV_INFO uv[] = {{t.u0,t.v0}, {t.u1,t.v1}, {t.u3,t.v3}, {t.u2,t.v2}};
        drawWorldPanel(corners, uv, rotor->tpageid | 0x40, rotor->clutid, 0x7f7f7f, &QuestAddEffectQuad());
    }
}

void DrawCityEventModels()
{
    int cursor = 0;
    unsigned id;
    while (const auto* ev = NextRigidEvent(cursor, id))
        drawRigidEvent(*ev, id);
    const EVENT* lorries;
    const int count = GetActiveMissionLorries(lorries, id);
    for (int i = 0; i < count; ++i)
        drawRigidEvent(lorries[i], id + i);
}

void QuestDrawBridgeUnderside(MODEL* model, int yaw)
{
    if (!model->num_polys || bridgeSteel.coords.u0 == bridgeSteel.coords.u1) return;
    const auto* vertices = GET_MODEL_DATA(SVECTOR, model, vertices);
    auto* cursor = GET_MODEL_DATA(unsigned char, model, poly_block);
    const auto& uv = bridgeSteel.coords;
    const int direction = yaw < 32 ? 1 : -1; // adjacent lanes may face opposite ways
    for (int i = 0; i < model->num_polys; ++i) {
        const int type = *cursor & 31;
        const auto* face = reinterpret_cast<const PL_POLYFT4*>(cursor);
        cursor += PolySizes[type];
        if (type != 21) continue;
        // The road, median and sidewalk have different footprints. Follow
        // each horizontal deck face and leave the vertical curbs alone.
        const unsigned char ids[] = {face->v0, face->v3, face->v2, face->v1};
        const short height = vertices[ids[0]].vy;
        if (vertices[ids[1]].vy != height || vertices[ids[2]].vy != height ||
            vertices[ids[3]].vy != height) continue;
        SVECTOR corners[4];
        UV_INFO coords[4];
        for (int j = 0; j < 4; ++j) {
            const auto& src = vertices[ids[j]];
            // Road tiles overlap slightly on the PSX. Meet at the grid line
            // so adjacent coplanar metal panels do not fight in the depth buffer.
            const int x = std::clamp<int>(src.vx, -roadGridOffset, roadGridOffset);
            const int z = std::clamp<int>(src.vz, -roadGridOffset, roadGridOffset);
            corners[j] = {short(x), 0, short(z)};
            coords[j].u = uv.u0 + (uv.u1 - uv.u0) * (roadGridOffset + direction * x) / roadCell;
            coords[j].v = uv.v0 + (uv.v2 - uv.v0) * (roadGridOffset + direction * z) / roadCell;
        }
        drawWorldPanel(corners, coords, bridgeSteel.tpageid, bridgeSteel.clutid, plotContext.colour);
    }
}

void QuestDrawBridgeGirderInterior(MODEL* model)
{
    if (!model->num_vertices || !model->num_polys) return;
    auto* vertices = GET_MODEL_DATA(SVECTOR, model, vertices);
    // Below road level the original side girders have a bottom and an outer
    // wall. Use the bottom edges to locate their missing inner wall and ends.
    int minX = 32767, maxX = -32768, minZ = 32767, maxZ = -32768;
    for (int i = 0; i < model->num_vertices; ++i) {
        const auto& v = vertices[i];
        if (v.vy <= 0) continue;
        minX = std::min<int>(minX, v.vx);
        maxX = std::max<int>(maxX, v.vx);
        minZ = std::min<int>(minZ, v.vz);
        maxZ = std::max<int>(maxZ, v.vz);
    }
    if (minX >= maxX) return;
    auto* cursor = GET_MODEL_DATA(unsigned char, model, poly_block);
    for (int i = 0; i < model->num_polys; ++i) {
        const int type = *cursor & 31;
        const auto* face = reinterpret_cast<const PL_POLYFT4*>(cursor);
        cursor += PolySizes[type];
        if (type != 11) continue;
        SVECTOR wall[] = {vertices[face->v0], vertices[face->v1], vertices[face->v2], vertices[face->v3]};
        const short outer = wall[0].vx;
        if (wall[1].vx != outer || wall[2].vx != outer || wall[3].vx != outer) continue;
        const auto heights = std::minmax_element(wall, wall + 4, [](const SVECTOR& a, const SVECTOR& b) {
            return a.vy < b.vy;
        });
        if (heights.first->vy >= 0 || heights.second->vy <= 0) continue;
        const short inner = outer == minX ? maxX : minX;
        const UV_INFO uv[] = {face->uv0, face->uv1, face->uv2, face->uv3};
        const auto page = texture_pages[face->texture_set];
        const auto palette = texture_cluts[face->texture_set][face->texture_id];
        for (auto& v : wall) v.vx = inner;
        drawWorldPanel(wall, uv, page, palette, combointensity);
        for (int j = 0; j < 4; ++j) {
            const auto& a = wall[j];
            const auto& b = wall[(j + 1) % 4];
            if (a.vz != b.vz || (a.vz != minZ && a.vz != maxZ)) continue;
            SVECTOR cap[] = {a, b, b, a};
            cap[2].vx = cap[3].vx = outer;
            drawWorldPanel(cap, uv, page, palette, combointensity);
        }
    }
}

bool QuestWaterMaterial(int page, int palette)
{
    return hasWaterTexture && page == waterTexture.texture_page && palette == waterTexture.texture_number;
}

bool QuestBeachSandMaterial(int page, int palette)
{
    return beachSand.coords.u0 != beachSand.coords.u1 && page == beachSand.texture_page &&
           palette == beachSand.texture_number;
}

void QuestWaterUniforms(float (&data)[6][4])
{
    for (int i = 0; i < 3; ++i) {
        data[0][i] = inv_camera_matrix.m[i][0] / float(ONE);
        data[1][i] = inv_camera_matrix.m[i][2] / float(ONE);
    }
    data[0][3] = camera_position.vx / 256.f;
    data[1][3] = camera_position.vz / 256.f;
    const float deep[][3] = {{.15f,.19f,.20f}, {.12f,.22f,.23f}, {.15f,.15f,.19f}, {.035f,.055f,.08f}};
    std::copy_n(deep[gTimeOfDay & 3], 3, data[2]);
    data[2][3] = (CameraCnt & 4095) / 4096.f;
    QuestSkyClearColor(data[3]);
    data[3][3] = QuestSunStrength();
    const auto& sun = QuestSunDirection();
    const float length = std::hypot(float(sun.vx), float(sun.vz));
    data[4][0] = sun.vx / length;
    data[4][1] = sun.vz / length;
    const int page = waterTexture.texture_page;
    const bool resident = hasWaterTexture && (tpageloaded[page] || (nperms && tpageslots[0] == page));
    data[4][2] = resident ? texture_pages[page] & 31 : -1;
    data[4][3] = resident ? texture_cluts[page][waterTexture.texture_number] : -1;
    data[5][0] = QuestOceanBackdropStrength();
    data[5][1] = ((GameLevel == 1 ? havanaSeaY : 0) - camera_position.vy) / 256.f;
}

void QuestDrawWater()
{
    // The city index owns the open water when instancing is available.
    if ((GameLevel > 1 && !IsDriver1City(GameLevel)) || gDemoLevel || !hasWaterTexture || QuestHasCity()) return;
    const int ambient = combointensity & 255;
    const unsigned colour = (ambient * 3 / 4) | ((ambient * 2 / 3) << 8) | ((ambient / 2) << 16);
    const auto& tex = waterTexture.coords;
    const UV_INFO uv[] = {{tex.u0, tex.v0}, {tex.u1, tex.v1}, {tex.u3, tex.v3}, {tex.u2, tex.v2}};
    SVECTOR corners[4] = {
        {-roadCell, 0, -roadCell}, {roadCell, 0, -roadCell}, {roadCell, 0, roadCell}, {-roadCell, 0, roadCell}
    };
    const int radius = questSceneryRadius;
    const int centerX = (camera_position.vx - roadGridOffset + units_across_halved) / waterTile;
    const int centerZ = (camera_position.vz - roadGridOffset + units_down_halved) / waterTile;
    gte_SetRotMatrix(&inv_camera_matrix);
    for (int slot = 0; slot < 4; ++slot) {
        WaterRegion& region = waterRegions[slot];
        const short* map = RoadMapDataRegions[slot];
        const int id = RoadMapRegions[slot];
        if (loading_region[slot] != -1 || id < 0 || !map || map[0] != 2) {
            region.id = -1;
            continue;
        }
        if (region.id != id) {
            const auto* spool=reinterpret_cast<const Spool*>(RegionSpoolInfo+spoolinfo_offsets[id]);
            const int pvs=*reinterpret_cast<const int*>(PVS_Buffers[slot]-4);
            if (!QuestWaterMask(id,map,spool->roadm_size*CDSECTOR_SIZE-4-pvs,region.rows)) continue;
            region.id=id;
        }
        const int originX = (id % regions_across) * regionTiles;
        const int originZ = (id / regions_across) * regionTiles;
        const int minX = MAX(0, centerX - radius - originX), maxX = MIN(regionTiles - 1, centerX + radius - originX);
        const int minZ = MAX(0, centerZ - radius - originZ), maxZ = MIN(regionTiles - 1, centerZ + radius - originZ);
        for (int z = minZ; z <= maxZ; ++z) {
            for (int x = minX; x <= maxX; ++x) {
                if (!(region.rows[z] & (1u << x))) continue;
                const VECTOR_NOPAD pos=QuestWaterPosition(id,x,z);
                VECTOR view{};
                VecSubtract(&view, &pos, &camera_position);
                Apply_Inv_CameraMatrix(&view);
                if (!eyeSphereInView(view, tileRadius))
                    continue;
                const auto heights = QuestWaterCornerOffsets(pos);
                corners[0].vy = heights[0];
                corners[1].vy = heights[1];
                corners[2].vy = heights[3];
                corners[3].vy = heights[2];
                gte_SetTransVector(&view);
                auto& surface = drawWorldPanel(corners, uv, texture_pages[waterTexture.texture_page],
                                               texture_cluts[waterTexture.texture_page][waterTexture.texture_number],
                                               colour, &QuestAddWorldQuad(current->ot + OTSIZE - 2));
                setcode(&surface, questOpenWaterCode);
            }
        }
    }
}
