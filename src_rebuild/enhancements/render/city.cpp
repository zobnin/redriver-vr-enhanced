#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstring>
#include <deque>
#include <map>
#include <vector>
#include <GLES3/gl3.h>
#include "city_gpu.h"
#include "light_gpu.h"
#include "ambient_models.h"
#include "ambient_traffic.h"
#include "driver2.h"
#include "driver1/runtime/materials.h"
#include "driver1/model_instance.h"
#include "driver1/runtime/surface.h"
#include "driver1/runtime/scenery_collision.h"
#include "driver1/runtime/fixtures.h"
#include "driver1/runtime/traffic_dividers.h"
#include "settings.h"
#include "scenery.h"
#include "facades.h"
#include "distant_cars.h"
#include "actor_appearance.h"
#include "C/dr2roads.h"
#include "streets.h"
#include "tree_variation.h"
#include "props.h"
#include "street_lamps.h"
#include "world_quad.h"
#include "ASM/rndrasm.h"
#include "C/camera.h"
#include "C/cell.h"
#include "C/draw.h"
#include "C/event.h"
#include "C/main.h"
#include "C/map.h"
#include "C/mission.h"
#include "C/players.h"
#include "C/models.h"
#include "C/objanim.h"
#include "C/spool.h"
#include "C/sky.h"
#include "C/system.h"
#include "C/texture.h"

extern char* g_CurrentLevelSpoolData;


namespace {
constexpr int chunkSide = 8;
constexpr int firstTrafficModel = MAX_MODEL_SLOTS;
constexpr int waterModel = firstTrafficModel + trafficModelCount;
int wirePage, wirePalette, flagPage, flagPalette;
int seawallPage, seawallPalette, kerbPage, kerbPalette;
constexpr int regionSide = 32;
struct Wall { float x, z, endX, endZ, top, bottom; };
struct RoadPlane {
    int center = INT_MAX;
    int riseX{}, riseZ{}; // Height change from the centre to a positive grid edge.
};
// Where a Driver 1 ground face crosses a grid line: a stretch of the line in
// local coordinates and the face height at both of its ends.
struct EdgeSpan { int from, to, yFrom, yTo; };
using RainFace = std::array<SVECTOR, 3>;
struct MapModel {
    std::vector<RainFace> rainFaces;
    std::vector<Wall> walls;
    std::vector<std::array<SVECTOR,4>> glass;
    int radius{}, top{}, bottom{};
    bool facade{}, windDeformed{}, pole{}, sprite{}, waterTile{}, seawall{}, castsLocalShadow{};
    int detailed = -1, alternate = -1, balconyMesh = -1;
    int groundModel = -1; // Complete pavement mesh, including the original painted markings.
    RoadPlane road;
    // Driver 1 level surfaces past each local side (+X, -Z, -X, +Z); a side in
    // closedSides has upright, steep or distant geometry and keeps its overhang.
    std::array<std::vector<EdgeSpan>, 4> overhang;
    unsigned closedSides{};
    std::vector<SVECTOR> joints;
};
struct Placement {
    CELL_OBJECT object;
    int region, packedIndex, bridge = -1;
    int roadEdges{};
    int firstAttachment{}, attachmentCount{};
    unsigned short treeStyle{};
};
struct WireLine { VECTOR_NOPAD a{}, b{}; };
struct WireSpan {
    WireLine line;
    VECTOR_NOPAD midpoint;
    int radius, regionA, indexA, regionB, indexB;
};
std::array<MapModel, waterModel + 1> modelsInfo;
std::vector<CityMesh> meshes(waterModel + 1);
std::vector<std::array<short, 4>> waterCorners, indexedWaterCorners;
struct FacadeGroup {
    XZPAIR center;
    int extent{};
    std::vector<Placement> sections;
};
struct FadingFacade {
    const FacadeGroup* group;
    float distance;
    uint32_t opacity;
};
std::vector<FadingFacade> fadingGroups;
CityFacadeBatch fadingFacades;
struct RadiusSelection {
    int x{}, z{}, radius = -1;
    std::vector<const Placement*> objects;
    std::vector<FadingFacade> facades;
};
struct Chunk {
    RadiusSelection selections[2]; // Main stereo pair and the shorter mirror view.
    int extent{};
    bool hasWater{}, coastal{};
    float roofY = 1.e9f;
    std::vector<CELL_OBJECT> rainSurfaces;
    std::vector<Placement> objects;
    std::vector<FacadeGroup> facades;
    std::vector<Wall> walls;
};
int chunksAcross, chunksDown, maxExtent, shadowFrame = -1;
std::vector<Chunk> chunks;
// Ground tiles sit on a 1024-unit grid in Driver 2 and a 1500-unit grid in Driver 1.
int roadStep() { return IsDriver1City(GameLevel) ? 1500 : 1024; }
// World-space neighbours in local yaw order (+X, -Z, -X, +Z at yaw zero).
using RoadKey = std::array<int, 5>; // World X, Z, centre Y and half-rise along world X and Z.
std::map<RoadKey, unsigned> roadNeighbours;
std::vector<WireSpan> streetWires;
std::vector<CityFacadeBatch::Section> facadeInstances;
struct ShadowCaster {
    Placement item;
    float x, z, extentX, extentZ;
    XZPAIR groupCenter;
    int groupExtent;
    bool present = false;
};
std::vector<ShadowCaster> shadowCasters;
std::vector<size_t> localCasters;
SunProjection sunProjection, farProjection;
XZPAIR shadowRangeCenter;
constexpr int shadowRangeTravel = 16 * 256;
bool shadowMapActive;
bool withinRange(int x, int z, int cx, int cz, int limit) {
    const int64_t dx = x - cx, dz = z - cz;
    return limit >= 0 && dx*dx + dz*dz <= int64_t(limit)*limit;
}
bool facadeInRange(XZPAIR center, int extent, int cameraX, int cameraZ, int margin = 0) {
    return withinRange(center.x, center.z, cameraX, cameraZ, CityViewRadius(GameLevel) - extent - margin);
}
bool casterInRange(const ShadowCaster& caster) {
    return caster.groupExtent < 0 || facadeInRange(caster.groupCenter, caster.groupExtent,
                                                   shadowRangeCenter.x, shadowRangeCenter.z, shadowRangeTravel);
}
Chunk* chunkAt(int x, int z) {
    const int cx = (x + units_across_halved) / (chunkSide * MAP_CELL_SIZE);
    const int cz = (z + units_down_halved) / (chunkSide * MAP_CELL_SIZE);
    if (chunks.empty() || cx < 0 || cz < 0 || cx >= chunksAcross || cz >= chunksDown)
        return nullptr;
    return &chunks[cz * chunksAcross + cx];
}
// The ordering table holds packet pointers until both map passes finish.
// A deque can grow without moving packets already linked for this eye.
std::deque<QuestWorldQuad> worldPackets;
size_t usedPackets;
OTTYPE effectSprites{};

const char* sectors(int offset, int count) {
    const int limit = citylumps[GameLevel][CITYLUMP_SPOOL].y / CDSECTOR_SIZE;
    if (offset < 0 || count <= 0 || offset > limit - count)
        return nullptr;
    return g_CurrentLevelSpoolData + offset * CDSECTOR_SIZE;
}

using ModelTable = std::array<const MODEL*, MAX_MODEL_SLOTS>;
using PageTable = std::array<const char*, 128>;

void readArea(int area, ModelTable& models, PageTable& pages) {
    const auto& data = AreaData[area];
    if (data.num_tpages > 16)
        return;
    for (int i = 0; i < data.num_tpages; ++i) {
        int page = AreaTPages[16 * area + i];
        if (page >= 0 && page < int(pages.size()))
            pages[page] = sectors(data.gfx_offset + 17 * i, 17);
    }

    const char* block = sectors(data.model_offset, data.model_size);
    if (!block)
        return;
    const char* end = block + (data.model_size - 1) * CDSECTOR_SIZE;
    const auto* ids = reinterpret_cast<const unsigned short*>(end);
    if (ids[0] >= CDSECTOR_SIZE / sizeof(*ids))
        return;
    for (int i = 0; i < ids[0] && end - block >= 4; ++i) {
        int size;
        memcpy(&size, block, sizeof(size));
        block += 4;
        if (size < 0 || size > end - block)
            return;
        if (size >= int(sizeof(MODEL)) && ids[i + 1] < models.size()) {
            const auto* model = reinterpret_cast<const MODEL*>(block);
            // Validate local vertex and polygon ranges before retaining a model
            // from an area the regular loader has yet to visit.
            bool valid = model->instance_number != -1 ||
                         (model->vertices >= 0 && model->vertices <= size - int(model->num_vertices * sizeof(SVECTOR)));
            int pos = model->poly_block;
            for (int poly = 0; valid && poly < model->num_polys; ++poly) {
                valid = pos >= 0 && pos < size;
                if (valid) {
                    int stride = PolySizes[block[pos] & 31];
                    valid = stride > 0 && stride <= size - pos;
                    pos += stride;
                }
            }
            if (valid && model->instance_number == -1 && model->collision_block) {
                const int offset = model->collision_block;
                if (offset < 0 || offset > size - int(sizeof(int))) valid = false;
                else {
                    int count;
                    memcpy(&count, block + offset, sizeof(count));
                    valid = unsigned(count) <= unsigned(size - offset - sizeof(int)) / sizeof(COLLISION_PACKET);
                }
            }
            if (valid)
                models[ids[i + 1]] = model;
        }
        block += size;
    }
}

// On gently banked bends the two diagonals of the asphalt quad can differ
// by centimetres in height. The upper crease cuts through straight paint strips.
bool useLowerRoadDiagonal(const SVECTOR* verts, const unsigned char (&ids)[4]) {
    const auto& a = verts[ids[0]];
    const auto& b = verts[ids[1]];
    const auto& c = verts[ids[2]];
    const auto& d = verts[ids[3]];
    const float ux = c.vx-a.vx, uz = c.vz-a.vz, vx = d.vx-b.vx, vz = d.vz-b.vz;
    const float bx = b.vx-a.vx, bz = b.vz-a.vz, det = ux*vz-uz*vx;
    if (det == 0.f) return false;
    const float t = (bx*vz-bz*vx)/det, s = (bx*uz-bz*ux)/det;
    if (t <= 0 || t >= 1 || s <= 0 || s >= 1) return false;
    const float drop = (a.vy + t*(c.vy-a.vy)) - (b.vy + s*(d.vy-b.vy));
    return drop > .5f && drop <= 16.f; // render Y points down, 16 units = 6.25 cm
}

struct RoadBed {
    int spanX{}, spanZ{}, trimY{};
    RoadPlane plane;
};

RoadBed measureRoadBed(const SVECTOR* vertices, int count, const unsigned char (&ids)[4]) {
    const int hx = std::abs(int(vertices[ids[0]].vx)), hz = std::abs(int(vertices[ids[0]].vz));
    const int half = roadStep() / 2;
    if (std::abs(hx - half) > 32 || std::abs(hz - half) > 32) return {};
    int y[4]{};
    unsigned corners = 0;
    for (int id : ids) {
        const auto& v = vertices[id];
        if (std::abs(int(v.vx)) != hx || std::abs(int(v.vz)) != hz) return {};
        int corner = (v.vx > 0) + 2 * (v.vz > 0);
        y[corner] = v.vy;
        corners |= 1u << corner;
    }
    if (corners != 15 || y[0] + y[3] != y[1] + y[2]) return {};
    const int dx = y[1] - y[0], dz = y[2] - y[0];
    if (dx && dz) return {};
    const int center = (y[0] + y[3]) / 2;
    // The straight Driver 2 grades rise 128 or 256 units per tile. The disc
    // extends both ends slightly past those heights as well as past the grid.
    const int delta = dx ? dx : dz;
    const int rise = std::abs(delta) < 192 ? 64 : 128;
    if (delta % 2 || (delta && std::abs(std::abs(delta) - 2 * rise) > 16)) return {};
    const int halfRise = delta ? (delta > 0 ? rise : -rise) : 0;
    for (int i = 0; i < count; ++i) {
        const auto& v = vertices[i];
        if (std::abs(int(v.vx)) > hx || std::abs(int(v.vz)) > hz) return {};
        const float bedY = center + dx * v.vx / (2.f * hx) + dz * v.vz / (2.f * hz);
        if (std::abs(v.vy - bedY) > 8) return {};
    }
    return {hx, hz, halfRise - delta / 2, {center, dx ? halfRise : 0, dz ? halfRise : 0}};
}

// Driver 1 lays its ground on a 1500-unit grid, but each face that meets a
// grid line reaches 5 to 45 units past it. Pavement strips and grass verges
// cover only part of their square, and car park slabs also carry a ceiling,
// so every face records where it crosses each side. A vertex farther away than an int8 offset can
// move it, an upright face wholly past the line or a face that climbs across
// it leaves that side as the disc made it.
constexpr int maxOverhang = 64;
int sideAcross(const SVECTOR& v, int side) {
    return side == 0 ? v.vx : side == 1 ? -v.vz : side == 2 ? -v.vx : v.vz;
}
int sideAlong(const SVECTOR& v, int side) { return side & 1 ? v.vx : v.vz; }

void addOverhang(MapModel& model, const SVECTOR* const* face, int count) {
    const int half = roadStep() / 2;
    const auto& a = *face[0];
    const auto& b = *face[1];
    const auto& c = *face[2];
    const double ux = b.vx - a.vx, uz = b.vz - a.vz, vx = c.vx - a.vx, vz = c.vz - a.vz;
    const double det = ux * vz - uz * vx;
    // An upright face has no XZ footprint. Otherwise its height over the
    // footprint is y = a.vy + gx * (x - a.vx) + gz * (z - a.vz).
    const bool upright = std::abs(det) < 1024;
    const double uy = b.vy - a.vy, vy = c.vy - a.vy;
    const double gx = upright ? 0 : (uy * vz - uz * vy) / det, gz = upright ? 0 : (ux * vy - uy * vx) / det;
    for (int side = 0; side < 4; ++side) {
        int outer = INT_MIN, inner = INT_MAX;
        for (int k = 0; k < count; ++k) {
            outer = std::max(outer, sideAcross(*face[k], side));
            inner = std::min(inner, sideAcross(*face[k], side));
        }
        if (outer <= half) continue;
        // A kerb that runs across the line only shortens; one along it would move onto the line.
        const double climb = side == 0 ? gx : side == 1 ? -gz : side == 2 ? -gx : gz;
        if (outer > half + maxOverhang || (upright && inner > half) || std::abs(climb) * (outer - half) > 2) {
            model.closedSides |= 1u << side;
            continue;
        }
        if (upright) continue;
        // The stretch of the line under the face: vertices past it and edge crossings.
        int from = INT_MAX, to = INT_MIN;
        for (int k = 0; k < count; ++k) {
            const auto& p = *face[k];
            const auto& q = *face[(k + 1) % count];
            const int ap = sideAcross(p, side) - half, aq = sideAcross(q, side) - half;
            int at[2], n = 0;
            if (ap >= 0) at[n++] = sideAlong(p, side);
            if ((ap < 0) != (aq < 0))
                at[n++] = int(std::lround(sideAlong(p, side) + double(ap) / (ap - aq) * (sideAlong(q, side) - sideAlong(p, side))));
            for (int j = 0; j < n; ++j) {
                from = std::min(from, at[j]);
                to = std::max(to, at[j]);
            }
        }
        if (to <= from) continue;
        auto height = [&](int along) {
            const double x = side & 1 ? along : (side == 0 ? half : -half);
            const double z = side & 1 ? (side == 1 ? -half : half) : along;
            return int(std::lround(a.vy + gx * (x - a.vx) + gz * (z - a.vz)));
        };
        model.overhang[side].push_back({from, to, height(from), height(to)});
    }
}

// Moves a vertex past a grid line back onto it; the shader applies the offset
// only on the sides whose neighbour continues the same surface.
void setGridOffset(CityVertex& v) {
    const int half = roadStep() / 2;
    auto offset = [half](int c) {
        const int d = c > half ? half - c : c < -half ? -half - c : 0;
        return int8_t(std::clamp(d, -maxOverhang, maxOverhang));
    };
    v.roadEdgeX = offset(v.x);
    v.roadEdgeZ = offset(v.z);
}

void buildModel(int type, const ModelTable& models, const PageTable& pages, std::vector<CityVertex>& output) {
    const auto* mesh = models[type];
    const int parent = mesh->instance_number;
    if (parent >= num_models_in_pack || parent < -1)
        return;
    const int owner = Driver1::geometryOwner(type, num_models_in_pack,
        [&](int id) { return models[id] == &dummyModel ? nullptr : models[id]; });
    if (owner < 0) return;
    const MODEL* geometry = models[owner];
    const auto* vertices = GET_RELOC_MODEL_DATA(SVECTOR, geometry, vertices);
    if (!geometry->num_vertices || !mesh->num_polys)
        return;
    const auto heights = std::minmax_element(vertices, vertices + geometry->num_vertices,
                                             [](const SVECTOR& a, const SVECTOR& b) { return a.vy < b.vy; });
    auto& result = modelsInfo[type];
    const bool sprite = mesh->shape_flags & SHAPE_FLAG_SPRITE;
    result.sprite = sprite;
    if (IsDriver1City(GameLevel)) Driver1::registerFixture(type, mesh, geometry);
    const bool tile = (mesh->shape_flags & (SHAPE_FLAG_TILE | SHAPE_FLAG_WATER | SHAPE_FLAG_ROAD)) ||
                      (mesh->flags2 & (MODEL_FLAG_PATH | MODEL_FLAG_GRASS));
    const bool grass = (mesh->shape_flags & SHAPE_FLAG_WATER) || (mesh->flags2 & MODEL_FLAG_GRASS);
    result.radius = std::max<int>(mesh->bounding_sphere, 0);
    result.top = heights.first->vy;
    result.bottom = heights.second->vy;
    result.facade = !tile && !sprite && result.radius >= 128 &&
                    !(mesh->flags2 & (MODEL_FLAG_TREE | MODEL_FLAG_ANIMOBJ | MODEL_FLAG_SMASHABLE | MODEL_FLAG_LAMP |
                                      MODEL_FLAG_BARRIER | MODEL_FLAG_MEDIAN));
    int horizontalRadius = 0;
    bool spansX = false, spansZ = false;
    for (int i = 0; i < geometry->num_vertices; ++i) {
        const auto& v = vertices[i];
        spansX |= v.vx != vertices[0].vx;
        spansZ |= v.vz != vertices[0].vz;
        horizontalRadius = std::max(horizontalRadius, int(std::hypot(float(v.vx), float(v.vz))) + 1);
        if (result.facade && (result.bottom - result.top < 256 || v.vy <= std::max(result.top, result.bottom - 512)))
            result.joints.push_back(v);
    }
    result.radius = std::max(result.radius, horizontalRadius);
    const int height = result.bottom - result.top;
    // Slender single-plane facade sections belong to their building.
    result.pole = !sprite && !tile && ((mesh->flags2 & MODEL_FLAG_LAMP) ||
                  (spansX && spansZ && height >= 360 && height <= 3600 && horizontalRadius < 800 && height > 2*horizontalRadius));
    auto& batch = meshes[type];
    batch.tree = QuestTreeSprite(mesh);
    // Low trackside rocks, cones and barriers also cast onto the open dirt.
    result.castsLocalShadow = batch.tree || result.pole || (GameLevel == CITY_TRAIN && !tile && height > 0);
    if (batch.tree) {
        // Enclose the widest crossed crown, maximum lean and wind deflection.
        result.radius = std::max(result.radius, int(std::ceil(1.25f * horizontalRadius + .09f * height)));
        result.top -= int(std::ceil(.15f * height));
    }
    batch.first = output.size();
    // The close pass may share an atlas mesh only if every face and material is available.
    bool ground = tile && !sprite && !(mesh->shape_flags & SHAPE_FLAG_WATER) &&
                  !(mesh->flags2 & (MODEL_FLAG_ANIMOBJ | MODEL_FLAG_SMASHABLE));
    auto poly = GET_RELOC_MODEL_DATA(unsigned char, mesh, poly_block);
    // TileNxN reads the first face implicitly, then three bits per remaining face.
    uint32_t tileTypes = 0;
    if (ground && mesh->num_polys > 1 && mesh->poly_block >= int(sizeof(MODEL) + 4) &&
        (parent >= 0 || mesh->vertices >= int(sizeof(MODEL) + 4))) {
        memcpy(&tileTypes, mesh + 1, sizeof(tileTypes));
        tileTypes >>= 2;
    }
    RoadBed bed;
    bool hasRoadOverlay = false;
    auto types = tileTypes;
    for (int face = 1; face < mesh->num_polys && types; ++face, types >>= 3)
        hasRoadOverlay |= (types & 7) == 3;
    for (int i = 0; i < mesh->num_polys; ++i) {
        const int tileType = i ? tileTypes & 7 : 0;
        if (i) tileTypes >>= 3;
        const int kind = poly[0] & 31;
        const int size = PolySizes[kind];
        if (size == 0)
            break;
        const auto* data = reinterpret_cast<const PL_POLYFT4*>(poly);
        poly += size;
        // Floors and decks can shelter a lower street as well. The flat-colour
        // triangle stores its three indices at byte one, textured faces at four.
        const bool flat = kind == 8 || kind == 9 || kind == 17;
        const bool textured = (kind | 1) == 11 || (kind | 1) == 21 || (kind | 1) == 23;
        if ((result.facade || tile) && !sprite && !(mesh->shape_flags & SHAPE_FLAG_WATER) &&
            (!tile || tileType != 3) && (flat || (textured && !QuestWaterMaterial(data->texture_set, data->texture_id)))) {
            const auto* ids = poly - size + (kind == 8 ? 1 : 4);
            const bool quad = kind & 1;
            if (*std::max_element(ids, ids + (quad ? 4 : 3)) < geometry->num_vertices) {
                auto addFace = [&](int a, int b, int c) {
                    RainFace f{vertices[ids[a]], vertices[ids[b]], vertices[ids[c]]};
                    const int64_t area = int64_t(f[1].vx-f[0].vx)*(f[2].vz-f[0].vz) -
                                         int64_t(f[1].vz-f[0].vz)*(f[2].vx-f[0].vx);
                    if (std::abs(area) >= 1024) result.rainFaces.push_back(f);
                };
                addFace(0, 1, quad ? 3 : 2);
                if (quad) addFace(1, 2, 3);
            }
        }
        // Driver 1 stores each breakable window as a set of separate flat-colour
        // shards. Their placeholder RGB is replaced by glass in the transparent pass.
        if ((kind == 8 || kind == 9) && IsDriver1City(GameLevel) &&
            (mesh->shape_flags & SHAPE_FLAG_TRANS) && (mesh->flags2 & MODEL_FLAG_SMASHABLE)) {
            const int corners = kind == 8 ? 3 : 4;
            const auto* ids = poly - size + (kind == 8 ? 1 : 4);
            if (*std::max_element(ids, ids + corners) < geometry->num_vertices) {
                auto& pane = result.glass.emplace_back();
                for (int j = 0; j < 4; ++j) pane[j] = vertices[ids[std::min(j, corners - 1)]];
            }
            continue;
        }
        if (kind == 17 && ground && IsDriver1City(GameLevel)) {
            const auto* face = poly - size;
            const auto* ids = face + 4;
            if (*std::max_element(ids, ids + 4) >= geometry->num_vertices) {
                ground = false;
                continue;
            }
            const SVECTOR* corners[] = {&vertices[ids[0]], &vertices[ids[1]], &vertices[ids[2]], &vertices[ids[3]]};
            addOverhang(result, corners, 4);
            for (int corner : {0, 1, 3, 1, 2, 3}) {
                const auto& v = vertices[ids[corner]];
                output.push_back({v.vx, v.vy, v.vz, face[8], face[9], cityUntextured, face[10],
                                  uint8_t(cityRoadPaint | cityRoadOverlay)});
                setGridOffset(output.back());
            }
            continue;
        }
        if ((kind | 1) != 11 && (kind | 1) != 21 && (kind | 1) != 23)
            continue;
        if (data->texture_set >= 128 || data->texture_id >= TEXTURE_PALETTES_PER_PAGE)
            continue;
        if (data->texture_set == seawallPage && data->texture_id == seawallPalette)
            result.seawall = true;
        const auto* uv = (kind | 1) == 23 ? &reinterpret_cast<const POLYGT4*>(data)->uv0 : &data->uv0;
        unsigned char ids[4] = {data->v0, data->v1, data->v2, (kind & 1) ? data->v3 : data->v2};
        if (*std::max_element(ids, ids + 4) >= geometry->num_vertices)
            continue;
        if (i == 0 && ground && (kind & 1) && !IsDriver1City(GameLevel) &&
            (mesh->shape_flags & SHAPE_FLAG_ROAD) && !grass) {
            bed = measureRoadBed(vertices, geometry->num_vertices, ids);
            result.road = bed.plane;
        }
        // Keep only upright, rectangular facade panels tall enough to hide a car.
        if (result.facade && (kind & 1)) {
            const auto& a = vertices[ids[0]];
            for (int k = 1; k < 4; ++k) {
                const auto& b = vertices[ids[k]];
                if (a.vx != b.vx || a.vz != b.vz)
                    continue;
                const auto& c = vertices[ids[k == 1 ? 2 : 1]];
                const auto& d = vertices[ids[k == 3 ? 2 : 3]];
                const float top = std::max(std::min(a.vy, b.vy), std::min(c.vy, d.vy));
                const float bottom = std::min(std::max(a.vy, b.vy), std::max(c.vy, d.vy));
                if (c.vx == d.vx && c.vz == d.vz && bottom - top > 450 &&
                    std::hypot(float(c.vx - a.vx), float(c.vz - a.vz)) > 700)
                    result.walls.push_back({float(a.vx), float(a.vz), float(c.vx), float(c.vz), top, bottom});
                break;
            }
        }
        if (ground) {
            const int page = data->texture_set;
            ground = page < tpage_amount && (pages[page] || tpageloaded[page] || (nperms && tpageslots[0] == page)) &&
                     !QuestWaterMaterial(page, data->texture_id);
        }
        unsigned int indices;
        memcpy(&indices, ids, sizeof(indices));
        int shade = cityAmbient;
        if (QuestWaterMaterial(data->texture_set, data->texture_id))
            shade = cityWater;
        else if (sprite) {
            const bool lit = litSprites[type >> 5] & (1u << (type & 31));
            shade = lit ? cityLitSprite : cityFoliage;
            if (batch.tree)
                shade = i == 0 ? (lit ? cityLitTree : cityTree) : (lit ? cityLitTrunk : cityTrunk);
        }
        else if (data->texture_set == kerbPage && data->texture_id == kerbPalette && height <= 250)
            shade = cityRoad; // Miami uses the same concrete on road tiles and free-standing median sections.
        else if (tile)
            shade = grass && !QuestBeachSandMaterial(data->texture_set, data->texture_id) ? cityGrass : cityRoad;
        else if ((kind | 1) != 21)
            shade = normalIndex(vertices, indices) & 31;
        if (shade == cityRoad && tileType == 3)
            shade |= cityRoadOverlay;
        if (kind == 10 && data->texture_set == flagPage && data->texture_id == flagPalette) {
            result.windDeformed = true;
            // AMFLAG hangs from a sloping shop pole. Its two faces have different
            // UV seams, so use distance from the pole in model space on both sides.
            const auto poles = std::minmax_element(vertices, vertices + geometry->num_vertices,
                                                   [](const SVECTOR& a, const SVECTOR& b) { return a.vx < b.vx; });
            const auto& l = *poles.first;
            const auto& r = *poles.second;
            constexpr int divisions = 4;
            auto vertex = [&](int j, int k) {
                const int w[] = {divisions - j - k, j, k};
                float x = 0, y = 0, z = 0, u = 0, v = 0;
                for (int c = 0; c < 3; ++c) {
                    const float f = w[c] / float(divisions);
                    const auto& p = vertices[ids[c]];
                    x += f * p.vx;
                    y += f * p.vy;
                    z += f * p.vz;
                    u += f * uv[c].u;
                    v += f * uv[c].v;
                }
                const float poleY = l.vy + (r.vy - l.vy) * (x - l.vx) / std::max(1, int(r.vx - l.vx));
                const float weight = std::clamp((y - poleY - 36.f) / 340.f, 0.f, 1.f);
                return CityVertex{short(std::lround(x)),
                                  short(std::lround(y)),
                                  short(std::lround(z)),
                                  uint8_t(std::lround(u)),
                                  uint8_t(std::lround(v)),
                                  data->texture_set,
                                  data->texture_id,
                                  cityFlag,
                                  uint8_t(std::lround(255 * weight))};
            };
            for (int j = 0; j < divisions; ++j)
                for (int k = 0; k < divisions - j; ++k) {
                    auto a = vertex(j, k), b = vertex(j + 1, k), c = vertex(j, k + 1);
                    output.insert(output.end(), {a, b, c});
                    if (j + k + 1 < divisions)
                        output.insert(output.end(), {b, vertex(j + 1, k + 1), c});
                }
            continue;
        }
        if ((kind & 1) && data->texture_set == wirePage && data->texture_id == wirePalette) {
            result.windDeformed = true;
            // Rio's panels share the two outer anchors of the model. Havana has
            // a short cable attached to a larger traffic-light assembly.
            const int start = std::abs(vertices[ids[1]].vx - vertices[ids[0]].vx) <
                              std::abs(vertices[ids[2]].vx - vertices[ids[1]].vx) ? 1 : 0;
            const int a = start, b = (a + 1) % 4, c = (a + 2) % 4, d = (a + 3) % 4;
            short left = vertices[ids[a]].vx, right = left;
            auto extend = [&](short x) { left = std::min(left, x); right = std::max(right, x); };
            if (GameLevel == 3) {
                for (int j = 0; j < geometry->num_vertices; ++j) extend(vertices[j].vx);
            } else {
                for (int id : ids) extend(vertices[id].vx);
            }
            auto interpolate = [&](int from, int to, float t) {
                const auto& p = vertices[ids[from]];
                const auto& q = vertices[ids[to]];
                auto mix = [t](int x, int y) { return std::lround(x + (y - x) * t); };
                const short x = mix(p.vx, q.vx);
                const float u = float(x - left) / std::max(1, right - left);
                const float weight = 4.f * u * (1.f - u) * std::min(255.f, (right - left) * .16f);
                return CityVertex{x, short(mix(p.vy, q.vy)), short(mix(p.vz, q.vz)),
                                  uint8_t(mix(uv[from].u, uv[to].u)), uint8_t(mix(uv[from].v, uv[to].v)),
                                  data->texture_set, data->texture_id, uint8_t(shade), uint8_t(weight)};
            };
            for (int segment = 0; segment < 4; ++segment) {
                const float t = segment * .25f;
                auto p = interpolate(a, b, t), q = interpolate(a, b, t + .25f);
                auto r = interpolate(d, c, t + .25f), s = interpolate(d, c, t);
                output.insert(output.end(), {p, q, s, q, r, s});
            }
            continue;
        }
        constexpr int original[] = {0, 1, 3, 1, 2, 3}, lower[] = {0, 1, 2, 0, 2, 3};
        const int* corners = i == 0 && (kind & 1) && shade == cityRoad && hasRoadOverlay &&
                             useLowerRoadDiagonal(vertices, ids) ? lower : original;
        const int count = kind & 1 ? 6 : 3;
        const bool gridGround = ground && IsDriver1City(GameLevel);
        if (gridGround) {
            const SVECTOR* face[] = {&vertices[ids[0]], &vertices[ids[1]], &vertices[ids[2]], &vertices[ids[3]]};
            addOverhang(result, face, kind & 1 ? 4 : 3);
        }
        for (int n = 0; n < count; n++) {
            int j = corners[n];
            auto v = batch.tree ? QuestTreeVertex(vertices[ids[j]], i, j) : vertices[ids[j]];
            if (batch.tree) v.vy -= result.bottom; // Relative to this mesh's root, including raised planters.
            const auto& t = uv[j == 3 && !(kind & 1) ? 2 : j];
            output.push_back({v.vx, v.vy, v.vz, t.u, t.v, data->texture_set, data->texture_id, uint8_t(shade)});
            if (bed.spanX) {
                auto& corner = output.back();
                const double x = double(v.vx) / bed.spanX, z = double(v.vz) / bed.spanZ;
                corner.roadEdgeX = std::lround(x * (roadStep()/2 - bed.spanX));
                corner.roadEdgeZ = std::lround(z * (roadStep()/2 - bed.spanZ));
                corner.roadEdgeY = std::lround((bed.plane.riseX ? x : z) * bed.trimY);
            } else if (gridGround) {
                setGridOffset(output.back());
            }
        }
    }
    batch.count = int(output.size()) - batch.first;
    result.waterTile = tile && batch.count == mesh->num_polys * 6 &&
                       std::all_of(output.begin() + batch.first, output.end(),
                                   [](const CityVertex& v) { return v.shade == cityWater; });
    if (ground && batch.count == mesh->num_polys * 6)
        result.groundModel = type;
    if (batch.tree) {
        const int singleSheet = batch.count;
        for (int panel : questTreePanels) {
            if (panel == 0) continue;
            const auto& axis = matrixtable[panel].m[0];
            for (int j = 0; j < singleSheet; ++j) {
                auto v = output[batch.first + j];
                const int x = v.x, z = v.z;
                v.x = FIXED(x * axis[0] + z * axis[2]);
                v.z = FIXED(z * axis[0] - x * axis[2]);
                output.push_back(v);
            }
        }
        batch.count = int(output.size()) - batch.first;
    }
}

bool usesAlternateFacade(const CELL_OBJECT& object) {
    // Select a repeatable second treatment for the two identical sushi-shop models.
    return modelsInfo[object.type].alternate >= 0 && ((unsigned(object.pos.vx) ^ unsigned(object.pos.vz)) & 1024) == 0;
}

int facadeRenderModel(const CELL_OBJECT& object) {
    const auto& model = modelsInfo[object.type];
    if (model.detailed < 0 || !QuestFacadeDetailsEnabled()) return object.type;
    if (usesAlternateFacade(object))
        return model.alternate;
    return model.detailed;
}

bool isFacadeSection(const CELL_OBJECT& object) {
    const auto& model = modelsInfo[object.type];
    return model.facade && (model.bottom - model.top >= 1024 || model.top <= -512 || object.pos.vy + model.top <= -512);
}

void indexRainSurface(const CELL_OBJECT& object) {
    const auto& model = modelsInfo[object.type];
    if (model.rainFaces.empty()) return;
    const int width = chunkSide * MAP_CELL_SIZE;
    const int x = object.pos.vx + units_across_halved, z = object.pos.vz + units_down_halved;
    for (int cz = std::max(0, (z-model.radius)/width); cz <= std::min(chunksDown-1, (z+model.radius)/width); ++cz)
        for (int cx = std::max(0, (x-model.radius)/width); cx <= std::min(chunksAcross-1, (x+model.radius)/width); ++cx)
            chunks[cz*chunksAcross+cx].rainSurfaces.push_back(object);
}

void indexWalls(const CELL_OBJECT& object) {
    const float c = RCOS(object.yang * 64) / float(ONE), s = RSIN(object.yang * 64) / float(ONE);
    const int width = chunkSide * MAP_CELL_SIZE;
    for (const Wall& v : modelsInfo[object.type].walls) {
        Wall w{object.pos.vx + c * v.x + s * v.z,
               object.pos.vz - s * v.x + c * v.z,
               object.pos.vx + c * v.endX + s * v.endZ,
               object.pos.vz - s * v.endX + c * v.endZ,
               object.pos.vy + v.top,
               object.pos.vy + v.bottom};
        const int left = (std::min(w.x, w.endX) + units_across_halved) / width;
        const int right = (std::max(w.x, w.endX) + units_across_halved) / width;
        const int top = (std::min(w.z, w.endZ) + units_down_halved) / width;
        const int bottom = (std::max(w.z, w.endZ) + units_down_halved) / width;
        for (int z = std::max(0, top); z <= std::min(chunksDown - 1, bottom); ++z)
            for (int x = std::max(0, left); x <= std::min(chunksAcross - 1, right); ++x) {
                auto &chunk = chunks[z * chunksAcross + x];
                chunk.walls.push_back(w);
                chunk.roofY = std::min(chunk.roofY, w.top);
            }
    }
}

void projectCaster(ShadowCaster& caster) {
    const auto& p = caster.item.object.pos;
    const auto& model = modelsInfo[caster.item.object.type];
    const float halfHeight = .5f*(model.bottom - model.top);
    const float y = p.vy + .5f*(model.bottom + model.top);
    caster.x = p.vx - y*sunProjection.slopeX;
    caster.z = p.vz - y*sunProjection.slopeZ;
    caster.extentX = model.radius + halfHeight*std::abs(sunProjection.slopeX);
    caster.extentZ = model.radius + halfHeight*std::abs(sunProjection.slopeZ);
}

void indexCaster(const Placement& item, XZPAIR groupCenter, int groupExtent) {
    shadowCasters.push_back({item, 0, 0, 0, 0, groupCenter, groupExtent});
    projectCaster(shadowCasters.back());
}

void indexRegion(int id, std::vector<bool>& seenStraddlers, std::vector<Placement>& sections,
                 std::vector<VECTOR_NOPAD>& dividerPosts) {
    if (spoolinfo_offsets[id] == 0xffff)
        return;
    const auto* info = reinterpret_cast<const Spool*>(RegionSpoolInfo + spoolinfo_offsets[id]);
    const int ptrSize = info->cell_data_size[1], listSize = info->cell_data_size[0], objSize = info->cell_data_size[2];
    const char* ptr = sectors(info->offset, ptrSize + listSize + objSize);
    if (!ptr || !ptrSize || !listSize)
        return;
    const auto* entries = reinterpret_cast<const CELL_DATA*>(ptr + ptrSize * CDSECTOR_SIZE);
    const auto* objects =
        reinterpret_cast<const PACKED_CELL_OBJECT*>(entries + listSize * CDSECTOR_SIZE / sizeof(CELL_DATA));
    const int rx = id % regions_across, rz = id / regions_across;
    const int slot = (rx & 1) + 2 * (rz & 1);
    const int base = num_straddlers + cell_objects_add[slot];
    const int count = objSize * CDSECTOR_SIZE / sizeof(*objects);
    std::vector<bool> seen(count);
    unsigned short pointers[regionSide * regionSide];
    if (!UnpackCellPointers(pointers, 0, ptr, ptrSize * CDSECTOR_SIZE))
        return;
    for (int cell = 0; cell < regionSide * regionSide; ++cell) {
        const XZPAIR near{((rx * regionSide + cell % regionSide) - cells_across / 2) * MAP_CELL_SIZE,
                          ((rz * regionSide + cell / regionSide) - cells_down / 2) * MAP_CELL_SIZE};
        int bridge = -1;
        for (int n = pointers[cell]; n < int(listSize * CDSECTOR_SIZE / sizeof(*entries)); ++n) {
            const int entry = entries[n].num;
            if (entry & 0x4000) {
                if (GameLevel != 0 || (entry & 0x8000))
                    break;
                bridge = entry & 0x3fff;
                continue;
            }
            if (bridge >= 16) {
                if (entry & 0x8000)
                    break;
                continue;
            }
            const int index = entry & 0x3fff;
            const bool shared = index < num_straddlers;
            const int local = shared ? index : index - base;
            auto& visited = shared ? seenStraddlers : seen;
            if (local >= 0 && local < int(visited.size()) && !visited[local]) {
                visited[local] = true;
                const auto* packed = shared ? cell_objects + index : objects + local;
                if (IsOpenGarageDoor(*packed, near)) {
                    if (entry & 0x8000) break;
                    continue;
                }
                CELL_OBJECT object{};
                QuickUnpackCellObject(packed, &near, &object);
                if (bridge < 0 && object.type == Driver1::dividerPostModel(GameLevel)) {
                    int normal[3], height;
                    if (!Driver1::groundContact(object.pos.vx, object.pos.vz, normal, height) ||
                        std::abs(object.pos.vy + height) < 375)
                        dividerPosts.push_back(object.pos);
                }
                if (bridge < 0 && object.type < MAX_MODEL_SLOTS) {
                    QuestIndexStreetLamps(object, id, index);
                    indexRainSurface(object);
                }
                if (object.type < MAX_MODEL_SLOTS && (meshes[object.type].count || !modelsInfo[object.type].glass.empty())) {
                    Placement item{object, id, index, bridge};
                    if (meshes[object.type].tree) item.treeStyle = QuestTreeStyle(object);
                    if (bridge < 0 && isFacadeSection(object))
                        indexWalls(object);
                    const auto& model = modelsInfo[object.type];
                    if (bridge < 0 && isFacadeSection(object))
                        sections.push_back(item);
                    else if (auto* chunk = chunkAt(object.pos.vx, object.pos.vz)) {
                        if (bridge < 0 && model.castsLocalShadow)
                            indexCaster(item, {}, -1);
                        chunk->coastal |= model.waterTile || model.seawall;
                        chunk->objects.push_back(item);
                    }
                }
            }
            if (entry & 0x8000)
                break;
        }
    }
}

// The city maps have no building IDs. Match coincident upper facade and roof
// vertices across placements, including across streaming-region boundaries.
void groupFacades(const std::vector<Placement>& sections) {
    struct Bounds {
        int x0, z0, x1, z1;
    };
    std::vector<int> parents(sections.size());
    std::vector<Bounds> bounds;
    std::vector<std::array<int, 4>> joints;
    for (int i = 0; i < int(sections.size()); ++i) {
        const auto& obj = sections[i].object;
        const auto& p = obj.pos;
        parents[i] = i;
        bounds.push_back({p.vx, p.vz, p.vx, p.vz});
        const auto& m = matrixtable[obj.yang].m;
        for (const auto& v : modelsInfo[obj.type].joints) {
            const int x = p.vx + FIXED(m[0][0] * v.vx + m[0][2] * v.vz);
            const int z = p.vz + FIXED(m[2][0] * v.vx + m[2][2] * v.vz);
            // Neighbouring meshes leave small rounding gaps in the disc data.
            joints.push_back({(x + 16) >> 5, (p.vy + v.vy + 16) >> 5, (z + 16) >> 5, i});
        }
    }
    auto root = [&](int i) {
        while (parents[i] != i) {
            parents[i] = parents[parents[i]];
            i = parents[i];
        }
        return i;
    };
    std::sort(joints.begin(), joints.end());
    for (size_t j = 1; j < joints.size(); ++j) {
        const auto& a = joints[j - 1];
        const auto& b = joints[j];
        if (a[3] == b[3] || !std::equal(a.begin(), a.begin() + 3, b.begin()))
            continue;
        int i = root(a[3]), k = root(b[3]);
        if (i == k)
            continue;
        Bounds joined{std::min(bounds[i].x0, bounds[k].x0), std::min(bounds[i].z0, bounds[k].z0),
                      std::max(bounds[i].x1, bounds[k].x1), std::max(bounds[i].z1, bounds[k].z1)};
        // Also used for uninterrupted rows of attached buildings and rail
        // viaducts. Don't let a shared seam pull a whole district into view.
        if (std::max(joined.x1 - joined.x0, joined.z1 - joined.z0) > 12 * MAP_CELL_SIZE)
            continue;
        parents[k] = i;
        bounds[i] = joined;
    }
    std::vector<FacadeGroup> groups(sections.size());
    for (int i = 0; i < int(sections.size()); ++i)
        groups[root(i)].sections.push_back(sections[i]);
    for (size_t i = 0; i < groups.size(); ++i) {
        if (groups[i].sections.empty())
            continue;
        const auto& box = bounds[i];
        XZPAIR c{(box.x0 + box.x1) / 2, (box.z0 + box.z1) / 2};
        if (auto* chunk = chunkAt(c.x, c.z)) {
            auto& group = groups[i];
            group.center = c;
            for (const auto& item : group.sections) {
                const auto& p = item.object.pos;
                group.extent = std::max(group.extent, int(std::hypot(float(p.vx - c.x), float(p.vz - c.z))) +
                                                          modelsInfo[item.object.type].radius + 1);
            }
            for (const auto& item : group.sections)
                indexCaster(item, group.center, group.extent);
            chunk->facades.push_back(std::move(group));
        }
    }
}

// Find the shaft at cable height. Some lamps have an off-centre foot or a
// long overhanging light, so neither the model origin nor its tip is a socket.
VECTOR_NOPAD wireSocket(int type, const std::vector<CityVertex>& vertices) {
    const auto& model = modelsInfo[type];
    const auto& mesh = meshes[type];
    if (!mesh.count) return {};
    const int y = model.top + (model.bottom - model.top) / 5;
    // Billboard lamps rotate around the vertical axis through their placement.
    if (model.sprite) return {0, y, 0};
    int xmin = SHRT_MAX, xmax = SHRT_MIN, zmin = SHRT_MAX, zmax = SHRT_MIN;
    for (int i = mesh.first; i < mesh.first + mesh.count; ++i) {
        const auto& v = vertices[i];
        if (v.y < model.bottom - 32) continue;
        xmin = std::min(xmin, int(v.x)); xmax = std::max(xmax, int(v.x));
        zmin = std::min(zmin, int(v.z)); zmax = std::max(zmax, int(v.z));
    }
    const int x = (xmin+xmax)/2, z = (zmin+zmax)/2;
    VECTOR_NOPAD socket{};
    int64_t best = INT64_MAX;
    for (int i = mesh.first; i < mesh.first + mesh.count; i += 3) {
        for (int k = 0; k < 3; ++k) {
            const auto& a = vertices[i+k];
            const auto& b = vertices[i+(k+1)%3];
            if ((a.y < y) == (b.y < y)) continue;
            const float t = float(y-a.y)/(b.y-a.y);
            const int px = std::lround(a.x + t*(b.x-a.x)), pz = std::lround(a.z + t*(b.z-a.z));
            const int64_t dx = px - x, dz = pz - z;
            const int64_t distance = dx*dx + dz*dz;
            if (distance < best) {
                best = distance;
                socket = {px, y, pz};
            }
        }
    }
    return socket;
}

VECTOR_NOPAD wirePoint(const CELL_OBJECT& object, const VECTOR_NOPAD& local) {
    const auto& m = matrixtable[object.yang & 63].m;
    return {object.pos.vx + FIXED(m[0][0]*local.vx + m[0][2]*local.vz), object.pos.vy + local.vy,
            object.pos.vz + FIXED(m[2][0]*local.vx + m[2][2]*local.vz)};
}

// The original Havana and Rio cable faces run along local X. Test overlap
// along the proposed run as well as its height, so crossings can coexist.
bool followsOriginalWire(const WireLine& run, const WireLine& original) {
    const float dx = run.b.vx-run.a.vx, dz = run.b.vz-run.a.vz;
    const float ox = original.b.vx-original.a.vx, oz = original.b.vz-original.a.vz;
    const float len2 = dx*dx + dz*dz;
    const float cross = dx*oz - dz*ox;
    if (cross*cross > .04f * len2 * (ox*ox+oz*oz)) return false;
    auto along = [&](const VECTOR_NOPAD& p) { return ((p.vx-run.a.vx)*dx + (p.vz-run.a.vz)*dz)/len2; };
    const float a = along(original.a), b = along(original.b);
    const float lo = std::max(0.f,std::min(a,b)), hi = std::min(1.f,std::max(a,b));
    if (lo >= hi) return false;
    const float t = (lo+hi)*.5f, u = (t-a)/(b-a);
    const float x = original.a.vx-run.a.vx + u*ox-t*dx;
    const float z = original.a.vz-run.a.vz + u*oz-t*dz;
    const float y = original.a.vy-run.a.vy + u*(original.b.vy-original.a.vy)-t*(run.b.vy-run.a.vy);
    return x*x+z*z < 300*300 && std::abs(y) < 384;
}

void indexStreetWires(const std::vector<Placement>& sections, const std::vector<CityVertex>& vertices) {
    if (GameLevel == CITY_TRAIN || GameLevel == CITY_GARAGE) return;
    const bool chicago = GameLevel == 0;
    const int signal = chicago ? QuestAnimatedModelIndex("TLIGHT01") : -1;
    std::vector<VECTOR_NOPAD> sockets(num_models_in_pack);
    if (chicago) {
        const int lamp = QuestAnimatedModelIndex("SLIGHT01");
        if (lamp >= 0) sockets[lamp].vy = -1096;
        if (signal >= 0) sockets[signal].vy = -816;
    } else {
        for (const char* name : {"SLIGHT00","SLIGHT01","SLIGHT02","SLIGHT03","SLIGHT1","SLIGHT2",
                                 "DLIGHT01","DLIGHT1","SLAMP1","SLAMP2","SLAMP3"}) {
            const int id = QuestAnimatedModelIndex(name);
            if (id >= 0) sockets[id] = wireSocket(id, vertices);
        }
    }
    int lampPage = -1, lampPalette = -1;
    if (GameLevel == CITY_NEWCASTLE) GetTEXINFName("LAMP", &lampPage, &lampPalette);
    std::vector<WireLine> localWires(num_models_in_pack);
    for (int id = 0; id < num_models_in_pack; ++id) {
        const auto& mesh = meshes[id];
        const auto& model = modelsInfo[id];
        if (!mesh.count) continue;
        // Newcastle's street lamp is unnamed; shorter signs also use LAMP.
        if (lampPage >= 0 && model.pole && model.bottom-model.top >= 1024 &&
            std::any_of(vertices.begin()+mesh.first, vertices.begin()+mesh.first+mesh.count,
                        [&](const CityVertex& v){ return v.page == lampPage && v.palette == lampPalette; }))
            sockets[id] = wireSocket(id, vertices);
        if (wirePage < 0 || !model.windDeformed) continue;
        auto& line = localWires[id];
        line.a.vx = INT_MAX; line.b.vx = INT_MIN;
        for (int i = mesh.first; i < mesh.first + mesh.count; ++i) {
            const auto& v = vertices[i];
            if (v.page != wirePage || v.palette != wirePalette) continue;
            if (v.x < line.a.vx) line.a = {v.x,v.y,v.z};
            if (v.x > line.b.vx) line.b = {v.x,v.y,v.z};
        }
    }
    struct Pole {
        const Placement* placement;
        VECTOR_NOPAD socket;
        int opposite = -1, next = -1;
    };
    std::vector<Pole> poles;
    std::vector<WireLine> originals;
    auto collect = [&](const Placement& item) {
        const auto& obj = item.object;
        if (item.bridge >= 0 || obj.type >= sockets.size()) return;
        const auto& socket = sockets[obj.type];
        if (socket.vy) poles.push_back({&item, wirePoint(obj, socket)});
        const auto& line = localWires[obj.type];
        if (line.a.vx < line.b.vx)
            originals.push_back({wirePoint(obj, line.a), wirePoint(obj, line.b)});
    };
    for (const auto& chunk : chunks)
        for (const auto& item : chunk.objects) collect(item);
    for (const auto& item : sections) collect(item);

    std::stable_sort(poles.begin(), poles.end(), [](const Pole& a, const Pole& b){ return a.socket.vx < b.socket.vx; });
    const int maxSpan = chicago ? 14400 : 16000;
    size_t first = 0;
    for (auto& pole : poles) {
        const auto& a = pole.placement->object;
        const auto& axis = matrixtable[a.yang].m[0];
        while (poles[first].socket.vx < pole.socket.vx-maxSpan) ++first;
        int crossDistance = INT_MAX, curbDistance = INT_MAX;
        for (int j = int(first); j < int(poles.size()); ++j) {
            const auto& b = poles[j].placement->object;
            const int dx = poles[j].socket.vx-pole.socket.vx, dz = poles[j].socket.vz-pole.socket.vz;
            if (dx > maxSpan) break;
            if (a.type != b.type || std::abs(dz) > maxSpan) continue;
            int across = FIXED(dx * axis[0] - dz * axis[2]);
            const int along = FIXED(dx * axis[2] + dz * axis[0]);
            // Allow curbside runs to follow San Francisco's grades.
            if (std::abs(b.pos.vy-a.pos.vy) > (chicago ? 100 : std::max(128, std::abs(along)/3))) continue;
            const int dist = dx*dx + dz*dz;
            if (a.type == signal) across = -across;
            if (chicago && ((a.yang+32)&63) == b.yang && across >= 1600 && across <= 6800 &&
                std::abs(along) <= 5500 && dist < crossDistance) {
                pole.opposite = j; crossDistance = dist;
            }
            if (a.type != signal && a.yang == b.yang && along >= 2200 && along <= maxSpan &&
                std::abs(across) <= (chicago ? 210 : 560) && dist < curbDistance) {
                pole.next = j; curbDistance = dist;
            }
        }
    }
    for (int i = 0; i < int(poles.size()); ++i) {
        const auto& pole = poles[i];
        auto add = [&](int j) {
            const auto& a = *pole.placement;
            const auto& b = *poles[j].placement;
            const WireLine line{pole.socket, poles[j].socket};
            const auto& p = line.a;
            const auto& q = line.b;
            VECTOR_NOPAD mid{(p.vx+q.vx)/2,(p.vy+q.vy)/2,(p.vz+q.vz)/2};
            const float length = std::hypot(q.vx-p.vx,q.vz-p.vz);
            if (!chicago) {
                auto low = mid;
                low.vy += int(std::min(180.f,length*.024f));
                if (QuestTraceBuildingWalls(p,low).fraction < 1.f || QuestTraceBuildingWalls(low,q).fraction < 1.f ||
                    std::any_of(originals.begin(), originals.end(), [&](const WireLine& w){return followsOriginalWire(line,w);}))
                    return;
            }
            const int radius = int(std::hypot(length,float(q.vy-p.vy))*.5f) + 260;
            streetWires.push_back({line,mid,radius,a.region,a.packedIndex,b.region,b.packedIndex});
        };
        if (pole.next >= 0) add(pole.next);
        if (pole.opposite > i && poles[pole.opposite].opposite == i) add(pole.opposite);
    }
}

const short* roadMap(int id, int& size) {
    if (spoolinfo_offsets[id] == 0xffff)
        return nullptr;
    const auto* info = reinterpret_cast<const Spool*>(RegionSpoolInfo + spoolinfo_offsets[id]);
    const int offset = info->offset + info->cell_data_size[0] + info->cell_data_size[1] + info->cell_data_size[2];
    const char* data = sectors(offset, info->roadm_size);
    if (!data)
        return nullptr;
    const int bytes = info->roadm_size * CDSECTOR_SIZE;
    int pvs;
    memcpy(&pvs, data, 4);
    if (pvs < 0 || pvs > bytes - 4 - 8 - 64 * 64 * 2 || (pvs & 1))
        return nullptr;
    size = bytes - 4 - pvs;
    return reinterpret_cast<const short*>(data + 4 + pvs);
}

// Water extends underneath the quay meshes in Havana. The collision grid
// sometimes continues the pavement past the edge of the visible quay.
using ShoreCell = std::pair<int,int>;
using DeckFace = std::array<VECTOR_NOPAD, 3>;
std::map<ShoreCell, std::vector<DeckFace>> havanaShore;
ShoreCell shoreCell(int x, int z) {
    return {(x + units_across_halved - 512) >> 11, (z + units_down_halved - 512) >> 11};
}
void indexShoreDeck(const Placement& item, const std::vector<CityVertex>& vertices) {
    const auto& obj = item.object;
    if (obj.type >= MAX_MODEL_SLOTS || meshes[obj.type].tree || modelsInfo[obj.type].waterTile) return;
    const auto& mesh = meshes[obj.type];
    const auto& m = matrixtable[obj.yang & 63].m;
    for (int i = mesh.first; i + 2 < mesh.first + mesh.count; i += 3) {
        const auto shade = vertices[i].shade & 63;
        if (shade == cityWater || shade == cityFoliage || shade == cityLitSprite) continue;
        DeckFace f;
        for (int j = 0; j < 3; ++j) {
            const auto& v = vertices[i+j];
            f[j] = {obj.pos.vx + FIXED(m[0][0]*v.x + m[0][2]*v.z), obj.pos.vy + v.y,
                    obj.pos.vz + FIXED(m[2][0]*v.x + m[2][2]*v.z)};
        }
        auto a = shoreCell(f[0].vx, f[0].vz), b = shoreCell(f[1].vx, f[1].vz), c = shoreCell(f[2].vx, f[2].vz);
        if (std::min({f[0].vy, f[1].vy, f[2].vy}) > QuestTrafficWaterY(f[0].vx, f[0].vz)) continue;
        const int64_t area = int64_t(f[1].vx-f[0].vx)*(f[2].vz-f[0].vz) - int64_t(f[2].vx-f[0].vx)*(f[1].vz-f[0].vz);
        if (std::abs(area) < 4096) continue;
        for (int x = std::min({a.first,b.first,c.first}); x <= std::max({a.first,b.first,c.first}); ++x)
            for (int z = std::min({a.second,b.second,c.second}); z <= std::max({a.second,b.second,c.second}); ++z) {
                auto it = havanaShore.find({x,z});
                if (it != havanaShore.end()) it->second.push_back(f);
            }
    }
}

void indexWater(int id) {
    if (!meshes[waterModel].count) return;
    int bytes;
    const auto* map = roadMap(id, bytes);
    if (!map) return;
    uint32_t rows[32]{};
    if (!QuestWaterMask(id, map, bytes, rows))
        return;
    for (int z = 0; z < 32; z++)
        for (int x = 0; x < 32; x++) {
            if (!(rows[z] & (1u << x)))
                continue;
            const auto pos = QuestWaterPosition(id, x, z);
            if (GameLevel == 1) havanaShore.try_emplace(shoreCell(pos.vx, pos.vz));
            if (auto* chunk = chunkAt(pos.vx, pos.vz)) {
                CELL_OBJECT obj{};
                obj.pos = pos;
                obj.type = waterModel;
                chunk->objects.push_back({obj, id, -1-int(indexedWaterCorners.size())});
                indexedWaterCorners.push_back(QuestWaterCornerOffsets(pos));
                chunk->hasWater = true;
            }
        }
}

} // namespace

bool QuestCityObjectExists(int region, int index, bool skipSubmitted) {
    if (QuestPropMovedAt(region, index)) return false;
    const int slot = (region % regions_across & 1) + 2 * (region / regions_across & 1);
    const bool resident = RoadMapRegions[slot] == region && loading_region[slot] == -1;
    // A packed index is reused when a region is streamed out. A nearby draw
    // can only stand in for this placement while its own region is resident.
    if (!resident && index >= num_straddlers) return true;
    if (skipSubmitted && QuestScenerySubmitted(index)) return false;
    const auto& packed = cell_objects[index];
    return !(packed.value == 0xffff && (packed.pos.vy & 1));
}

namespace {
bool placementExists(const Placement& item, bool skipSubmitted) {
    return QuestCityObjectExists(item.region, item.packedIndex, skipSubmitted);
}

bool roadKey(const CELL_OBJECT& object, RoadKey& key) {
    const int model = modelsInfo[object.type].groundModel;
    if (model < 0 || modelsInfo[model].road.center == INT_MAX || (object.yang & 15) ||
        object.pos.vx % roadStep() || object.pos.vz % roadStep())
        return false;
    const auto& plane = modelsInfo[model].road;
    const int outward[] = {plane.riseX, -plane.riseZ, -plane.riseX, plane.riseZ};
    const int yaw = object.yang / 16;
    key = {object.pos.vx, object.pos.vz, object.pos.vy + plane.center,
           outward[(4 - yaw) & 3], outward[(7 - yaw) & 3]};
    return true;
}

int localRoadEdges(const CELL_OBJECT& object) {
    RoadKey key;
    if (!roadKey(object, key)) return 0;
    const auto it = roadNeighbours.find(key);
    if (it == roadNeighbours.end()) return 0;
    const unsigned mask = it->second;
    const int local = ((mask | (mask << 4)) >> (object.yang / 16)) & 15;
    return local && modelsInfo[modelsInfo[object.type].groundModel].road.riseX ? local | 16 : local;
}

// A Driver 1 ground placement square to the grid. Pavement in front of some
// buildings sits 500 units off it but still repeats every 1500 units.
bool gridPlacement(const Placement& item) {
    const auto& o = item.object;
    const int model = modelsInfo[o.type].groundModel;
    return item.bridge < 0 && model >= 0 && !(o.yang & 15);
}

bool offGrid(const CELL_OBJECT& o) { return o.pos.vx % roadStep() || o.pos.vz % roadStep(); }

// World side (+X, -Z, -X, +Z) of a local side, and the world coordinate along
// it of a point on that side, rotated as the city shader places the mesh.
int worldSide(const CELL_OBJECT& o, int side, int along = 0, int* worldAlong = nullptr) {
    const int half = roadStep() / 2;
    const auto& m = matrixtable[o.yang & 63].m;
    auto rotate = [&](int lx, int lz, int& x, int& z) {
        x = FIXED(m[0][0] * lx + m[0][2] * lz);
        z = FIXED(m[2][0] * lx + m[2][2] * lz);
    };
    int x, z;
    rotate(side == 0 ? half : side == 2 ? -half : 0, side == 1 ? -half : side == 3 ? half : 0, x, z);
    const int result = x > 0 ? 0 : z < 0 ? 1 : x < 0 ? 2 : 3;
    if (worldAlong) {
        rotate(side & 1 ? along : 0, side & 1 ? 0 : along, x, z);
        *worldAlong = result & 1 ? x : z;
    }
    return result;
}

constexpr int cityGroundBehind = 32; // Placement detail bit read by the city shader.
using SideKey = std::array<int, 3>; // Cell X, Z and world side.

std::vector<EdgeSpan> worldSpans(const CELL_OBJECT& o, int side) {
    std::vector<EdgeSpan> spans;
    for (const auto& s : modelsInfo[modelsInfo[o.type].groundModel].overhang[side]) {
        int from, to;
        worldSide(o, side, s.from, &from);
        worldSide(o, side, s.to, &to);
        if (from <= to) spans.push_back({from, to, o.pos.vy + s.yFrom, o.pos.vy + s.yTo});
        else spans.push_back({to, from, o.pos.vy + s.yTo, o.pos.vy + s.yFrom});
    }
    return spans;
}

int spanHeight(const EdgeSpan& s, int along) {
    return s.to == s.from ? s.yFrom : s.yFrom + (s.yTo - s.yFrom) * (along - s.from) / (s.to - s.from);
}

// The neighbour continues every surface past the line at the same height.
bool overhangCovered(const std::vector<EdgeSpan>& own, const std::vector<EdgeSpan>& other) {
    constexpr int heightTolerance = 2, gapTolerance = 12;
    for (const auto& s : own) {
        std::vector<std::pair<int, int>> parts;
        for (const auto& n : other) {
            const int lo = std::max(s.from, n.from), hi = std::min(s.to, n.to);
            if (hi > lo && std::abs(spanHeight(s, lo) - spanHeight(n, lo)) <= heightTolerance &&
                std::abs(spanHeight(s, hi) - spanHeight(n, hi)) <= heightTolerance)
                parts.emplace_back(lo, hi);
        }
        std::sort(parts.begin(), parts.end());
        int reached = s.from;
        for (const auto& [lo, hi] : parts) {
            if (lo > reached + gapTolerance) break;
            reached = std::max(reached, hi);
        }
        if (reached < s.to - gapTolerance) return false;
    }
    return true;
}

void indexGridOverhangs() {
    std::map<SideKey, std::vector<EdgeSpan>> lines;
    for (const auto& chunk : chunks)
        for (const auto& item : chunk.objects) {
            if (!gridPlacement(item)) continue;
            const auto& o = item.object;
            for (int side = 0; side < 4; ++side) {
                auto spans = worldSpans(o, side);
                if (spans.empty()) continue;
                auto& line = lines[{o.pos.vx, o.pos.vz, worldSide(o, side)}];
                line.insert(line.end(), spans.begin(), spans.end());
            }
        }
    constexpr int dx[] = {1, 0, -1, 0}, dz[] = {0, -1, 0, 1};
    const int step = roadStep();
    for (auto& chunk : chunks)
        for (auto& item : chunk.objects) {
            item.roadEdges = 0;
            if (!gridPlacement(item)) continue;
            const auto& o = item.object;
            const auto& model = modelsInfo[modelsInfo[o.type].groundModel];
            for (int side = 0; side < 4; ++side) {
                if (model.overhang[side].empty() || (model.closedSides & (1u << side))) continue;
                const int d = worldSide(o, side);
                const auto it = lines.find({o.pos.vx + step * dx[d], o.pos.vz + step * dz[d], (d + 2) & 3});
                if (it != lines.end() && overhangCovered(worldSpans(o, side), it->second))
                    item.roadEdges |= 1 << side;
            }
            // Off-grid pavement lies flush on the grid's own pavement strips; draw it behind them.
            if (offGrid(o)) item.roadEdges |= cityGroundBehind;
        }
}

void indexRoadEdges() {
    if (IsDriver1City(GameLevel)) {
        indexGridOverhangs();
        return;
    }
    for (const auto& chunk : chunks)
        for (const auto& item : chunk.objects) {
            RoadKey key;
            if (item.bridge < 0 && roadKey(item.object, key))
                roadNeighbours.emplace(key, 0);
        }
    constexpr int dx[] = {1, 0, -1, 0}, dz[] = {0, -1, 0, 1};
    const int step = roadStep();
    for (auto& [key, mask] : roadNeighbours) {
        const auto [cx, cz, cy, riseX, riseZ] = key;
        for (int d = 0; d < 4; ++d) {
            const int x = cx + step * dx[d], z = cz + step * dz[d];
            const int edgeY = cy + dx[d] * riseX + dz[d] * riseZ;
            // Distinct decks can occupy the same map square. Match both ends
            // of the edge, including transitions between a slope and a landing.
            auto it = roadNeighbours.lower_bound({x, z, INT_MIN, INT_MIN, INT_MIN});
            for (; it != roadNeighbours.end(); ++it) {
                const auto [nx, nz, ny, nextRiseX, nextRiseZ] = it->first;
                if (nx != x || nz != z) break;
                if (edgeY == ny - dx[d] * nextRiseX - dz[d] * nextRiseZ &&
                    (dx[d] ? riseZ == nextRiseZ : riseX == nextRiseX)) {
                    mask |= 1u << d;
                    break;
                }
            }
        }
    }
    for (auto& chunk : chunks)
        for (auto& item : chunk.objects)
            if (item.bridge < 0) item.roadEdges = localRoadEdges(item.object);
}

CityInstance cityInstance(const Placement& item, int flags = 0) {
    const auto& o = item.object;
    int y = o.pos.vy, yaw = o.yang;
    if (meshes[o.type].tree) {
        y += modelsInfo[o.type].bottom;
        yaw = QuestTreeYaw(o);
        flags |= int(item.treeStyle) << 12;
    }
    return {float(o.pos.vx), float(y), float(o.pos.vz), float(flags | yaw)};
}

void addVisible(const Placement& item, uint32_t facadeOpacity = 0, bool mirror = false) {
    const auto& obj = item.object;
    const auto& pos = obj.pos;
    // The original facade provides the silhouette and occludes traffic.
    // Window recesses and separate balconies are smaller than the mirror image.
    const int renderModel = !mirror && item.bridge < 0 ? facadeRenderModel(obj) : obj.type;
    if (item.packedIndex >= 0) {
        if (!placementExists(item, true)) return;
        const int extra = item.bridge >= 0 ? 8192 : (renderModel != obj.type ? 600 : 0);
        if (!QuestSceneryInView(pos, modelsInfo[obj.type].radius + extra))
            return;
    } else {
        if (!QuestEyeSphereInView(pos, modelsInfo[obj.type].radius))
            return;
        waterCorners.push_back(indexedWaterCorners[-1-item.packedIndex]);
    }
    if (!modelsInfo[obj.type].glass.empty()) {
        VECTOR eye{pos.vx-camera_position.vx, pos.vy-camera_position.vy, pos.vz-camera_position.vz};
        Apply_Inv_CameraMatrix(&eye);
        QuestDrawBreakableGlass(obj.type, matrixtable[obj.yang & 63].m, eye);
        return;
    }
    const int road = modelsInfo[obj.type].groundModel;
    const bool staticGround = road >= 0 && item.bridge < 0;
    const bool building = item.bridge < 0 && QuestBuildingShadowReceiver(obj);
    // The eye shader unpacks yaw, the bridge hinge and the solid-building flag.
    const int flags = 64 * (item.bridge + 1) + (building ? 2048 : 0) + (item.roadEdges << 12);
    auto submit = [&](int model, CityInstance instance) {
        instance.group = facadeOpacity;
        if (facadeOpacity && facadeOpacity < citySolidFacade)
            fadingFacades.sections.push_back({model, instance});
        else
            meshes[model].visible.push_back(instance);
    };
    submit(staticGround ? road : renderModel, cityInstance(item, flags));
    if (item.attachmentCount && renderModel != obj.type) {
        for (int i = 0; i < item.attachmentCount; ++i) {
            const auto& extra = facadeInstances[item.firstAttachment + i];
            submit(extra.mesh, extra.placement);
        }
    }
}
} // namespace

static bool staticGroundPlane(int x, int z, sdPlane& plane, bool allowBsp) {
    if (!g_CurrentLevelSpoolData || gDemoLevel || MAP_REGION_SIZE != regionSide) return false;
    const int rx = (x - 512 + units_across_halved) >> 16, rz = (z - 512 + units_down_halved) >> 16;
    if (rx < 0 || rx >= regions_across || rz < 0 || rz >= regions_down)
        return false;
    int bytes;
    const short* map = roadMap(rz * regions_across + rx, bytes);
    if (!map || map[0] != 2 || map[1] < 8 + 64 * 64 * 2 || map[2] < map[1] || map[2] > bytes)
        return false;
    // Imported roads use spatial partitions even on single-level streets.
    // A stacked deck still needs a height and cannot be selected from X/Z alone.
    int index = map[4 + (((z - 512) >> 10) & 63) * 64 + (((x - 512) >> 10) & 63)];
    if (allowBsp && (index & 0xc000) == 0x4000) {
        if (map[3] < map[2] || map[3] > bytes || (map[3] & 3)) return false;
        const auto* nodes = reinterpret_cast<const sdNode*>(reinterpret_cast<const char*>(map) + map[3]);
        index = QuestBspPlane(nodes, (bytes - map[3]) / sizeof(sdNode), index & 0x3fff,
                              (x - 512) & 1023, (z - 512) & 1023);
    }
    if (unsigned(index) >= unsigned(map[2] - map[1]) / sizeof(sdPlane))
        return false;
    memcpy(&plane, (const char*)map + map[1] + index * sizeof(plane), sizeof(plane));
    return true;
}

bool QuestStreetHeight(float x, float z, int& y) {
    VECTOR p{int(std::lround(x)), 0, int(std::lround(z))};
    const bool imported = IsDriver1City(GameLevel);
    if (imported) {
        int normal[3], height;
        if (Driver1::groundContact(p.vx, p.vz, normal, height)) {
            y = -height;
            return true;
        }
    }
    sdPlane plane;
    if (!staticGroundPlane(p.vx, p.vz, plane, true) || !plane.b ||
        plane.surface == SURF_WATER || plane.surface == SURF_DEEPWATER) return false;
    y = -sdHeightOnPlane(&p, &plane);
    return true;
}

// Identical facade modules occur at different elevations. Check the pavement
// at both ends of each attachment once while indexing the city's placements.
static void placeFacadeAttachments(Placement& item, const FacadeAttachments& details, const std::map<int, int>& awningMeshes) {
    if ((details.balconies.empty() && details.awnings.empty()) || item.bridge >= 0) return;
    const auto& obj = item.object;
    const float c = RCOS(obj.yang * 64) / float(ONE), s = RSIN(obj.yang * 64) / float(ONE);
    const float tx = c * details.tangentX + s * details.tangentZ;
    const float tz = c * details.tangentZ - s * details.tangentX;
    item.firstAttachment = int(facadeInstances.size());
    for (const auto& site : details.balconies) {
        const float x = obj.pos.vx + c * site.x + s * site.z, z = obj.pos.vz - s * site.x + c * site.z;
        const int sillY = obj.pos.vy + site.y, baseY = obj.pos.vy + site.storeyBottom;
        auto aboveStreet = [&](int along) {
            int groundY;
            if (!QuestStreetHeight(x + 216 * tz + along * tx, z - 216 * tx + along * tz, groundY)) return false;
            // The shortest complete ground storey on these facades is 512 units.
            // Allow the small kerb/mesh offsets; require headroom under the sill too.
            return groundY - baseY >= 480 && groundY - sillY >= 640;
        };
        if (aboveStreet(-179) && aboveStreet(179))
            facadeInstances.push_back({modelsInfo[obj.type].balconyMesh, {x, float(sillY), z, float(obj.yang)}});
    }
    const bool alternate = usesAlternateFacade(obj);
    for (const auto& site : details.awnings) {
        if (site.alternate != alternate) continue;
        const float x = obj.pos.vx + c * site.x + s * site.z, z = obj.pos.vz - s * site.x + c * site.z;
        const int yaw = (obj.yang + site.yaw) & 63;
        const float dx = RCOS(yaw * 64) / float(ONE), dz = -RSIN(yaw * 64) / float(ONE);
        auto pavementY = [&](int along, int& y) {
            return QuestStreetHeight(x + along * dx + 255 * dz, z + along * dz - 255 * dx, y);
        };
        int left, right;
        if (!pavementY(-site.halfWidth, left) || !pavementY(site.halfWidth, right)) continue;
        const int metre = CityUnitsPerMetre(GameLevel);
        const int street = std::min(left, right);
        const int shopY = street - 7 * metre / 4, mountY = street - 11 * metre / 4;
        if (shopY < obj.pos.vy + site.top || shopY >= obj.pos.vy + site.bottom ||
            std::max(left, right) - mountY > 4 * metre) continue;
        if (mountY < obj.pos.vy + site.top) {
            // Short shopfronts can end below the mounting rail. Both brackets
            // must meet the wall of the adjoining storey, including stacked models.
            auto hasWall = [&](int along) {
                const float px = x + along * dx, pz = z + along * dz;
                return QuestBuildingHides({int(px + 24 * dz), mountY, int(pz - 24 * dx)},
                                          {int(px - 24 * dz), mountY, int(pz + 24 * dx)});
            };
            if (!hasWall(28 - site.halfWidth) || !hasWall(site.halfWidth - 40)) continue;
        }
        facadeInstances.push_back({awningMeshes.at(site.halfWidth), {x, float(mountY), z, float(yaw)}});
    }
    item.attachmentCount = int(facadeInstances.size()) - item.firstAttachment;
}

unsigned QuestTreeStyle(const CELL_OBJECT& object) {
    sdPlane plane;
    const auto& p = object.pos;
    const bool grass = staticGroundPlane(p.vx, p.vz, plane, false) && plane.surface == SURF_GRASS;
    return CityTrees::style(GameLevel, p.vx, p.vz, object.type, grass, object.yang == 63);
}

int QuestRainSurfaceY(int x, int z) {
    int top = INT_MAX;
    const auto* chunk = chunkAt(x, z);
    if (!chunk) return top;
    for (const auto& obj : chunk->rainSurfaces) {
        const auto& model = modelsInfo[obj.type];
        const int dx = x-obj.pos.vx, dz = z-obj.pos.vz;
        if (obj.pos.vy + model.top >= top || std::abs(dx) > model.radius || std::abs(dz) > model.radius) continue;
        const auto& m = matrixtable[obj.yang].m;
        const int u = FIXEDH(dx*m[0][0] + dz*m[2][0]), v = FIXEDH(dx*m[0][2] + dz*m[2][2]);
        auto edge = [u,v](const SVECTOR& a, const SVECTOR& b) {
            return int64_t(b.vx-a.vx)*(v-a.vz) - int64_t(b.vz-a.vz)*(u-a.vx);
        };
        for (const auto& f : model.rainFaces) {
            const auto a = edge(f[1], f[2]), b = edge(f[2], f[0]), c = edge(f[0], f[1]);
            if ((a < 0 || b < 0 || c < 0) && (a > 0 || b > 0 || c > 0)) continue;
            const int y = obj.pos.vy + int((a*f[0].vy + b*f[1].vy + c*f[2].vy)/(a+b+c));
            top = std::min(top, y);
        }
    }
    return top;
}

float QuestAircraftClearanceY(float x, float z) {
    const auto *chunk = chunkAt(int(x), int(z));
    return chunk ? chunk->roofY - 6.f*256 : 1.e9f;
}

bool QuestRoadDeck(int x, int z, int& road, int& y) {
    sdPlane plane;
    if (!staticGroundPlane(x, z, plane, IsDriver1City(GameLevel))) return false;
    road = plane.surface - 32;
    if (!IS_STRAIGHT_SURFACE(road) && !IS_JUNCTION_SURFACE(road))
        return false;
    VECTOR pos{x, 0, z};
    y = -sdHeightOnPlane(&pos, &plane);
    return true;
}

static QuestWallHit traceWalls(const VECTOR_NOPAD& eye, const VECTOR_NOPAD& target, bool nearest) {
    QuestWallHit hit;
    // Distant traffic only checks walls near its route. The lamp traces its entire path.
    const float dx = target.vx - eye.vx, dz = target.vz - eye.vz;
    const float length = std::hypot(dx, dz);
    if (length < 1)
        return hit;
    const float start = nearest ? 0.f : std::max(0.f, 1.f - 48.f * 256 / length);
    const int width = chunkSide * MAP_CELL_SIZE;
    const int x0 = (eye.vx + dx * start + units_across_halved) / width,
              z0 = (eye.vz + dz * start + units_down_halved) / width;
    const int x1 = (target.vx + units_across_halved) / width, z1 = (target.vz + units_down_halved) / width;
    for (int z = std::max(0, std::min(z0, z1)); z <= std::min(chunksDown - 1, std::max(z0, z1)); ++z)
        for (int x = std::max(0, std::min(x0, x1)); x <= std::min(chunksAcross - 1, std::max(x0, x1)); ++x)
            for (const Wall& w : chunks[z * chunksAcross + x].walls) {
                const float ax = w.x - eye.vx, az = w.z - eye.vz, wx = w.endX - w.x, wz = w.endZ - w.z;
                const float det = dx * wz - dz * wx;
                if (std::abs(det) < 1)
                    continue;
                const float t = (ax * wz - az * wx) / det, u = (ax * dz - az * dx) / det;
                if (t < start || t >= hit.fraction || u < 0.f || u > 1.f)
                    continue;
                const float y = eye.vy + t * (target.vy - eye.vy);
                if (y < w.top || y > w.bottom) continue;
                hit.fraction = t;
                if (!nearest) return hit;
                // Orient the normal away from the light so the whole cone is cut on the wall plane.
                hit.normalX = det > 0.f ? wz : -wz;
                hit.normalZ = det > 0.f ? -wx : wx;
            }
    if (hit.fraction < 1.f) {
        const float inverse = 1.f/std::hypot(hit.normalX,hit.normalZ);
        hit.normalX *= inverse;
        hit.normalZ *= inverse;
    }
    return hit;
}

bool QuestBuildingHides(const VECTOR_NOPAD& eye, const VECTOR_NOPAD& target) {
    return traceWalls(eye,target,false).fraction < 1.f;
}

QuestWallHit QuestTraceBuildingWalls(const VECTOR_NOPAD& from, const VECTOR_NOPAD& to) {
    return traceWalls(from,to,true);
}

void QuestInitCity() {
    Driver1::clearSceneryCollision();
    QuestResetStreetLamps();
    indexedWaterCorners.clear();
    shadowFrame = -1;
    shadowMapActive = false;
    shadowCasters.clear();
    localCasters.clear();
    streetWires.clear();
    facadeInstances.clear();
    chunks.clear();
    havanaShore.clear();
    roadNeighbours.clear();
    QuestReleaseCityGPU();
    worldPackets.clear();
    usedPackets = 0;
    for (auto& model : modelsInfo)
        model = {};
    meshes.clear();
    meshes.resize(waterModel + 1);
    if (gDemoLevel || !g_CurrentLevelSpoolData ||
        MAP_REGION_SIZE != regionSide || num_models_in_pack > MAX_MODEL_SLOTS ||
        num_regions != regions_across * regions_down)
        return;
    ModelTable models;
    std::copy_n(modelpointers, models.size(), models.begin());
    PageTable pages{};
    // Empty area slots may have unused directory fields. Only follow areas
    // the city references when choosing a model set for normal streaming.
    std::vector<bool> used(NumAreas);
    for (int i = 0; i < num_regions; ++i) {
        if (spoolinfo_offsets[i] == 0xffff)
            continue;
        const auto* info = reinterpret_cast<const Spool*>(RegionSpoolInfo + spoolinfo_offsets[i]);
        if (info->super_region < NumAreas)
            used[info->super_region] = true;
        for (int j = 0; j < MIN(2, info->num_connected_areas); ++j)
            if ((info->connected_areas[j] & 0x3f) < NumAreas)
                used[info->connected_areas[j] & 0x3f] = true;
    }
    for (int i = 0; i < NumAreas; ++i)
        if (used[i])
            readArea(i, models, pages);
    if (IsDriver1City(GameLevel)) Driver1::cacheSceneryCollision(models, num_models_in_pack);
    flagPage = flagPalette = -1;
    GetTEXINFName("AMFLAG", &flagPage, &flagPalette);
    wirePage = wirePalette = -1;
    kerbPage = kerbPalette = -1;
    if (GameLevel == CITY_MIAMI)
        GetTEXINFName("HEDGEPIS", &kerbPage, &kerbPalette);
    seawallPage = seawallPalette = -1;
    if (GameLevel == 1)
        GetTEXINFName("SEAWALLN", &seawallPage, &seawallPalette);
    if (GameLevel == 1 || GameLevel == 3) {
        int page, palette;
        char havana[] = "WIRES1F", rio[] = "WIRES";
        if (GetTEXINFName(GameLevel == 1 ? havana : rio, &page, &palette)) {
            wirePage = page;
            wirePalette = palette;
        }
    }
    std::vector<CityVertex> vertices;
    for (int i = 0; i < num_models_in_pack; i++)
        buildModel(i, models, pages, vertices);
    TEXTURE_DETAILS sea{};
    if (GameLevel <= 1 || IsDriver1City(GameLevel))
        GetTextureDetails(IsDriver1City(GameLevel) ? (char*)importedMaterials(GameLevel).water : (char*)"SEA", &sea, 0);
    if (sea.coords.u0 != sea.coords.u1) {
        auto& mesh = meshes[waterModel];
        mesh.first = vertices.size();
        const auto& uv = sea.coords;
        CityVertex corners[] = {{-1024, 0, -1024, uv.u0, uv.v0},
                                {1024, 0, -1024, uv.u1, uv.v1},
                                {-1024, 0, 1024, uv.u2, uv.v2},
                                {1024, 0, 1024, uv.u3, uv.v3}};
        for (int i : {0, 2, 1, 1, 2, 3}) {
            auto v = corners[i];
            v.page = sea.texture_page;
            v.palette = sea.texture_number;
            v.shade = cityOpenWater;
            vertices.push_back(v);
        }
        mesh.count = 6;
        modelsInfo[waterModel].radius = 1450;
    }
    chunksAcross = regions_across * (regionSide / chunkSide);
    chunksDown = regions_down * (regionSide / chunkSide);
    chunks.resize(chunksAcross * chunksDown);
    const auto& sun = QuestSunDirection();
    sunProjection = farProjection = {0, 0, float(sun.vx)/sun.vy, float(sun.vz)/sun.vy};
    std::vector<bool> seen(num_straddlers);
    std::vector<Placement> sections;
    std::vector<VECTOR_NOPAD> dividerPosts;
    for (int i = 0; i < num_regions; i++) {
        indexRegion(i, seen, sections, dividerPosts);
        indexWater(i);
    }
    Driver1::applyTrafficDividers(dividerPosts, Driver2StraightsPtr, NumDriver2Straights);
    if (GameLevel == 1) {
        for (const auto& chunk : chunks)
            for (const auto& item : chunk.objects) indexShoreDeck(item, vertices);
        for (const auto& item : sections) indexShoreDeck(item, vertices);
    }
    groupFacades(sections);
    if (EnhancementEnabled(Enhancement::streetScenery)) indexStreetWires(sections, vertices);
    std::array<bool, waterModel + 1> placed{};
    MarkCityEventModels(placed.data(), num_models_in_pack);
    // Driver 1 boats and aircraft also sail and fly as ambient traffic. They are vehicles, not buildings.
    if (IsDriver1City(GameLevel))
        for (const char* name : questNativeTrafficModels)
            if (const int type = FindModelIdxWithName(name); type >= 0) {
                placed[type] = true;
                modelsInfo[type].facade = false;
            }
    for (int cz = 0; cz < chunksDown; cz++)
        for (int cx = 0; cx < chunksAcross; cx++) {
            const int width = chunkSide * MAP_CELL_SIZE;
            const int x = cx * width + width / 2 - units_across_halved, z = cz * width + width / 2 - units_down_halved;
            auto& chunk = chunks[cz * chunksAcross + cx];
            auto include = [&](int px, int pz, int extra) {
                chunk.extent = std::max(chunk.extent, int(std::hypot(float(px - x), float(pz - z))) + extra + 1);
            };
            for (const auto& group : chunk.facades) {
                include(group.center.x, group.center.z, group.extent);
                for (const auto& item : group.sections)
                    placed[item.object.type] = true;
            }
            for (const auto& item : chunk.objects) {
                placed[item.object.type] = true;
                include(item.object.pos.vx, item.object.pos.vz,
                        modelsInfo[item.object.type].radius + (item.bridge >= 0 ? 8192 : 0));
            }
        }
    // The disc's detailed roads have separate geometry and textures for lane markings.
    // Keep those meshes in the atlas even though only their base models have placements.
    if (Low2HighDetailTable) {
        for (int type = 0; type < num_models_in_pack; ++type) {
            const int detail = Low2HighDetailTable[type];
            if (placed[type] && modelsInfo[type].groundModel >= 0 && detail < num_models_in_pack &&
                modelsInfo[detail].groundModel >= 0) {
                modelsInfo[type].groundModel = detail;
                placed[detail] = true;
            }
        }
    }
    indexRoadEdges();
    // Exclude cars, frontend models and other assets absent from the map from the city atlas.
    int usedVertices = 0;
    maxExtent = 0;
    for (size_t i = 0; i < meshes.size(); i++) {
        std::vector<SVECTOR>().swap(modelsInfo[i].joints);
        std::vector<Wall>().swap(modelsInfo[i].walls);
        auto& mesh = meshes[i];
        if (!placed[i]) {
            mesh.count = 0;
            continue;
        }
        maxExtent = std::max(maxExtent, modelsInfo[i].radius);
        if (usedVertices != mesh.first)
            std::memmove(vertices.data() + usedVertices, vertices.data() + mesh.first, mesh.count * sizeof(CityVertex));
        mesh.first = usedVertices;
        usedVertices += mesh.count;
    }
    vertices.resize(usedVertices);
    {
        QuestInitFacadeMaterials(pages);
        std::vector<FacadeAttachments> attachments(num_models_in_pack);
        std::map<int, int> awningMeshes;
        for (int type = 0; type < num_models_in_pack; ++type) {
            if (!placed[type] || !modelsInfo[type].facade || !meshes[type].count) continue;
            auto addDetail = [&](bool alternate) {
                CityMesh detail;
                QuestBuildFacade(type, meshes[type], alternate, detail, vertices, attachments[type]);
                if (!detail.count) return -1;
                const int index = int(meshes.size());
                meshes.push_back(std::move(detail));
                return index;
            };
            modelsInfo[type].detailed = addDetail(false);
            if (GameLevel == 0 && type == 231 && modelsInfo[type].detailed >= 0)
                modelsInfo[type].alternate = addDetail(true);
            if (!attachments[type].balconies.empty()) {
                modelsInfo[type].balconyMesh = int(meshes.size());
                meshes.push_back(std::move(attachments[type].balconyMesh));
            }
            for (const auto& site : attachments[type].awnings) {
                if (awningMeshes.emplace(site.halfWidth, int(meshes.size())).second)
                    meshes.push_back(QuestBuildAwning(site.halfWidth, vertices));
            }
        }
        auto index = [&](Placement& item) {
            if (item.object.type < num_models_in_pack)
                placeFacadeAttachments(item, attachments[item.object.type], awningMeshes);
        };
        for (auto& chunk : chunks) {
            for (auto& item : chunk.objects) index(item);
            for (auto& group : chunk.facades)
                for (auto& item : group.sections) index(item);
        }
    }
    if (IsDriver1City(GameLevel)) {
        const int facades = std::count_if(modelsInfo.begin(), modelsInfo.end(), [](const MapModel& m) { return m.detailed >= 0; });
        printInfo("Driver 1 scenery: %d detailed facade models, %zu shadow casters\n", facades, shadowCasters.size());
    }
    QuestAppendTrafficModels(vertices, pages, tpage_amount, meshes.data() + firstTrafficModel);
    QuestTrafficAssetsReady(meshes.data() + firstTrafficModel);
    if (!QuestUploadCity(vertices, pages))
        chunks.clear();
}

void QuestBeginSceneryEye() {
    usedPackets = 0;
    termPrim(&effectSprites);
    if (QuestHasCity()) {
        for (auto& mesh : meshes)
            mesh.visible.clear();
    }
    QuestClearSubmittedScenery();
}

QuestWorldQuad& QuestAddWorldQuad(OTTYPE* bucket) {
    if (usedPackets == worldPackets.size())
        worldPackets.emplace_back();
    auto& quad = worldPackets[usedPackets++];
    setlen(&quad, questWorldQuadLength);
    addPrim(bucket, &quad);
    setcode(&quad, QuestAppearance::drawing == 255 ? questWorldQuadCode : questActorFadeCode);
    quad.tag.pgxp_index = QuestAppearance::drawing == 255 ? 0 : QuestAppearance::drawing;
    return quad;
}

bool QuestDrawBreakableGlass(int type, const short (&rotation)[3][3], const VECTOR& eye) {
    if (unsigned(type) >= MAX_MODEL_SLOTS || modelsInfo[type].glass.empty()) return false;
    MATRIX basis{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            basis.m[i][j] = (inv_camera_matrix.m[i][0]*rotation[0][j] +
                             inv_camera_matrix.m[i][1]*rotation[1][j] +
                             inv_camera_matrix.m[i][2]*rotation[2][j]) / ONE;
    const bool night = gTimeOfDay == TIME_NIGHT;
    for (const auto& pane : modelsInfo[type].glass) {
        auto& quad = QuestAddWorldQuad(&effectSprites);
        setcode(&quad, questGlassQuadCode);
        quad.tpage = questFlatPage;
        quad.tag.pad0 = night ? 66 : 138;
        quad.tag.pad1 = night ? 95 : 185;
        quad.tag.pad2 = night ? 120 : 208;
        for (int i = 0; i < 4; ++i) {
            const auto& v = pane[i];
            auto axis = [&](int r) {
                return (basis.m[r][0]*v.vx + basis.m[r][1]*v.vy + basis.m[r][2]*v.vz) / float(ONE);
            };
            quad.points[i] = {eye.vx+axis(0), eye.vy+axis(1), eye.vz+axis(2)};
        }
    }
    return true;
}

QuestWorldQuad& QuestAddLampQuad() {
    auto& quad = QuestAddWorldQuad(&effectSprites);
    setcode(&quad, questLampQuadCode);
    quad.tag.pgxp_index = QuestAppearance::drawing;
    return quad;
}

QuestWorldQuad& QuestAddEffectQuad() {
    auto& quad = QuestAddWorldQuad(&effectSprites);
    setcode(&quad, questEffectQuadCode);
    return quad;
}

void DrawSmokeBillboard(const VECTOR& eye, int radius, const POLY_FT4& material) {
    if (eye.vz <= 0) return;
    auto& quad = QuestAddEffectQuad();
    quad.tag.pad0 = material.r0;
    quad.tag.pad1 = material.g0;
    quad.tag.pad2 = material.b0;
    quad.tpage = material.tpage;
    quad.clut = material.clut;
    const unsigned char uv[4][2] = {{material.u0, material.v0}, {material.u1, material.v1},
                                    {material.u3, material.v3}, {material.u2, material.v2}};
    std::memcpy(quad.uv, uv, sizeof(uv));
    for (int i = 0; i < 4; ++i) {
        quad.points[i] = {float(eye.vx + ((i == 1 || i == 2) ? radius : -radius)),
                          float(eye.vy + (i < 2 ? -radius : radius)), float(eye.vz)};
    }
}

void QuestDrawEffectSprites() {
    if (isendprim(&effectSprites)) return;
    // All opaque/cutout geometry for this eye has now written its depth.
    // Smoke and bulbs test this depth without occluding one another.
    glDepthMask(GL_FALSE);
    QuestSetEffectPass(true);
    DrawOTag(reinterpret_cast<u_long*>(&effectSprites));
    QuestSetEffectPass(false);
    glDepthMask(GL_TRUE);
}

bool QuestHavanaOpenWater(int x, int z, int groundY) {
    auto cell = havanaShore.find(shoreCell(x,z));
    if (cell == havanaShore.end()) return false;
    auto edge = [x,z](const VECTOR_NOPAD& a, const VECTOR_NOPAD& b) {
        return int64_t(b.vx-a.vx)*(z-a.vz) - int64_t(b.vz-a.vz)*(x-a.vx);
    };
    for (const auto& f : cell->second) {
        const auto a = edge(f[1],f[2]), b = edge(f[2],f[0]), c = edge(f[0],f[1]);
        if ((a < 0 || b < 0 || c < 0) && (a > 0 || b > 0 || c > 0)) continue;
        const int y = int((a*f[0].vy + b*f[1].vy + c*f[2].vy) / (a+b+c));
        if (std::abs(y-groundY) <= 96 && y < QuestTrafficWaterY(x,z)) return false;
    }
    return true;
}

bool QuestHasCity() { return !chunks.empty(); }

void QuestDrawStreetWires() {
    if (streetWires.empty() || !QuestHasCity()) return;
    const auto& m = inv_camera_matrix.m;
    auto toEye = [&](float x, float y, float z) {
        auto dot = [&](int i) { return (x*m[i][0] + y*m[i][1] + z*m[i][2]) / ONE; };
        return QuestEyePoint{dot(0), dot(1), dot(2)};
    };
    for (const auto& span : streetWires) {
        const auto& mid = span.midpoint;
        const float mx = mid.vx - camera_position.vx, mz = mid.vz - camera_position.vz;
        const float reach = 24000 + span.radius;
        if (mx*mx + mz*mz > reach*reach || !QuestEyeSphereInView(mid, span.radius) ||
            !QuestCityObjectExists(span.regionA,span.indexA) || !QuestCityObjectExists(span.regionB,span.indexB)) continue;
        const auto& a = span.line.a;
        const auto& b = span.line.b;
        const float dx = b.vx - a.vx, dz = b.vz - a.vz;
        const float length = std::hypot(dx, dz);
        const float phase = QuestWindPhase() + mid.vx*.00023f + mid.vz*.00017f;
        const float swing = std::min(2400.f, length*.28f) * QuestWindStrength() * std::sin(phase);
        const float sag = std::min(180.f, length*.024f) + swing*.16f;
        const auto start = toEye(a.vx-camera_position.vx, a.vy-camera_position.vy, a.vz-camera_position.vz);
        const auto direction = toEye(dx, b.vy-a.vy, dz);
        const auto bend = toEye(-dz/length*swing, sag, dx/length*swing);
        // Face the thin strip toward the eye, including when looking straight up.
        const float nx = direction.y*start.z - direction.z*start.y;
        const float ny = direction.z*start.x - direction.x*start.z;
        const float nz = direction.x*start.y - direction.y*start.x;
        const float scale = 2.8f / std::max(1.f, std::sqrt(nx*nx + ny*ny + nz*nz));
        const QuestEyePoint edge{nx*scale, ny*scale, nz*scale};
        QuestEyePoint previous = start;
        for (int j = 1; j <= 8; ++j) {
            const float t = j / 8.f, weight = 4.f*t*(1.f-t);
            const QuestEyePoint next{start.x + t*direction.x + weight*bend.x,
                                     start.y + t*direction.y + weight*bend.y,
                                     start.z + t*direction.z + weight*bend.z};
            if (std::max(previous.z, next.z) > 32) {
                auto& quad = QuestAddWorldQuad(current->ot + std::clamp(int((previous.z + next.z)/16), 1, OTSIZE-3));
                quad.points[0] = {previous.x-edge.x, previous.y-edge.y, previous.z-edge.z};
                quad.points[1] = {previous.x+edge.x, previous.y+edge.y, previous.z+edge.z};
                quad.points[2] = {next.x+edge.x, next.y+edge.y, next.z+edge.z};
                quad.points[3] = {next.x-edge.x, next.y-edge.y, next.z-edge.z};
                quad.tpage = questFlatPage;
                quad.tag.pad0 = quad.tag.pad1 = quad.tag.pad2 = std::clamp(NightAmbient/4, 7, 32);
            }
            previous = next;
        }
    }
}

// The panorama continues the sea beyond Havana's seawall and Rio's beach
// tiles. The pools in Vegas and the river in Chicago have their own surfaces.
float QuestOceanBackdropStrength() {
    if ((GameLevel != 1 && GameLevel != 3 && !IsDriver1City(GameLevel)) || gDemoLevel) return 0.f;
    if (chunks.empty()) return 1.f;
    const int width = chunkSide * MAP_CELL_SIZE;
    const int x = camera_position.vx + units_across_halved, z = camera_position.vz + units_down_halved;
    const int cx = x / width, cz = z / width;
    float distance = 3.f;
    for (int iz = std::max(0, cz - 3); iz <= std::min(chunksDown - 1, cz + 3); ++iz) {
        for (int ix = std::max(0, cx - 3); ix <= std::min(chunksAcross - 1, cx + 3); ++ix) {
            if (!chunks[iz * chunksAcross + ix].coastal) continue;
            const int dx = x - std::clamp(x, ix * width, (ix + 1) * width);
            const int dz = z - std::clamp(z, iz * width, (iz + 1) * width);
            distance = std::min(distance, std::hypot(float(dx), float(dz)) / width);
        }
    }
    return std::clamp(3.f - distance, 0.f, 1.f);
}

bool QuestWindDeformedModel(int type) {
    return QuestHasCity() && unsigned(type) < MAX_MODEL_SLOTS && modelsInfo[type].windDeformed;
}

// A mission camera can see an event before its region is spooled. The
// city atlas already owns the regional geometry together with its textures.
void QuestBatchCityEvent(int model, const VECTOR_NOPAD& pos, int yaw) {
    if (!QuestHasCity() || !QuestCityModel(model)) return;
    const int radius = modelsInfo[model].radius;
    if (!QuestSceneryInView(pos, radius) || !QuestEyeSphereInView(pos, radius)) return;
    const float radians = (yaw & 4095) * (6.28318530718f / 4096.f);
    meshes[model].visible.push_back({float(pos.vx), float(pos.vy), float(pos.vz), -1.f - radians});
}

bool QuestBatchGround(const CELL_OBJECT& object, int index) {
    const int type = object.type;
    if (!QuestCityModel(type) || modelsInfo[type].groundModel < 0)
        return false;
    auto& visible = meshes[modelsInfo[type].groundModel].visible;
    const int flags = object.yang + (localRoadEdges(object) << 12);
    visible.push_back({float(object.pos.vx), float(object.pos.vy), float(object.pos.vz), float(flags)});
    QuestMarkScenerySubmitted(index);
    return true;
}

bool QuestCityOwnsModel(const CELL_OBJECT& object) {
    return object.type < MAX_MODEL_SLOTS && (modelsInfo[object.type].waterTile ||
           !modelsInfo[object.type].glass.empty() || facadeRenderModel(object) != object.type);
}

bool QuestBuildingShadowReceiver(const CELL_OBJECT& object) {
    return object.type < MAX_MODEL_SLOTS && isFacadeSection(object) && !modelsInfo[object.type].pole;
}

bool QuestCityModel(int type) { return unsigned(type) < MAX_MODEL_SLOTS && meshes[type].count; }

void QuestPlaceCityModel(int type, const CityInstance& placement) {
    if (QuestCityModel(type)) meshes[type].visible.push_back(placement);
}

bool QuestCarHasSunShadow(int id) {
    return shadowMapActive && QuestCarInShadowMap(id);
}

bool QuestSunShadowMapActive() {
    return shadowMapActive;
}

static void collectCeilings(int x, int z, std::vector<ShadowPoint>& vertices) {
    vertices.clear();
    const int width = chunkSide * MAP_CELL_SIZE;
    const int reach = questShadowHalfWidth + maxExtent;
    const int mapX = x + units_across_halved, mapZ = z + units_down_halved;
    const int firstX = MAX(0, (mapX - reach) / width), lastX = MIN(chunksAcross - 1, (mapX + reach) / width);
    const int firstZ = MAX(0, (mapZ - reach) / width), lastZ = MIN(chunksDown - 1, (mapZ + reach) / width);
    for (int cz = firstZ; cz <= lastZ; ++cz)
        for (int cx = firstX; cx <= lastX; ++cx) {
            const auto& chunk = chunks[cz * chunksAcross + cx];
            for (const auto& obj : chunk.rainSurfaces) {
                // Rain queries index a placement in every overlapping chunk. Submit it once.
                if (chunkAt(obj.pos.vx, obj.pos.vz) != &chunk) continue;
                const auto& model = modelsInfo[obj.type];
                if (model.pole || std::abs(obj.pos.vx - x) > questShadowHalfWidth + model.radius ||
                    std::abs(obj.pos.vz - z) > questShadowHalfWidth + model.radius)
                    continue;
                const auto& axis = matrixtable[obj.yang].m[0];
                for (const auto& f : model.rainFaces) {
                    const int64_t ux = f[1].vx - f[0].vx, uy = f[1].vy - f[0].vy, uz = f[1].vz - f[0].vz;
                    const int64_t vx = f[2].vx - f[0].vx, vy = f[2].vy - f[0].vy, vz = f[2].vz - f[0].vz;
                    const int64_t down = uz*vx - ux*vz;
                    // In the disc's Y-down coordinates only downward-facing ceilings cover a room.
                    if (down <= 0 || 2*down < std::abs(uy*vz - uz*vy) + std::abs(ux*vy - uy*vx))
                        continue;
                    for (const auto& v : f)
                        vertices.push_back({float(obj.pos.vx + FIXEDH(axis[0]*v.vx + axis[2]*v.vz)),
                                            float(obj.pos.vy + v.vy),
                                            float(obj.pos.vz + FIXEDH(axis[0]*v.vz - axis[2]*v.vx)), 0.f});
                }
            }
        }
}

void QuestPrepareSunShadows() {
    if (!EnhancementEnabled(Enhancement::shadows) || !QuestHasCity() || GameLevel == CITY_GARAGE || wetness ||
        gTimeOfDay == TIME_NIGHT) {
        shadowMapActive = false;
        return;
    }
    const auto& source = QuestSunDirection();
    const float slopeX = float(source.vx)/source.vy, slopeZ = float(source.vz)/source.vy;
    if (slopeX != sunProjection.slopeX || slopeZ != sunProjection.slopeZ) {
        sunProjection.slopeX = farProjection.slopeX = slopeX;
        sunProjection.slopeZ = farProjection.slopeZ = slopeZ;
        for (auto& caster : shadowCasters) projectCaster(caster);
        shadowMapActive = false;
    }
    // Move in whole texels; the static layer can be reused between these steps.
    constexpr float grid = 32.f * (2.f*questShadowHalfWidth / questShadowSize);
    const auto& p = camera_position;
    const float x = grid*std::round((p.vx - p.vy*sunProjection.slopeX)/grid);
    const float z = grid*std::round((p.vz - p.vy*sunProjection.slopeZ)/grid);
    // Far texels stay fixed in the world. Reuse the projected buildings across a 32 m block.
    constexpr float farGrid = 32.f * 256.f;
    const float farX = farGrid*std::round((p.vx - p.vy*sunProjection.slopeX)/farGrid);
    const float farZ = farGrid*std::round((p.vz - p.vy*sunProjection.slopeZ)/farGrid);
    // The eye pass admits whole facade groups around the player camera. Only cache a
    // building's shadow if that group stays in range throughout this cache's lifetime.
    const auto& center = DriveViewCentre();
    static bool cachedFacadeDetails;
    const bool details = QuestFacadeDetailsEnabled();
    const bool rangeChanged = !shadowMapActive || cachedFacadeDetails != details ||
        !withinRange(center.vx, center.vz, shadowRangeCenter.x, shadowRangeCenter.z, shadowRangeTravel);
    cachedFacadeDetails = details;
    if (rangeChanged) shadowRangeCenter = {center.vx, center.vz};
    const bool refreshFar = rangeChanged || farProjection.x != farX || farProjection.z != farZ;
    if (refreshFar) {
        farProjection.x = farX;
        farProjection.z = farZ;
        for (auto& mesh : meshes) mesh.farBuildings.clear();
        const int farHalfWidth = FarShadowHalfWidth(GameLevel);
        const int viewRadius = CityViewRadius(GameLevel);
        for (const auto& caster : shadowCasters) {
            const auto& obj = caster.item.object;
            if (caster.groupExtent < 0 || caster.groupExtent >= viewRadius || std::abs(caster.x-farX) > farHalfWidth+caster.extentX ||
                std::abs(caster.z-farZ) > farHalfWidth+caster.extentZ || !placementExists(caster.item, false))
                continue;
            // The cached depth also identifies the casting group. Receivers can
            // fade its shadow at the current stereo centre without rebuilding this map.
            const uint32_t gx = uint32_t(std::lround(caster.groupCenter.x/256.f)) & 4095u;
            const uint32_t gz = uint32_t(std::lround(caster.groupCenter.z/256.f)) & 4095u;
            const uint32_t extent = std::min(255,1+(caster.groupExtent+511)/512);
            meshes[facadeRenderModel(obj)].farBuildings.push_back({float(obj.pos.vx), float(obj.pos.vy),
                float(obj.pos.vz), float(obj.yang), gx | (gz<<12) | (extent<<24)});
        }
    }
    const bool refreshCeilings = !shadowMapActive || sunProjection.x != x || sunProjection.z != z;
    bool rebuild = rangeChanged || refreshCeilings;
    if (rebuild) {
        sunProjection.x = x;
        sunProjection.z = z;
        localCasters.clear();
        for (size_t i = 0; i < shadowCasters.size(); ++i) {
            const auto& caster = shadowCasters[i];
            if (std::abs(caster.x - x) <= questShadowHalfWidth + caster.extentX &&
                std::abs(caster.z - z) <= questShadowHalfWidth + caster.extentZ)
                localCasters.push_back(i);
        }
    }
    if (rebuild || shadowFrame != FrameCnt) {
        for (auto i : localCasters) {
            auto& caster = shadowCasters[i];
            const bool present = casterInRange(caster) && placementExists(caster.item, false);
            rebuild |= present != caster.present;
            caster.present = present;
        }
        shadowFrame = FrameCnt;
    }
    if (rebuild) {
        for (auto& mesh : meshes) mesh.casters.clear();
        for (auto i : localCasters) {
            const auto& caster = shadowCasters[i];
            if (!caster.present) continue;
            const auto& obj = caster.item.object;
            auto& mesh = meshes[caster.item.bridge < 0 ? facadeRenderModel(obj) : obj.type];
            mesh.casters.push_back(cityInstance(caster.item));
        }
    }
    static std::vector<ShadowPoint> ceilings;
    if (refreshCeilings) collectCeilings(int(x), int(z), ceilings);
    shadowMapActive = QuestRenderSunShadows(sunProjection, meshes.data(), meshes.size(), rebuild, farProjection, refreshFar,
                                          QuestCarShadowMesh(sunProjection), refreshCeilings ? &ceilings : nullptr);
}

void QuestDrawCity(const QuestEyeLights& lights, bool mirror) {
    waterCorners.clear();
    fadingGroups.clear();
    fadingFacades.sections.clear();
    fadingFacades.groupEnds.clear();
    const int radius = mirror ? 26 * MAP_CELL_SIZE : CityViewRadius(GameLevel);
    const int width = chunkSide * MAP_CELL_SIZE;
    const auto& center = DriveViewCentre();
    const int x = center.vx + units_across_halved, z = center.vz + units_down_halved;
    const int reach = radius + maxExtent;
    const int firstX = MAX(0, (x - reach) / width), lastX = MIN(chunksAcross - 1, (x + reach) / width);
    const int firstZ = MAX(0, (z - reach) / width), lastZ = MIN(chunksDown - 1, (z + reach) / width);
    auto within = [&](int px, int pz, int limit) {
        return withinRange(px, pz, center.vx, center.vz, limit);
    };
    for (int cz = firstZ; cz <= lastZ; cz++)
        for (int cx = firstX; cx <= lastX; cx++) {
            auto& chunk = chunks[cz * chunksAcross + cx];
            const VECTOR_NOPAD middle = {cx * width + width / 2 - units_across_halved, 0,
                                         cz * width + width / 2 - units_down_halved};
            if (!chunk.extent || !within(middle.vx, middle.vz, radius + chunk.extent) ||
                (!chunk.hasWater && !QuestSceneryInView(middle, chunk.extent)))
                continue;
            auto& selection = chunk.selections[mirror];
            if (selection.x != center.vx || selection.z != center.vz || selection.radius != radius) {
                selection.x = center.vx;
                selection.z = center.vz;
                selection.radius = radius;
                selection.objects.clear();
                selection.facades.clear();
                for (const auto& item : chunk.objects) {
                    const auto& obj = item.object;
                    if (within(obj.pos.vx, obj.pos.vz, radius + modelsInfo[obj.type].radius))
                        selection.objects.push_back(&item);
                }
                for (const auto& group : chunk.facades) {
                    // Keep the complete facade inside the ground and water coverage.
                    const int groupReach = radius - group.extent;
                    const int64_t dx = group.center.x - center.vx, dz = group.center.z - center.vz;
                    const int64_t distanceSquared = dx*dx + dz*dz;
                    const int hiddenRadius = groupReach - 256, solidRadius = groupReach - 24*256;
                    if (hiddenRadius <= 0 || distanceSquared >= int64_t(hiddenRadius)*hiddenRadius)
                        continue;
                    float distance = 0.f;
                    uint32_t opacity = citySolidFacade;
                    if (!mirror && (solidRadius < 0 || distanceSquared > int64_t(solidRadius)*solidRadius)) {
                        const float mx = dx/256.f, mz = dz/256.f;
                        distance = std::sqrt(mx*mx + mz*mz);
                        const float t = std::clamp((groupReach/256.f - distance - 1.f)/23.f, 0.f, 1.f);
                        opacity = std::lround(citySolidFacade * t*t*(3.f-2.f*t));
                    }
                    if (opacity) selection.facades.push_back({&group,distance,opacity});
                }
            }
            for (const Placement* item : selection.objects) addVisible(*item,0,mirror);
            for (const auto& facade : selection.facades) {
                if (facade.opacity == citySolidFacade) {
                    for (const auto& item : facade.group->sections) addVisible(item,facade.opacity,mirror);
                } else {
                    fadingGroups.push_back(facade);
                }
            }
        }
    std::stable_sort(fadingGroups.begin(), fadingGroups.end(), [](const FadingFacade& a, const FadingFacade& b) {
        return a.distance > b.distance;
    });
    for (const auto& facade : fadingGroups) {
        const auto first = fadingFacades.sections.size();
        for (const auto& item : facade.group->sections)
            addVisible(item, facade.opacity);
        if (fadingFacades.sections.size() > first)
            fadingFacades.groupEnds.push_back(fadingFacades.sections.size());
    }
    QuestPlaceTraffic(meshes.data() + firstTrafficModel);
    QuestRenderCityMeshes(meshes.data(), meshes.size(), waterModel, waterCorners, fadingFacades, lights);
}

void QuestDrawFadingFacades() {
    QuestBlendCityFacades(meshes.data(), fadingFacades);
}
