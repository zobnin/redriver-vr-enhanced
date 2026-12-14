#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <climits>
#include <chrono>
#include <vector>
#include "driver2.h"
#include "driver1/runtime/materials.h"
#include "streets.h"
#include "cabin_test.h"
#include "performance_mode.h"
#include "street_events.h"
#include "street_population.h"
#include "street_jobs.h"
#include "props.h"
#include "ambient_traffic.h"
#include "street_audio.h"
#include "scenery.h"
#include "world_quad.h"
#include "C/camera.h"
#include "C/cars.h"
#include "C/cell.h"
#include "C/debris.h"
#include "C/draw.h"
#include "C/dr2roads.h"
#include "C/event.h"
#include "C/main.h"
#include "C/map.h"
#include "C/mission.h"
#include "C/models.h"
#include "C/objcoll.h"
#include "C/players.h"
#include "C/pedest.h"
#include "C/motion_c.h"
#include "C/spool.h"
#include "C/system.h"
#include "C/texture.h"

namespace {
// A moving window of 12 m squares. Each square owns its objects and seed, so
// streaming order and stereo drawing cannot consume random numbers or game slots.
constexpr int side = 9, width = 3072;
constexpr float metre = 256.f, tau = 6.2831853f;
enum class Kind { leaf, paper, wrapper, bird };
struct Item {
    Kind kind{};
    float x{}, y{}, z{}, ground{}, homeX{}, homeZ{}, vx{}, vy{}, vz{}, angle{}, phase{}, scale{};
    int flight{}, rest{};
    bool awake{}, gone{};
};
// Fixed positions in render coordinates. The short walking segment is tested at population time.
struct Activity {
    VECTOR_NOPAD stop{}, approach{}, look{};
    unsigned seed{};
    bool conversation{};
    StreetJob job{};
};
struct Front {
    VECTOR_NOPAD base{};
    int nx{}, nz{}, feature{};
};
struct StreetProp { CELL_OBJECT object{}; bool loose{}; };
struct Block {
    int x{}, z{};
    bool ready{}, shore{}, entrance{}, park{}, avenue{};
    int districtFeatures{};
    Front front{};
    std::array<StreetProp,6> furniture{};
    int furnitureCount{};
    bool hasTree{};
    VECTOR_NOPAD tree{};
    std::array<Activity, 2> activities{};
    int activityCount{};
    VECTOR_NOPAD centre{}, coast{}, shops{}, industry{};
    VECTOR_NOPAD water{}, casino{};
    int count{};
    std::array<Item, 32> items;
};
std::array<Block, side * side> blocks;
struct ParkZone { int left, top, right, bottom; };
std::vector<ParkZone> parkZones;
uint32_t rideSeed = uint32_t(std::chrono::steady_clock::now().time_since_epoch().count()), ticks;
bool enabled;
float windPhase, windStrength;
unsigned nextStreetCue;
struct RailCar {
    const EVENT *event{};
    int x{}, z{};
};
std::array<RailCar, 32> lastCars;
struct Random {
    uint32_t state;
    uint32_t next() {
        state += 0x9e3779b9;
        uint32_t v = state;
        v = (v ^ (v >> 16)) * 0x21f0aaadu;
        v = (v ^ (v >> 15)) * 0x735a2d97u;
        return v ^ (v >> 15);
    }
    float unit() { return (next() >> 8) / 16777216.f; }
    int offset(int radius) { return int(next() % unsigned(radius * 2 + 1)) - radius; }
};
int floorDiv(int x, int size) { return x >= 0 ? x / size : -1 - (-1 - x) / size; }
int slot(int x) { return (x % side + side) % side; }
struct Surface {
    int type = -1, y{};
    bool wet() const { return type == SURF_WATER || type == SURF_DEEPWATER; }
    bool verge() const {
        return type == SURF_CONCRETE || type == SURF_GRASS || type == SURF_ALLEY || type == SURF_SAND;
    }
};
Surface surface(int x, int z, int renderY) {
    if (!QuestRoadMapResidentAt(x, z))
        return {};
    VECTOR pos{x, -renderY, z};
    auto *plane = QuestStaticGroundCell(&pos);
    Surface ground;
    if (plane)
        ground = {plane->surface, -sdHeightOnPlane(&pos, plane)};
    if (GameLevel == 1 && plane && !ground.wet() && QuestHavanaOpenWater(x,z,ground.y))
        ground.type = SURF_WATER;
    return ground;
}

enum Feature { treeFeature = 1, waterFeature = 2, casinoFeature = 4, coastFeature = 8, shopsFeature = 16, industryFeature = 32, tramTrackFeature = 64 };
struct Material {
    int page, palette, feature;
};
std::vector<Material> materials;
std::array<int8_t, MAX_MODEL_SLOTS> modelFeatures;
std::array<Front, MAX_MODEL_SLOTS> modelFronts;
void rememberFront(Front& front, MODEL* model, const PL_POLYFT4& f, int feature) {
    if (!(feature & (shopsFeature | industryFeature | casinoFeature)))
        return;
    if (model->instance_number < -1 || model->instance_number >= num_models_in_pack)
        return;
    const auto* geo = model->instance_number == -1 ? model : modelpointers[model->instance_number];
    const unsigned ids[] = {f.v0, f.v1, f.v2, f.v3};
    if (!geo || *std::max_element(ids, ids + 4) >= geo->num_vertices)
        return;
    const auto* v = GET_MODEL_DATA(SVECTOR, model, vertices);
    for (int k = 0; k < 4; ++k) {
        const auto &a = v[ids[k]], &b = v[ids[(k + 1) % 4]], &c = v[ids[(k + 2) % 4]];
        if (a.vy != b.vy || c.vy - a.vy < 220 || (front.feature && c.vy <= front.base.vy))
            continue;
        const float dx = b.vx - a.vx, dz = b.vz - a.vz, width = std::hypot(dx, dz);
        if (width < 250)
            continue;
        front = {{(a.vx + b.vx) / 2, c.vy, (a.vz + b.vz) / 2},
                 int(std::lround(ONE * dz / width)),
                 int(std::lround(-ONE * dx / width)),
                 feature};
    }
}
void registerMaterial(const char *name, int feature) {
    int page, palette;
    if (GetTEXINFName(const_cast<char*>(name), &page, &palette))
        materials.push_back({page, palette, feature});
}
int features(int type) {
    auto *m = modelpointers[type];
    if (!m || !m->num_polys)
        return 0; // A streamed model may arrive later.
    if (modelFeatures[type] >= 0)
        return modelFeatures[type];
    int flags = QuestTreeSprite(m) ? treeFeature : 0;
    const auto *cursor = GET_MODEL_DATA(unsigned char, m, poly_block);
    for (int i = 0; i < m->num_polys; ++i) {
        const auto *f = reinterpret_cast<const PL_POLYFT4 *>(cursor);
        int k = *cursor & 31;
        if (!PolySizes[k])
            break;
        cursor += PolySizes[k];
        if ((k | 1) != 11 && (k | 1) != 21 && (k | 1) != 23)
            continue;
        for (int j = 0; j < int(materials.size()); ++j)
            if (f->texture_set == materials[j].page && f->texture_id == materials[j].palette) {
                flags |= materials[j].feature;
                if (k & 1) rememberFront(modelFronts[type], m, *f, materials[j].feature);
            }
    }
    // Rio also uses its beach sand texture on vertical scenery away from the shore.
    if (GameLevel == 3 && !(m->shape_flags & SHAPE_FLAG_TILE))
        flags &= ~coastFeature;
    modelFeatures[type] = flags;
    return flags;
}
bool scanBlock(Block &b, int &tx, int &tz) {
    const int bx = b.x, bz = b.z;
    const int firstX = (bx * width + units_across_halved) / MAP_CELL_SIZE;
    const int firstZ = (bz * width + units_down_halved) / MAP_CELL_SIZE;
    int bestTree = width * width, bestWater = bestTree, bestCasino = bestTree;
    int bestCoast = bestTree, bestShops = bestTree, bestIndustry = bestTree;
    for (int cz = firstZ; cz <= firstZ + 2; ++cz)
        for (int cx = firstX; cx <= firstX + 2; ++cx) {
            if (cx < 0 || cz < 0 || cx >= cells_across || cz >= cells_down)
                continue;
            CELL_ITERATOR it{};
            for (auto *p = GetFirstPackedCop(cx, cz, &it, 0); p; p = GetNextPackedCop(&it)) {
                int type = (p->value >> 6) | ((p->pos.vy & 1) << 10);
                if (type >= num_models_in_pack || type >= MAX_MODEL_SLOTS)
                    continue;
                int flags = features(type);
                if (!flags)
                    continue;
                CELL_OBJECT obj{};
                QuickUnpackCellObject(p, &it.nearCell, &obj);
                const int dx = obj.pos.vx - bx * width, dz = obj.pos.vz - bz * width;
                if (dx < 0 || dz < 0 || dx >= width || dz >= width)
                    continue;
                int d = (dx - width / 2) * (dx - width / 2) + (dz - width / 2) * (dz - width / 2);
                auto anchor = [&](int feature, int& best, VECTOR_NOPAD& point) {
                    if ((flags & feature) && d < best) {
                        best = d;
                        point = obj.pos;
                        b.districtFeatures |= feature;
                    }
                };
                const auto& front = modelFronts[type];
                if (front.feature && (!b.front.feature || (front.feature & casinoFeature))) {
                    const auto& m = matrixtable[obj.yang].m;
                    auto rotate = [&](int row, int x, int z) { return FIXED(m[row][0] * x + m[row][2] * z); };
                    b.front = {{obj.pos.vx + rotate(0, front.base.vx, front.base.vz), obj.pos.vy + front.base.vy,
                                obj.pos.vz + rotate(2, front.base.vx, front.base.vz)},
                               rotate(0, front.nx, front.nz),
                               rotate(2, front.nx, front.nz),
                               front.feature};
                }
                anchor(coastFeature, bestCoast, b.coast);
                anchor(shopsFeature, bestShops, b.shops);
                anchor(industryFeature, bestIndustry, b.industry);
                if ((flags & treeFeature) && d < bestTree) {
                    bestTree = d;
                    tx = obj.pos.vx;
                    tz = obj.pos.vz;
                }
                if ((flags & waterFeature) && d < bestWater) {
                    bestWater = d;
                    b.shore = true;
                    b.water = obj.pos;
                }
                if ((flags & casinoFeature) && d < bestCasino) {
                    bestCasino = d;
                    b.entrance = true;
                    b.casino = obj.pos;
                    b.casino.vy -= 260;
                }
            }
        }
    return bestTree < width * width;
}

bool makeActivity(Activity& activity, int x, int z, int y, int dx, int dz, VECTOR_NOPAD look, unsigned seed) {
    VECTOR_NOPAD ends[2];
    int lastY = y;
    const int steps = std::max(1, int(std::ceil(std::hypot(float(dx), float(dz)) / 80.f)));
    for (int step = 0; step <= steps; ++step) {
        const int px = x + dx * step / steps, pz = z + dz * step / steps;
        int height;
        if (!QuestPedFooting(px, pz, lastY, true, height) || std::abs(height - lastY) > (step ? 50 : 300))
            return false;
        if (step == 0 || step == steps)
            ends[step == steps] = {px, height - 130, pz};
        lastY = height;
    }
    if (QuestHasCity() && QuestTraceBuildingWalls(ends[0], ends[1]).fraction < 1.f)
        return false;
    activity = {ends[0], ends[1], look, seed};
    return true;
}

// Check the whole space between the two people as well as their footing.
bool placeConversation(Block& b, int x, int z, int y, int dx, int dz, unsigned seed) {
    Activity span;
    if (!makeActivity(span, x - dx, z - dz, y, 2 * dx, 2 * dz, {}, seed))
        return false;
    b.activities[0] = {span.stop, span.stop, span.approach, seed, true};
    b.activities[1] = {span.approach, span.approach, span.stop, seed + 7919u, true};
    b.activityCount = 2;
    return true;
}

bool nearbyRoad(int x, int z, int y, VECTOR_NOPAD& road) {
    for (int radius : {480, 900, 1500}) {
        for (int angle = 0; angle < 4096; angle += 512) {
            const int px = x + FIXED(radius * RSIN(angle)), pz = z + FIXED(radius * RCOS(angle));
            const auto g = surface(px, pz, y);
            if (g.type >= 32 && std::abs(g.y - y) < 150) {
                road = {px, g.y, pz};
                return true;
            }
        }
    }
    return false;
}

bool placeJob(Block& b, StreetJob job, int x, int z, int y, int dx, int dz, unsigned seed) {
    VECTOR_NOPAD look{x + dx, y, z + dz};
    if (job == StreetJob::hitchhiker) {
        if (!nearbyRoad(x, z, y, look))
            return false;
        const int a = ratan2(look.vx - x, look.vz - z);
        dx = FIXED(66 * RSIN(a));
        dz = FIXED(66 * RCOS(a));
    } else if (job == StreetJob::angler) {
        bool found = false;
        for (int radius : {480, 850, 1400}) {
            for (int i = 0; i < 8 && !found; i++) {
                const int angle = (int(seed & 7) + i) * 512;
                const int px = x + FIXED(radius * RSIN(angle)), pz = z + FIXED(radius * RCOS(angle));
                if (!surface(px, pz, y).wet())
                    continue;
                const int waterY = int(QuestTrafficWaterY(px, pz));
                if (std::abs(waterY - y) > 1050)
                    continue;
                look = {px, waterY, pz};
                found = true;
            }
            if (found)
                break;
        }
        if (!found)
            return false;
        dx = dz = 0;
    } else if (job == StreetJob::porter) {
        // Put parcels to the side of the clear walking lane at both ends.
        look = {x + dz, y, z - dx};
        dx *= 5;
        dz *= 5;
    } else if (job == StreetJob::photographer) {
        if (b.shore)
            look = b.water;
        else if (b.entrance)
            look = b.casino;
        else if (b.front.feature)
            look = b.front.base;
        dx = -dx;
        dz = -dz;
    } else {
        VECTOR_NOPAD road;
        if (nearbyRoad(x, z, y, road)) {
            // A positive local-X broom stroke then pushes towards the kerb.
            look = {x + (road.vz - z), y, z - (road.vx - x)};
        } else if (!b.front.feature && !b.park)
            return false;
        dx = dz = 0;
    }
    auto& a = b.activities[0];
    if (!makeActivity(a, x, z, y, dx, dz, look, seed))
        return false;
    if (job == StreetJob::porter) {
        for (const auto& end : {a.stop, a.approach}) {
            Activity space;
            const int ox = look.vx - x, oz = look.vz - z;
            if (!makeActivity(space, end.vx, end.vz, end.vy + 130, ox, oz, {}, seed))
                return false;
        }
    }
    a.job = job;
    b.activityCount = 1;
    return true;
}

bool pavementActivity(Block& b, int y, unsigned seed, StreetJob job) {
    // Sample inside both halves of each four-metre road-map cell. A sidewalk
    // can occupy only a narrow strip of a cell shared with the carriageway.
    const int start = seed % 36;
    const int angle = int(seed & 2047);
    const int dx = FIXED(170 * RSIN(angle)), dz = FIXED(170 * RCOS(angle));
    for (int i = 0; i < 36; ++i) {
        const int cell = (start + 7 * i) % 36;
        const int x = b.x * width + (cell % 6) * 512 + 256;
        const int z = b.z * width + (cell / 6) * 512 + 256;
        const auto g = surface(x, z, y);
        const bool workGround = job == StreetJob::angler || job == StreetJob::photographer ||
                                (job == StreetJob::sweeper && (g.type == SURF_CONCRETE || g.type == SURF_ALLEY)) ||
                                (job == StreetJob::porter && g.type == SURF_ALLEY);
        if (job != StreetJob::none && (g.type == 12 || (workGround && g.verge())) &&
            placeJob(b, job, x, z, g.y, dx, dz, seed))
            return true;
        if (job == StreetJob::none && g.type == 12 &&
            (placeConversation(b, x, z, g.y, dx, dz, seed) || placeConversation(b, x, z, g.y, -dz, dx, seed)))
            return true;
    }
    return false;
}

void placeActivities(Block& b, int x, int z, const Surface& ground, Random rng) {
    auto f = b.front;
    // Keep meeting places tied to the street across rides. Other visits and litter use the ride seed.
    Random places{uint32_t(b.x) * 2246822519u ^ uint32_t(b.z) * 3266489917u ^ uint32_t(GameLevel + 1)};
    const unsigned scene = places.next();
    const bool venue = f.feature & (shopsFeature | casinoFeature);
    StreetJob job = StreetJob::none;
    const unsigned choice = (scene >> 12) % 6;
    if ((b.shore || (b.districtFeatures & coastFeature)) && GameLevel != 2)
        job = choice < 4 ? StreetJob::angler : StreetJob::photographer;
    else if ((b.districtFeatures & industryFeature) || (choice < 2 && (ground.type == SURF_ALLEY || venue)))
        job = StreetJob::porter;
    else if ((b.park || b.entrance || (b.avenue && GameLevel == 0)) && choice < 3)
        job = StreetJob::photographer;
    else if (scene % 3 == 0 || (venue && choice == 3))
        job = choice % 2 == 0 ? StreetJob::sweeper : StreetJob::hitchhiker;
    if (job == StreetJob::porter && f.feature) {
        const int x = f.base.vx + FIXED(340 * f.nx), z = f.base.vz + FIXED(340 * f.nz);
        const int dx = FIXED(170 * f.nz), dz = -FIXED(170 * f.nx);
        if (placeJob(b, job, x, z, f.base.vy, dx, dz, scene) || placeJob(b, job, x, z, f.base.vy, -dx, -dz, scene))
            return;
    }
    if (job != StreetJob::none && pavementActivity(b, ground.y, scene, job))
        return;
    if ((venue && GameLevel == 1) || scene % 3 != 0) {
        if (venue && placeConversation(b, f.base.vx + FIXED(360 * f.nx), f.base.vz + FIXED(360 * f.nz), f.base.vy,
                                       FIXED(170 * f.nz), -FIXED(170 * f.nx), scene))
            return;
        if (pavementActivity(b, ground.y, scene, StreetJob::none))
            return;
    }
    const bool pair = f.feature & casinoFeature;
    int standX = x, standZ = z, nx = 0, nz = ONE;
    VECTOR_NOPAD look{};
    if (f.feature) {
        nx = f.nx;
        nz = f.nz;
        // Stand outside the actual textured wall, even when its model origin lies deep inside the block.
        standX = f.base.vx + FIXED(300 * nx);
        standZ = f.base.vz + FIXED(300 * nz);
        look = f.base;
    } else if (b.shore && (ground.verge() || ground.type == 12)) {
        const int dx = x - b.water.vx, dz = z - b.water.vz;
        const float gap = std::hypot(float(dx), float(dz));
        if (gap < 128 || gap > 2400)
            return;
        nx = int(ONE * dx / gap);
        nz = int(ONE * dz / gap);
        look = b.water;
    } else if (b.park && rng.next() % 4 == 0) {
        look = {x + rng.offset(800), ground.y, z + 800};
    } else
        return;
    const unsigned visitSeed = rng.next();
    for (int i = 0; i < (pair ? 2 : 1); ++i) {
        const int side = i ? -1 : 1;
        const int offset = pair ? side * 150 : 0;
        const int px = standX + FIXED(offset * nz), pz = standZ - FIXED(offset * nx);
        const int distance = side * (310 + int(rng.next() % 170));
        auto& a = b.activities[b.activityCount];
        if (makeActivity(a, px, pz, f.feature ? f.base.vy : ground.y, FIXED(distance * nz), -FIXED(distance * nx),
                         look, visitSeed + i * 7919))
            ++b.activityCount;
    }
}

enum PropModel { bin, box, barrel };
std::array<int, 3> streetModel;
// The model-name lump is reused after loading. The breakable-object table
// retains its resolved model slots throughout the ride.
int streetModelIndex(const char* name) {
    for (const auto* s = smashable; s->name; ++s)
        if (!strcmp(s->name, name))
            return s->modelIdx;
    return -1;
}
int binModel() {
    const int id = streetModel[bin];
    return id >= 0 && modelpointers[id]->num_polys ? id : streetModel[barrel];
}
bool addFurniture(Block& b, int type, int x, int y, int z, int yaw) {
    if (type < 0 || b.furnitureCount == int(b.furniture.size()))
        return false;
    auto* model = modelpointers[type];
    if (!model || !model->num_vertices || !model->num_polys)
        return false;
    const auto ground = surface(x, z, y);
    if (!(ground.type == 12 || ground.type == SURF_ALLEY || ground.type == SURF_CONCRETE) ||
        std::abs(ground.y - y) > 200)
        return false;
    const int radius = std::clamp(int(model->bounding_sphere), 80, 180);
    for (const auto& d : {XZPAIR{radius, 0}, XZPAIR{-radius, 0}, XZPAIR{0, radius}, XZPAIR{0, -radius}}) {
        auto edge = surface(x + d.x, z + d.z, ground.y);
        if (edge.type < 0 || edge.wet() || edge.type >= 32 || std::abs(edge.y - ground.y) > 28)
            return false;
    }
    VECTOR test{x, 80 - ground.y, z};
    if (!CellEmpty(&test, radius, true))
        return false;
    for (int i = 0; i < b.activityCount; ++i) {
        const auto& a = b.activities[i];
        if (x > std::min(a.stop.vx, a.approach.vx) - 220 && x < std::max(a.stop.vx, a.approach.vx) + 220 &&
            z > std::min(a.stop.vz, a.approach.vz) - 220 && z < std::max(a.stop.vz, a.approach.vz) + 220)
            return false;
    }
    for (int i = 0; i < b.furnitureCount; ++i) {
        const auto& placed = b.furniture[i].object.pos;
        if (std::hypot(float(placed.vx - x), float(placed.vz - z)) < 2 * radius)
            return false;
    }
    const auto* verts = GET_MODEL_DATA(SVECTOR, model, vertices);
    int bottom = verts[0].vy;
    for (int i = 1; i < model->num_vertices; ++i)
        bottom = std::max(bottom, int(verts[i].vy));
    auto& o = b.furniture[b.furnitureCount++].object;
    o.pos = {x, ground.y - bottom, z};
    o.type = type;
    o.yang = yaw & 63;
    return true;
}

void furnishBlock(Block& b, int y, Random rng) {
    const auto& f = b.front;
    const int initialCount = b.furnitureCount;
    // At most three pieces per pass. The second pass must also avoid props
    // accepted by the first, so run all candidates through addFurniture.
    const auto place = [&](int type, int x, int y, int z, int yaw) {
        return b.furnitureCount < initialCount + 3 && addFurniture(b, type, x, y, z, yaw);
    };
    if ((f.feature & (shopsFeature | casinoFeature)) && rng.next() % 4 != 0) {
        const int side = rng.next() & 1 ? 1 : -1;
        for (int offset : {540, -540, 370, -370}) {
            const int x = f.base.vx + FIXED(235 * f.nx + side * offset * f.nz);
            const int z = f.base.vz + FIXED(235 * f.nz - side * offset * f.nx);
            if (place(binModel(), x, f.base.vy, z, ratan2(f.nx, f.nz) >> 6))
                break;
        }
    }
    // Some storefronts have no textured ground-floor quad. Use the
    // pavement beside their model origin as a second choice. Shops own bins
    // by block even if the facade itself extends across a block boundary.
    const bool wantBin =
        b.furnitureCount == initialCount && ((b.districtFeatures & shopsFeature) || (b.avenue && rng.next() % 7 == 0));
    const bool industrial = b.districtFeatures & industryFeature;
    const int start = rng.next() % 36;
    bool placedBin = !wantBin, placedCrates = rng.next() % 3 == 0;
    for (int j = 0; j < 36 && !(placedBin && placedCrates); ++j) {
        const int k = (start + 7 * j) % 36;
        const int x = b.x * width + 256 + (k % 6) * 512, z = b.z * width + 256 + (k / 6) * 512;
        const auto g = surface(x, z, y);
        if (!placedBin && g.type == 12 &&
            (!(b.districtFeatures & shopsFeature) ||
             std::hypot(float(x - b.shops.vx), float(z - b.shops.vz)) < 2000))
            placedBin = place(binModel(), x, g.y, z, rng.next() % 64);
        if (placedCrates || (g.type != SURF_ALLEY && !(industrial && (g.type == SURF_CONCRETE || g.type == 12))))
            continue;
        if (!place(streetModel[box], x, g.y, z, rng.next() % 64))
            continue;
        if (rng.next() % 3)
            place(streetModel[box], x + 265, g.y, z + 80, rng.next() % 64);
        if (rng.next() % 3 == 0)
            place(streetModel[barrel], x - 270, g.y, z + 40, rng.next() % 64);
        placedCrates = true;
    }
}

void populate(Block& b, int bx, int bz) {
    b = {};
    b.x = bx;
    b.z = bz;
    Random rng{rideSeed ^ uint32_t(bx) * 2246822519u ^ uint32_t(bz) * 3266489917u};
    int x = bx * width + width / 2 + rng.offset(730), z = bz * width + width / 2 + rng.offset(730);
    int tx = x, tz = z;
    bool tree = scanBlock(b, tx, tz);
    if (tree) {
        b.hasTree = true;
        b.tree = {tx, surface(tx, tz, camera_position.vy).y - 400, tz};
        x = tx + rng.offset(360);
        z = tz + rng.offset(360);
    }
    const int eyeY = StreetPopulationFollowsPlayer() ? -MainPlayer.pos[1] : camera_position.vy;
    Surface ground = surface(x, z, eyeY);
    if (ground.type < 0)
        return; // A pending stream will be retried.
    b.ready = true;
    b.centre = {x,ground.y,z};
    const int road = ground.type - 32;
    b.avenue = IS_JUNCTION_SURFACE(road) ||
               (IS_STRAIGHT_SURFACE(road) && ROAD_WIDTH_IN_LANES(GET_STRAIGHT(road)) >= 4) ||
               (IS_CURVED_SURFACE(road) && ROAD_WIDTH_IN_LANES(GET_CURVE(road)) >= 4);
    bool kerb = false;
    constexpr int directions[][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    for (auto &offset : directions) {
        int nx = x + offset[0] * 1024, nz = z + offset[1] * 1024;
        Surface neighbor = surface(nx, nz, eyeY);
        if (ground.type == SURF_GRASS && (tree || neighbor.type == SURF_GRASS)) b.park = true;
        if (b.shore && ground.wet() && neighbor.verge()) {
            x = nx;
            z = nz;
            ground = neighbor;
            break;
        }
        if (ground.verge() && neighbor.type >= 32)
            kerb = true;
        if (ground.type >= 32 && neighbor.verge()) {
            kerb = true;
            x = nx;
            z = nz;
            ground = neighbor;
            break;
        }
    }
    placeActivities(b, x, z, ground, rng);
    const auto& population = RideStreetPopulation();
    if (population.density == 0)
        return;
    const unsigned blockSeed = rng.state;
    const int furniturePasses = population.count(1, blockSeed);
    for (int pass = 0; pass < furniturePasses; ++pass)
        furnishBlock(b, ground.y, {blockSeed ^ (0x9e3779b9u * unsigned(pass))});
    const int itemLimit = population.count(16, blockSeed);
    if (b.activityCount && b.activities[0].job == StreetJob::sweeper) {
        const auto& a = b.activities[0];
        const int angle = ratan2(a.look.vx - a.stop.vx, a.look.vz - a.stop.vz);
        const float fx = RSIN(angle) / float(ONE), fz = RCOS(angle) / float(ONE);
        const int litter = population.count(8, blockSeed);
        for (int i = 0; i < litter; i++) {
            const int along = 70 + rng.offset(35), across = i < 4 ? 64 + rng.offset(14) : rng.offset(92);
            const int px = int(a.stop.vx + fx * along - fz * across),
                      pz = int(a.stop.vz + fz * along + fx * across);
            const auto g = surface(px, pz, a.stop.vy + 130);
            if (!(g.verge() || g.type == 12) || std::abs(g.y - a.stop.vy - 130) > 50)
                continue;
            auto& item = b.items[b.count++];
            item.kind = i % 3 ? Kind::leaf : Kind::paper;
            item.x = item.homeX = px;
            item.z = item.homeZ = pz;
            item.y = item.ground = g.y - 5;
            item.scale = .6f + rng.unit() * .35f;
            item.angle = rng.unit() * tau;
            item.phase = rng.unit() * tau;
        }
    }
    if (!ground.verge())
        return;
    bool green = ground.type == SURF_GRASS || ground.type == SURF_SAND;
    const bool frontage = b.districtFeatures & (shopsFeature | industryFeature);
    if (!tree && !kerb && !green && !b.shore && !frontage && ground.type != SURF_ALLEY) return;
    auto spawn = [&](Kind kind, int spread) {
        int px = x + rng.offset(spread), pz = z + rng.offset(spread);
        Surface g = surface(px, pz, ground.y);
        if (!g.verge() || std::abs(g.y - ground.y) > 150 || b.count >= itemLimit)
            return;
        VECTOR test{px, -g.y + 55, pz};
        if (!CellAtPositionEmpty(&test, 35))
            return;
        Item &it = b.items[b.count++];
        it.kind = kind;
        it.x = it.homeX = px;
        it.z = it.homeZ = pz;
        it.y = it.ground = g.y - 5;
        it.angle = rng.unit() * tau;
        it.phase = rng.unit() * tau;
        it.scale = .72f + .6f * rng.unit();
    };
    int bits = tree ? 6 + int(rng.next() % 5) : (kerb || frontage ? 3 + int(rng.next() % 5) : 2 + int(rng.next() % 3));
    bits = population.count(bits, blockSeed);
    for (int i = 0; i < bits; ++i) {
        const float choice = rng.unit();
        Kind kind =
            choice < (tree ? .83f : .27f) ? Kind::leaf : (choice > .82f ? Kind::wrapper : Kind::paper);
        spawn(kind, tree ? 860 : 690);
    }
    if ((green || b.shore) && rng.unit() < (b.shore ? .34f : .15f)) {
        int flock = population.count(2 + int(rng.next() % 3), blockSeed);
        for (int i = 0; i < flock; ++i)
            spawn(Kind::bird, 650);
    }
}

struct Wake {
    float x, y, z, vx, vz, speed;
    bool horn, sharpTurn;
};
std::array<Wake, MAX_CARS> traffic;
int moving;
void gatherTraffic(bool horn) {
    moving = 0;
    for (int i = 0; i < MAX_CARS; ++i) {
        auto &c = car_data[i];
        if (c.controlType == CONTROL_TYPE_NONE)
            continue;
        bool honking = horn && i == MainPlayer.playerCarId;
        const float vx = c.st.n.linearVelocity[0] / float(ONE), vz = c.st.n.linearVelocity[2] / float(ONE);
        float speed = hypotf(vx, vz);
        if (honking || speed > 24.f)
            traffic[moving++] = {float(c.hd.where.t[0]),
                                 -float(c.hd.where.t[1]),
                                 float(c.hd.where.t[2]),
                                 vx,
                                 vz,
                                 speed,
                                 honking,
                                 std::abs(c.wheel_angle) > 260 && speed > 36.f};
    }
}
void disturb(Item &it) {
    for (int i = 0; i < moving; ++i) {
        const Wake &car = traffic[i];
        const float dx = it.x - car.x, dz = it.z - car.z;
        if (fabsf(it.y - car.y) > 750)
            continue;
        const float d2 = dx * dx + dz * dz;
        if (it.kind == Kind::bird) {
            const float radius =
                car.horn ? 5100.f : std::min(3000.f, car.speed * (car.sharpTurn ? 30.f : 21.f));
            if (it.flight || it.rest || (!car.horn && !car.sharpTurn && car.speed < 56.f) ||
                d2 >= radius * radius)
                continue;
            it.flight = 1;
            it.angle = atan2f(dx, dz) + .38f * sinf(it.phase);
            return;
        }
        constexpr float radius = 1130.f;
        if (it.rest || d2 >= radius * radius || car.speed < 28.f)
            continue;
        const float dist = sqrtf(d2), push = std::min(car.speed, 190.f) * (1.f - dist / radius);
        if (push < 4.f)
            continue;
        it.awake = true;
        it.rest = 16;
        it.vx += .13f * car.vx + .21f * push * dx / std::max(dist, 1.f);
        it.vz += .13f * car.vz + .21f * push * dz / std::max(dist, 1.f);
        it.vy = -std::min(24.f, 4.f + .22f * push) * it.scale;
        return;
    }
}
void step(Item &it, float gust) {
    if (it.gone)
        return;
    if (it.rest)
        --it.rest;
    disturb(it);
    if (it.kind == Kind::bird) {
        if (!it.flight)
            return;
        // A short climb, a bank back towards the flock's original perch, then landing.
        const int age = it.flight++;
        const float dx = it.homeX - it.x, dz = it.homeZ - it.z, dist = hypotf(dx, dz);
        float height = std::min(1.f, age / 50.f) * 790.f * it.scale;
        const int turn = 74 + int(it.phase * 4);
        if (age > turn) {
            const float heading = atan2f(dx, dz);
            it.angle += std::clamp(remainderf(heading - it.angle, tau), -.075f, .075f);
            height *= std::min(1.f, dist / 1400.f);
            if (dist < 46.f) {
                it.x = it.homeX;
                it.z = it.homeZ;
                it.y = it.ground;
                it.flight = 0;
                it.rest = 150;
                return;
            }
        }
        const float speed = (age > turn ? std::clamp(dist * .09f, 12.f, 44.f) : 40.f) * it.scale;
        it.x += sinf(it.angle) * speed;
        it.z += cosf(it.angle) * speed;
        it.y += (it.ground - height - it.y) * .14f;
        return;
    }
    if (!it.awake) {
        if (gust < .84f || ((ticks + int(it.phase * 87)) % 93) != 0)
            return;
        it.awake = true;
        it.vx = 3 + gust * 4;
        it.vz = 2;
        it.vy = -4 * it.scale;
    }
    float nx = it.x + it.vx, nz = it.z + it.vz;
    Surface g = surface(int(nx), int(nz), int(it.y));
    if (g.type < 0 || (!g.wet() && fabsf(float(g.y) - it.ground) > 110)) {
        it.vx = it.vz = 0;
    } else {
        it.x = nx;
        it.z = nz;
        if (g.wet()) {
            it.gone = true;
            return;
        }
        it.ground = g.y - 5;
    }
    it.y += it.vy;
    it.vy = std::min(it.vy + .64f, 8.f);
    if (it.y >= it.ground) {
        it.y = it.ground;
        it.vy = 0;
        it.vx *= .74f;
        it.vz *= .74f;
        it.awake = fabsf(it.vx) + fabsf(it.vz) > 1.1f;
    } else {
        const float swirl = sinf(.16f * ticks + it.phase);
        it.vx = .965f * it.vx + .5f * gust;
        it.vz = .96f * it.vz + .8f * swirl;
        it.angle += .08f + .035f * swirl;
    }
}

struct Nearest {
    float x{}, y{}, z{}, d2{}, speed{};
    explicit Nearest(float metres) : d2(metres * metres * metre * metre) {}
    void offer(float px, float py, float pz, float velocity = 0) {
        float dx = px - camera_position.vx, dz = pz - camera_position.vz, dy = py - camera_position.vy;
        float dd = dx * dx + dy * dy + dz * dz;
        if (dd < d2) {
            d2 = dd;
            x = px;
            y = py;
            z = pz;
            speed = velocity;
        }
    }
    void sound(StreetSound effect, float range, float level, float pitch) const {
        const float fade = std::max(0.f, 1.f - sqrtf(d2) / (range * metre));
        QuestStreetSound(effect, x, y, z, level * fade * fade, pitch);
    }
};
void districtSounds(const Nearest &sea, const Nearest &casino) {
    const bool night = gTimeOfDay == TIME_NIGHT;
    sea.sound(StreetSound::water, 38, GameLevel == 3 ? .36f : .25f,
                GameLevel == 3 ? .84f : (night ? .89f : 1.f));
    Nearest train(150);
    int index = 0;
    for (auto *ev = QuestNextElTrain(nullptr); ev && index < int(lastCars.size());
         ev = QuestNextElTrain(ev)) {
        auto &last = lastCars[index++];
        float speed = last.event == ev ? hypotf(ev->position.vx - last.x, ev->position.vz - last.z) : 0.f;
        if (speed > 1.f && speed < 300.f)
            train.offer(ev->position.vx, ev->position.vy, ev->position.vz, speed);
        last = {ev, ev->position.vx, ev->position.vz};
    }
    train.sound(StreetSound::railway, 150, .37f, .77f + std::min(150.f, train.speed) * .003f);
    casino.sound(StreetSound::casino, 37, night ? .36f : .19f, 1.f);
}

struct Point {
    float x, y, z;
};
void drawItem(const Item &it) {
    if (it.gone)
        return;
    const VECTOR_NOPAD pos{int(it.x), int(it.y), int(it.z)};
    if (!QuestEyeSphereInView(pos, 130))
        return;
    float sn = sinf(it.angle) * it.scale, cs = cosf(it.angle) * it.scale;
    const auto &m = inv_camera_matrix.m;
    const float ox = it.x - camera_position.vx, oy = it.y - camera_position.vy,
                oz = it.z - camera_position.vz;
    const int intensity = std::clamp(NightAmbient, 20, 128);
    auto face = [&](Point a, Point b, Point c, Point d, int colour, bool textured = false) {
        QuestEyePoint eye[4];
        Point local[] = {a, b, c, d};
        for (int i = 0; i < 4; ++i) {
            auto v = local[i];
            float x = ox + cs * v.x + sn * v.z, y = oy + v.y * it.scale, z = oz + cs * v.z - sn * v.x;
            auto axis = [&](int row) { return (m[row][0] * x + m[row][1] * y + m[row][2] * z) / ONE; };
            eye[i] = {axis(0), axis(1), axis(2)};
        }
        auto &q = QuestAddWorldQuad(current->ot + std::clamp(int(eye[0].z / 8), 1, OTSIZE - 3));
        std::copy_n(eye, 4, q.points);
        q.tpage = textured ? litter_texture.tpageid : questFlatPage;
        q.clut = textured ? litter_texture.clutid : 0;
        if (textured) {
            const auto &t = litter_texture.coords;
            const unsigned char uv[][2] = {{t.u0, t.v0}, {t.u1, t.v1}, {t.u3, t.v3}, {t.u2, t.v2}};
            memcpy(q.uv, uv, sizeof(uv));
        }
        q.tag.pad0 = (colour & 255) * intensity / 96;
        q.tag.pad1 = ((colour >> 8) & 255) * intensity / 96;
        q.tag.pad2 = ((colour >> 16) & 255) * intensity / 96;
    };
    if (it.kind == Kind::bird) {
        const float bob = it.flight ? 0.f : 3.f * sinf(ticks * .10f + it.phase);
        Point tail{0, -21, -43}, chest{0, -37, 20}, left{-15, -22, -1}, right{15, -22, -1}, belly{0, -4, 0};
        face(tail, left, chest, right, 0x756453);
        face(tail, belly, chest, left, 0x5f564a);
        face(tail, right, chest, belly, 0x655b50);
        face({-9, -34, 11}, {-7, -53 + bob, 20}, {4, -46 + bob, 34}, {9, -33, 15}, 0x4f4b47);
        face({4, -46 + bob, 34}, {-7, -53 + bob, 20}, {8, -50 + bob, 23}, {13, -43 + bob, 27}, 0x71665b);
        if (it.flight) {
            float wing = 45.f * sinf(it.flight * .66f + it.phase);
            for (float sign : {-1.f, 1.f})
                face({sign * 8, -25, -18}, {sign * 12, -32, 14}, {sign * 62, -22 + wing, 3},
                     {sign * 79, -14 + wing, -27}, 0x6d645b);
        }
    } else {
        float tilt = std::min(1.f, (it.ground - it.y) / 90.f) * sinf(ticks * .18f + it.phase);
        if (it.kind == Kind::leaf) {
            const int colour = it.phase < 3.f ? 0x304b71 : 0x304f54;
            face({0, -2, 26}, {-11, 0, 2}, {0, tilt * 15, -24}, {9, -2, -1}, colour);
        } else if (it.kind == Kind::paper) {
            face({-24, -2, 31}, {23, tilt * 25, 28}, {25, 3, -32}, {-22, -4, -30}, 0x909390,
                 litter_texture.coords.u0 != litter_texture.coords.u1);
        } else {
            face({-19, -2, 15}, {17, -7, 13}, {24, tilt * 18, -9}, {-12, -11, -16}, 0x557c8d);
            face({-19, -2, 15}, {-12, -11, -16}, {-25, 0, -10}, {-26, 0, 9}, 0x414b53);
        }
    }
}

struct Visit {
    Activity point;
    unsigned phase;
    PEDESTRIAN* partner;
    unsigned partnerSeed;
    float previousAttention{}, attention{};
    int watchedCar=-1, lookTicks{};
};
std::array<Visit, MAX_PEDESTRIANS> visits;

int jobPeriod(StreetJob job) {
    switch (job) {
    case StreetJob::sweeper:
        return 64;
    case StreetJob::hitchhiker:
        return 126;
    case StreetJob::porter:
        return 560;
    case StreetJob::photographer:
        return 182;
    case StreetJob::reader:
        return 186;
    case StreetJob::angler:
        return 270;
    default:
        return 1;
    }
}
void facePoint(PEDESTRIAN& p, VECTOR_NOPAD target) {
    const int dx = target.vx - p.position.vx, dz = target.vz - p.position.vz;
    if (!dx && !dz)
        return;
    const int yaw = ratan2(dx, dz) + 2048;
    p.dir.vy = (p.dir.vy + std::clamp(DIFF_ANGLES(p.dir.vy, yaw), -78, 78)) & 4095;
}
void moveVisitor(PEDESTRIAN& p, const Activity& a, float t, bool walking) {
    auto mix = [t](int from, int to) { return from + int(std::lround((to - from) * t)); };
    p.position = {mix(a.stop.vx, a.approach.vx), mix(a.stop.vy, a.approach.vy), mix(a.stop.vz, a.approach.vz)};
    p.speed = walking ? 10 : 0;
    if (walking)
        p.frame1 = (p.frame1 + 1) % 31;
}
void watchTraffic(PEDESTRIAN& p, Visit& v) {
    int selected = -1;
    float nearest = 30 * metre;
    for (int i = 0; i < MAX_CARS; ++i) {
        const auto& c = car_data[i];
        if (c.controlType == CONTROL_TYPE_NONE || std::abs(p.position.vy + c.hd.where.t[1]) > 600)
            continue;
        const float dx = p.position.vx - c.hd.where.t[0], dz = p.position.vz - c.hd.where.t[2];
        if (std::abs(dx) > nearest || std::abs(dz) > nearest)
            continue;
        const float vx = c.st.n.linearVelocity[0] / float(ONE), vz = c.st.n.linearVelocity[2] / float(ONE);
        const float dist = std::hypot(dx, dz), speed = std::hypot(vx, vz);
        if (dist < nearest && speed > 6 && dx * vx + dz * vz > .52f * dist * speed) {
            nearest = dist;
            selected = i;
        }
    }
    if (selected >= 0) {
        v.watchedCar = selected;
        v.lookTicks = 32;
    } else if (v.lookTicks)
        --v.lookTicks;
    if (!v.lookTicks || (v.watchedCar >= 0 && car_data[v.watchedCar].controlType == CONTROL_TYPE_NONE))
        v.watchedCar = -1;
    v.attention = std::clamp(v.attention + (selected >= 0 ? .065f : -.035f), 0.f, 1.f);
    moveVisitor(p, v.point, v.attention, std::abs(v.previousAttention - v.attention) > .001f);
    if (v.watchedCar >= 0) {
        const auto& c = car_data[v.watchedCar];
        facePoint(p, {c.hd.where.t[0], 0, c.hd.where.t[2]});
    } else
        facePoint(p, v.point.look);
}
void sweepLitter(const PEDESTRIAN& p, const Visit& v) {
    const float stroke = QuestBroomStroke(v.phase);
    if (stroke <= QuestBroomStroke(int(v.phase) - 1))
        return; // The return stroke lifts the bristles.
    const float sn = RSIN(p.dir.vy) / float(ONE), cs = RCOS(p.dir.vy) / float(ONE);
    const float x = p.position.vx + cs * stroke * 69 - sn * 65, z = p.position.vz - sn * stroke * 69 - cs * 65;
    const int bx = floorDiv(int(x), width), bz = floorDiv(int(z), width);
    for (int iz = bz - 1; iz <= bz + 1; ++iz)
        for (int ix = bx - 1; ix <= bx + 1; ++ix) {
            auto& b = blocks[slot(iz) * side + slot(ix)];
            if (!b.ready || b.x != ix || b.z != iz)
                continue;
            for (int i = 0; i < b.count; i++) {
                auto& item = b.items[i];
                if (item.gone || item.kind == Kind::bird || std::abs(item.y - p.position.vy - 125) > 42 ||
                    std::hypot(item.x - x, item.z - z) > 36 || std::abs(item.vx) + std::abs(item.vz) > 18)
                    continue;
                const float toPileX = p.position.vx + cs * 78 - sn * 65 - item.x;
                const float toPileZ = p.position.vz - sn * 78 - cs * 65 - item.z;
                item.vx = .095f * toPileX;
                item.vz = .095f * toPileZ;
                item.awake = true;
            }
        }
}
void stepJob(PEDESTRIAN& p, Visit& v) {
    const auto& a = v.point;
    v.phase = (v.phase + 1) % jobPeriod(a.job);
    v.previousAttention = v.attention;
    switch (a.job) {
    case StreetJob::hitchhiker:
        watchTraffic(p, v);
        return;
    case StreetJob::porter: {
        const auto d = QuestDelivery(v.phase);
        moveVisitor(p, a, d.position, d.moving);
        const auto target = d.moving ? (d.outbound ? a.approach : a.stop)
                                     : VECTOR_NOPAD{p.position.vx + a.look.vx - a.stop.vx, 0,
                                                    p.position.vz + a.look.vz - a.stop.vz};
        facePoint(p, target);
        return;
    }
    case StreetJob::photographer: {
        const float t = v.phase;
        const float offset = std::clamp((t - 110) / 24, 0.f, 1.f) - std::clamp((t - 150) / 24, 0.f, 1.f);
        moveVisitor(p, a, offset, offset > 0 && offset < 1);
        VECTOR_NOPAD target = a.look;
        float best = 48 * metre;
        if (GameLevel == 0)
            for (auto* e = QuestNextElTrain(nullptr); e; e = QuestNextElTrain(e)) {
                const float dist =
                    std::hypot(float(e->position.vx - p.position.vx), float(e->position.vz - p.position.vz));
                if (dist < best) {
                    best = dist;
                    target = {e->position.vx, e->position.vy, e->position.vz};
                }
            }
        facePoint(p, target);
        return;
    }
    case StreetJob::sweeper:
        sweepLitter(p, v);
        return;
    default:
        return; // The angler stays at the bank throughout the casting cycle.
    }
}

bool hasPartner(const Visit& visit);
void stepVisitor(PEDESTRIAN* p) {
    auto& visit = visits[p - pedestrians];
    const auto& point = visit.point;
    // Keep the reserved spot and its checked path when the shift ends.
    // A daytime activity can become an ordinary stop without reallocating pedestrians.
    if (point.job != StreetJob::none && QuestStreetJobActive(point.job)) {
        stepJob(*p, visit);
        return;
    }
    if (point.conversation) {
        // Both arrive facing each other. The original pedestrian AI takes over
        // if traffic interrupts the conversation or the partner leaves.
        if (!hasPartner(visit)) {
            QuestEndStreetVisit(p);
            p->fpRestState = CivPedWalk;
            CivPedWalk(p);
        }
        return;
    }
    // A long stop at the attraction, a short walk away, a glance, then a return.
    // Offsets are per visitor, so neighbours do not turn or walk in lockstep.
    const unsigned wait = 210 + point.seed % 240, walk = 46, pause = 75 + ((point.seed >> 8) % 90);
    const unsigned phase = visit.phase++ % (wait + walk * 2 + pause);
    const bool away = phase >= wait && phase < wait + walk;
    const bool back = phase >= wait + walk + pause;
    const float t = away           ? float(phase - wait) / walk
                    : back         ? 1.f - float(phase - wait - walk - pause) / walk
                    : phase < wait ? 0.f
                                   : 1.f;
    const auto& a = point.stop;
    const auto& b = point.approach;
    auto mix = [t](int l, int r) { return l + int(std::lround((r - l) * t)); };
    p->position = {mix(a.vx, b.vx), mix(a.vy, b.vy), mix(a.vz, b.vz)};
    const bool walking = (away || back) && (a.vx != b.vx || a.vz != b.vz);
    const auto& target = walking ? (away ? b : a) : point.look;
    int yaw = (ratan2(target.vx - p->position.vx, target.vz - p->position.vz) + 2048) & 4095;
    if (!walking)
        yaw += RSIN(int((phase * 11 + point.seed) & 4095)) / 42;
    p->dir.vy = (p->dir.vy + std::clamp(DIFF_ANGLES(p->dir.vy, yaw), -90, 90)) & 4095;
    p->speed = walking ? 10 : 0;
    if (p->speed) p->frame1 = (p->frame1 + 1) % 31;
}

bool hasPartner(const Visit& visit) {
    const auto* p = visit.partner;
    return p && p->fpRestState == stepVisitor && !p->fpAgitatedState && visits[p - pedestrians].point.seed == visit.partnerSeed;
}

bool occupied(const Activity& a) {
    for (auto* p = pUsedPeds; p; p = p->pNext) {
        const auto& other = visits[p - pedestrians].point;
        if (p->fpRestState == stepVisitor && other.seed == a.seed)
            return true;
        if (p->fpRestState == stepVisitor && (a.job != StreetJob::none || other.job != StreetJob::none) &&
            std::abs(p->position.vy - a.stop.vy) < 300) {
            // Leave clearance around working arms, props, and both ends of a carrying route.
            for (const auto& spot : {a.stop, a.approach})
                for (const auto& used : {other.stop, other.approach}) {
                    if (std::abs(spot.vx - used.vx) < 530 && std::abs(spot.vz - used.vz) < 530)
                        return true;
                }
        }
        if (a.conversation && p->fpRestState == stepVisitor && other.conversation &&
            std::abs(p->position.vx - a.stop.vx) < 16 * 256 && std::abs(p->position.vz - a.stop.vz) < 16 * 256 &&
            std::abs(p->position.vy - a.stop.vy) < 400)
            return true;
        if (std::abs(p->position.vx - a.stop.vx) < 105 && std::abs(p->position.vz - a.stop.vz) < 105 &&
            std::abs(p->position.vy - a.stop.vy) < 200)
            return true;
    }
    return false;
}
PEDESTRIAN* beginVisit(const Activity& a) {
    if (GameLevel == 1) {
        const int dx = a.approach.vx - a.stop.vx, dz = a.approach.vz - a.stop.vz;
        const int steps = std::max(1, int(std::hypot(dx,dz))/64);
        for (int i = 0; i <= steps; ++i)
            if (QuestPedestrianExcluded(a.stop.vx + dx*i/steps, a.stop.vz + dz*i/steps,
                a.stop.vy + 130 + (a.approach.vy-a.stop.vy)*i/steps)) return nullptr;
    }
    auto* p = CreatePedestrian();
    if (!p)
        return nullptr;
    visits[p - pedestrians] = {a, ticks + a.seed, nullptr, 0};
    p->padId = -1;
    p->pedType = CIVILIAN;
    p->type = PED_ACTION_CIVWALK;
    p->pallet = (a.seed % 5) + 16 * ((a.seed >> 8) % 5);
    p->dir.vy = (ratan2(a.look.vx - a.stop.vx, a.look.vz - a.stop.vz) + 2048) & 4095;
    SetupPedMotionData(p);
    p->fpRestState = stepVisitor;
    p->position = a.stop;
    if (a.job != StreetJob::none && QuestStreetJobActive(a.job))
        visits[p - pedestrians].phase %= jobPeriod(a.job);
    if (!a.conversation) stepVisitor(p);
    return p;
}
} // namespace

namespace {
std::array<bool, MAX_MODEL_SLOTS> miamiGrassIslands{};

bool miamiGrassAt(const CELL_OBJECT& obj, int x, int z) {
    if (miamiGrassIslands[obj.type]) return true;
    MODEL* mesh = modelpointers[obj.type];
    if (!(mesh->flags2 & MODEL_FLAG_PATH) || mesh->instance_number >= num_models_in_pack) return false;
    // Some sidewalk models contain genuine paving and an adjacent patch of lawn.
    const auto& m = matrixtable[obj.yang & 63].m;
    const int dx = x - obj.pos.vx, dz = z - obj.pos.vz;
    const int lx = FIXEDH(m[0][0]*dx + m[2][0]*dz), lz = FIXEDH(m[0][2]*dx + m[2][2]*dz);
    MODEL* geometry = mesh->instance_number < 0 ? mesh : modelpointers[mesh->instance_number];
    const auto* v = GET_MODEL_DATA(SVECTOR, geometry, vertices);
    const auto* poly = GET_MODEL_DATA(unsigned char, mesh, poly_block);
    for (int i = 0; i < mesh->num_polys; ++i) {
        const auto* f = poly;
        const int kind = f[0] & 31, len = PolySizes[kind];
        if (!len) break;
        poly += len;
        if (kind != 5 && kind != 11 && kind != 21 && kind != 23) continue;
        if (f[1] >= tpage_amount || f[2] >= tpage_texamts[f[1]] ||
            strcmp(texturename_buffer + tpage_ids[f[1]][f[2]].nameoffset, "GRASS") ||
            *std::max_element(f+4, f+8) >= geometry->num_vertices) continue;
        int low = 0, high = 0;
        for (int j = 0; j < 4; ++j) {
            const auto& a = v[f[4+j]];
            const auto& b = v[f[4+((j+1)&3)]];
            const int cross = (b.vx-a.vx)*(lz-a.vz) - (b.vz-a.vz)*(lx-a.vx);
            low = std::min(low,cross);
            high = std::max(high,cross);
        }
        if ((low == 0) != (high == 0)) return true;
    }
    return false;
}
} // namespace

void QuestLoadMiamiGroundNames(const char* names, int size) {
    if (GameLevel != CITY_MIAMI) return;
    miamiGrassIslands.fill(false);
    const char* end = names + size;
    for (int i = 0; i < MAX_MODEL_SLOTS && names < end; ++i) {
        const char* next = static_cast<const char*>(memchr(names, 0, end-names));
        if (!next) break;
        miamiGrassIslands[i] = !strcmp(names, "GRKERBEND") || !strcmp(names, "GRSSKERB");
        names = next + 1;
    }
}

bool QuestPedestrianExcluded(int x, int z, int renderY) {
    if (GameLevel == 1) {
        const auto ground = surface(x, z, renderY);
        return ground.type < 0 || ground.wet();
    }
    if (GameLevel != CITY_FRISCO && GameLevel != CITY_MIAMI) return false;
    // The imported ground map calls the track bed concrete. Each original rail
    // tile covers one 1500-unit square, including the two sloping variants.
    constexpr int tileSize = 1500;
    const int tx = floorDiv(x + tileSize / 2, tileSize) * tileSize;
    const int tz = floorDiv(z + tileSize / 2, tileSize) * tileSize;
    // The height map's region origin is 512 units past the object grid's.
    // At a streaming edge the tile is also indexed in the adjacent cell.
    auto cell = [](int tile, int point, int halfMap) {
        const int region = floorDiv(point + halfMap - 512, MAP_REGION_SIZE * MAP_CELL_SIZE);
        const int first = region * MAP_REGION_SIZE;
        return std::clamp(floorDiv(tile + halfMap, MAP_CELL_SIZE), first, first + MAP_REGION_SIZE - 1);
    };
    const int cx = cell(tx, x, units_across_halved);
    const int cz = cell(tz, z, units_down_halved);
    if (unsigned(cx) >= unsigned(cells_across) || unsigned(cz) >= unsigned(cells_down)) return false;
    CELL_ITERATOR it{};
    for (auto* p = GetFirstPackedCop(cx, cz, &it, 0); p; p = GetNextPackedCop(&it)) {
        CELL_OBJECT obj{};
        QuickUnpackCellObject(p, &it.nearCell, &obj);
        if (obj.pos.vx == tx && obj.pos.vz == tz && std::abs(obj.pos.vy - renderY) < 256 &&
            obj.type < num_models_in_pack && (GameLevel == CITY_MIAMI ? miamiGrassAt(obj, x, z) :
                                               (features(obj.type) & tramTrackFeature) != 0))
            return true;
    }
    return false;
}

bool QuestPedFooting(int x, int z, int renderY, bool allowVerge, int& height) {
    const auto ground = surface(x, z, renderY);
    if (ground.type != 12 && !(allowVerge && ground.verge())) return false;
    if (QuestPedestrianExcluded(x, z, ground.y)) return false;
    height = ground.y;
    VECTOR body{x, 110 - height, z};
    return CellEmpty(&body, 66, true);
}

bool QuestCasinoCabStand(VECTOR& road) {
    if (GameLevel != 2)
        return false;
    int best = 60 * 256;
    bool found = false;
    for (const auto& b : blocks) {
        if (!b.ready || !(b.front.feature & casinoFeature))
            continue;
        const auto& f = b.front;
        const int d = int(std::hypot(float(f.base.vx - MainPlayer.pos[0]), float(f.base.vz - MainPlayer.pos[2])));
        if (d < 22 * 256 || d >= best)
            continue;
        VECTOR_NOPAD near{};
        if (nearbyRoad(f.base.vx, f.base.vz, f.base.vy, near)) {
            road = {near.vx, -near.vy, near.vz};
            best = d;
            found = true;
        }
    }
    return found;
}

PEDESTRIAN* QuestShopPorter(int x, int groundY, int z, unsigned seed) {
    if (num_pedestrians >= MAX_PLACED_PEDS || ThisMotion <= PED_ACTION_CIVWALK)
        return nullptr;
    bool found = false;
    int nearest = 14 * 256;
    VECTOR_NOPAD entrance{};
    for (const auto& b : blocks) {
        if (!b.ready || !(b.districtFeatures & shopsFeature))
            continue;
        const auto& at = b.front.feature & shopsFeature ? b.front.base : b.shops;
        const int d = int(std::hypot(float(x - at.vx), float(z - at.vz)));
        if (d >= nearest || std::abs(-groundY - at.vy) > 700)
            continue;
        nearest = d;
        found = true;
        entrance = at;
    }
    if (!found || nearest < 310)
        return nullptr;
    const int yaw = ratan2(entrance.vx - x, entrance.vz - z);
    for (int offset : {0, -340, 340}) {
        const int span = std::min(1000, nearest - 100);
        const int dx = FIXED(span * RSIN(yaw + offset)), dz = FIXED(span * RCOS(yaw + offset));
        Activity a;
        if (!makeActivity(a, x, z, -groundY, dx, dz, {x + dz, -groundY, z - dx}, seed))
            continue;
        a.job = StreetJob::porter;
        if (occupied(a))
            continue;
        return beginVisit(a);
    }
    return nullptr;
}
void QuestFinishShopPorter(PEDESTRIAN* p, unsigned seed) {
    if (!p || p->fpRestState != stepVisitor || visits[p - pedestrians].point.seed != seed)
        return;
    QuestEndStreetVisit(p);
    p->fpRestState = CivPedWalk;
    if (!p->fpAgitatedState)
        SetupCivPedWalk(p);
}

bool QuestSpawnStreetVisitor(int available) {
    if (!enabled || !ticks)
        return false;
    int active = 0, speakers = 0;
    std::array<int, int(StreetJob::count)> jobs{};
    for (auto* p = pUsedPeds; p; p = p->pNext) {
        if (p->fpRestState != stepVisitor)
            continue;
        ++active;
        const auto& point = visits[p - pedestrians].point;
        speakers += point.conversation;
        ++jobs[int(point.job)];
    }
    constexpr int maxVisitors = 6;
    if (active >= maxVisitors)
        return false;
    const Block* selected = nullptr;
    int best = INT_MAX;
    for (const auto& b : blocks) {
        if (!b.activityCount || b.activityCount > available || active + b.activityCount > maxVisitors)
            continue;
        const auto& a = b.activities[0];
        if (a.conversation ? speakers >= 4 : active - speakers + b.activityCount > maxVisitors - 2)
            continue;
        const int dx = a.stop.vx - MainPlayer.pos[0], dz = a.stop.vz - MainPlayer.pos[2];
        constexpr int outer = 60 * 256;
        const int inner = ticks < 16 ? 3 * 256 : 30 * 256;
        if (std::abs(dx) > outer || std::abs(dz) > outer || std::abs(a.stop.vy + MainPlayer.pos[1]) > 900)
            continue;
        const int d = dx * dx + dz * dz;
        if (d > outer * outer || d < inner * inner)
            continue;
        // Give the first conversation priority over solitary visits in a new neighbourhood.
        const bool duplicate = a.job != StreetJob::none && jobs[int(a.job)] > 0;
        const int score = d + (!speakers && !a.conversation ? outer * outer : 0) + (duplicate ? outer * outer : 0);
        if (score >= best) continue;
        if (occupied(a) || (b.activityCount == 2 && occupied(b.activities[1])))
            continue;
        selected = &b;
        best = score;
    }
    if (!selected)
        return false;
    auto* first = beginVisit(selected->activities[0]);
    if (!first)
        return false;
    if (selected->activityCount == 2) {
        if (auto* second = beginVisit(selected->activities[1])) {
            auto& a = visits[first - pedestrians];
            auto& b = visits[second - pedestrians];
            a.partner = second;
            a.partnerSeed = b.point.seed;
            b.partner = first;
            b.partnerSeed = a.point.seed;
        } else {
            DestroyPedestrian(first);
            return false;
        }
    }
    return true;
}

void QuestConversationGesture(const PEDESTRIAN& ped, float& left, float& right) {
    left = right = 0.f;
    if (QuestIsWitness(ped) || QuestIncidentGesture(ped,left,right)) return;
    if (ped.fpRestState != stepVisitor || ped.fpAgitatedState || ped.speed) return;
    const auto& visit = visits[&ped - pedestrians];
    const auto* partner = visit.partner;
    if (!visit.point.conversation || !hasPartner(visit) || partner->speed)
        return;
    const int dx = partner->position.vx - ped.position.vx, dz = partner->position.vz - ped.position.vz;
    if (std::abs(dx) >= 500 || std::abs(dz) >= 500 || dx * dx + dz * dz >= 500 * 500) return;
    const int facing = ratan2(dx, dz) + 2048;
    if (std::abs(DIFF_ANGLES(ped.dir.vy, facing)) > 512) return;

    // The pair shares a clock. Give each speaker a turn and a pause between phrases.
    const unsigned seed = std::min(visit.point.seed, visit.partnerSeed);
    QuestTalkGesture(ticks, seed, visit.point.seed, visit.point.seed != seed, left, right);
}

void QuestTalkGesture(unsigned tick, unsigned seed, unsigned speakerSeed, bool secondSpeaker, float& left,
                      float& right) {
    left = right = 0.f;
    const unsigned turn = 76 + seed % 32, clock = (tick + seed) % (2 * turn);
    if ((clock >= turn) != (secondSpeaker))
        return;
    const float phase = float(clock % turn) / turn;
    const float envelope = std::sin(phase * (tau * .5f));
    const float emphasis = .5f - .5f * std::cos(phase * tau * (2 + (speakerSeed & 1)));
    left = envelope * envelope * (.55f + .45f * emphasis);
    right = left * (.18f + .48f * (1.f - emphasis));
    if ((speakerSeed ^ (tick + seed) / (2 * turn)) & 1)
        std::swap(left, right);
}

void QuestEndStreetVisit(PEDESTRIAN* p) {
    auto& visit = visits[p - pedestrians];
    if (visit.partner && visits[visit.partner - pedestrians].partner == p)
        visits[visit.partner - pedestrians].partner = nullptr;
    visit = {};
}

static bool parkSeat(int x, int z) {
    if (!QuestRoadMapResidentAt(x, z))
        return false;
    if (std::any_of(parkZones.begin(), parkZones.end(), [=](const auto& zone) {
            return x >= zone.left && x <= zone.right && z >= zone.top && z <= zone.bottom;
        }))
        return true;
    // Chicago's mapped seats in green spaces fall outside its three park-audio rectangles.
    constexpr XZPAIR offsets[] = {{0, 0}, {768, 0}, {-768, 0}, {0, 768}, {0, -768}};
    int grass = 0;
    for (auto offset : offsets)
        if (surface(x + offset.x, z + offset.z, -MainPlayer.pos[1]).type == SURF_GRASS && ++grass == 2)
            return true;
    return false;
}

void QuestBeginSeatActivity(PEDESTRIAN& ped) {
    if (!enabled)
        return;
    Random seed{uint32_t(ped.position.vx) * 2246822519u ^ uint32_t(ped.position.vz) * 3266489917u};
    const unsigned pick = seed.next();
    if (parkSeat(ped.position.vx, ped.position.vz) ? pick % 3 == 0 : pick % 3 != 0)
        return;
    auto& v = visits[&ped - pedestrians];
    v.point.job = StreetJob::reader;
    v.phase = pick % jobPeriod(StreetJob::reader);
}

StreetPerformance QuestStreetPerformance(const PEDESTRIAN& ped, float fraction) {
    if (ped.pedType != CIVILIAN || ped.fpAgitatedState)
        return {};
    if ((ped.type == PED_ACTION_COPSTAND || ped.type == PED_ACTION_COPCROUCH) && QuestStreetGunfireEnabled())
        return {StreetJob::shooting};
    StreetPerformance incident;
    if (QuestIncidentJob(ped,fraction,incident)) return incident;
    if (!enabled || QuestIsWitness(ped)) return {};
    const auto& v = visits[&ped - pedestrians];
    const auto job = v.point.job;
    if (job == StreetJob::none || !QuestStreetJobActive(job) ||
        (job == StreetJob::reader ? ped.type != PED_ACTION_CIVSIT : ped.fpRestState != stepVisitor))
        return {};
    const int period = jobPeriod(job);
    StreetPerformance action{job, float((v.phase + period - 1) % period) + fraction,
                             v.previousAttention + (v.attention - v.previousAttention) * fraction};
    if (job == StreetJob::angler) {
        action.castDistance =
            std::hypot(float(v.point.look.vx - ped.position.vx), float(v.point.look.vz - ped.position.vz));
        action.waterY = float(v.point.look.vy - ped.position.vy);
    }
    return action;
}

void QuestDrawParcelStacks(const PEDESTRIAN& ped, const StreetPerformance& action) {
    const auto& point = visits[&ped - pedestrians].point;
    const int yaw = ratan2(point.look.vx - point.stop.vx, point.look.vz - point.stop.vz) + 2048;
    QuestDrawDelivery(point.stop, point.approach, yaw, action.tick);
}

void QuestDrawDelivery(const VECTOR_NOPAD& pickup, const VECTOR_NOPAD& drop, int yaw, float tick) {
    const auto delivery = QuestDelivery(tick);
    MATRIX local = identity, rotation;
    RotMatrixY(yaw, &local);
    gte_MulMatrix0(&inv_camera_matrix, &local, &rotation);
    // One loose parcel makes the round trip. Other boxes mark the delivery stack.
    static const auto crate = [] {
        std::vector<JobFace> faces;
        QuestCrate(faces, {0, 0, 0});
        return faces;
    }();
    auto parcel = [&](const VECTOR_NOPAD& end, float front, float height) {
        const float x = end.vx - camera_position.vx - front * RSIN(yaw) / ONE;
        const float y = end.vy + 103 - height - camera_position.vy;
        const float z = end.vz - camera_position.vz - front * RCOS(yaw) / ONE;
        auto eye = [&](int i) {
            const auto& m = inv_camera_matrix.m[i];
            return (m[0] * x + m[1] * y + m[2] * z) / ONE;
        };
        QuestDrawJobFaces(crate, rotation, {eye(0), eye(1), eye(2)});
    };
    parcel(drop, 124, 0);
    parcel(drop, 124, 54);
    if (!delivery.carrying)
        parcel(delivery.atOrigin ? pickup : drop, 55, 0);
}

bool QuestInitialParkSeat(int x, int z) { return enabled && ticks <= 45 && parkSeat(x, z); }

void QuestClearParkZones() { parkZones.clear(); }
void QuestAddParkZone(int x0,int z0,int x1,int z1) {
    parkZones.push_back({std::min(x0,x1), std::min(z0,z1), std::max(x0,x1), std::max(z0,z1)});
}

void QuestResetStreets() {
    const bool drivingGame = GameType >= GAME_PURSUIT && GameType <= GAME_SURVIVAL;
    const bool story = GameType == GAME_MISSION || GameType == GAME_REPLAYMISSION || GameType == GAME_CONTINUEMISSION;
    const bool otherGame = GameType == GAME_COPSANDROBBERS || GameType == GAME_CAPTURETHEFLAG || GameType == GAME_SECRET;
    enabled = !gDemoLevel && !CabinTest::active() && unsigned(GameLevel) < CITY_COUNT &&
              (story || GameType == GAME_TAKEADRIVE || drivingGame || otherGame);
    if (QuestBenchmarkActive()) rideSeed = 0x44525632u;
    rideSeed = rideSeed * 1664525u + 1013904223u + uint32_t(GameLevel);
    rideSeed = QuestResetStreetEvents(rideSeed, enabled && GameLevel != CITY_TRAIN);
    QuestResetTraffic(rideSeed, enabled);
    blocks.fill({});
    visits = {};
    lastCars = {};
    ticks = 0;
    nextStreetCue = 100 + (rideSeed >> 8) % 150;
    windPhase = windStrength = 0;
    materials.clear();
    modelFeatures.fill(-1);
    modelFronts = {};
    if (enabled) {
        streetModel = {streetModelIndex("BIN_TASTIC"), streetModelIndex("BOX_TASTIC"),
                       streetModelIndex("BARREL_TASTIC")};
        if (streetModel[barrel] < 0)
            streetModel[barrel] = streetModelIndex("BARREL1_TASTIC");
        QuestPrepareStreetAudio(GameLevel);
        registerMaterial("SEA", waterFeature);
        if (GameLevel == 0) {
            registerMaterial("RIVER3A", waterFeature);
            registerMaterial("SAND", waterFeature);
        }
        if (GameLevel == 1)
            registerMaterial("SEAWALLN", coastFeature | waterFeature);
        if (GameLevel == 3)
            registerMaterial("NSAND2", coastFeature);
        static constexpr const char *shopMaterials[][8] = {{"WPCAFE", "DTL03", "SDTL03", "DTL10", "DTGENL14", "WRGSHP07", "GREEKL16"},
                                                           {"OHHOTEL1", "OHHOTEL2", "PRHOS7", "GENNEWY", "GGNPNK2F", "OHGRNTP"},
                                                           {"SHOP01A", "SHOPG03", "NUGSHOP2", "SHOPY1", "POOLBAR3", "PHIL12"},
                                                           {"BFSHOP01", "BFSHOP02", "NSHOP01", "NSHOP03", "PWIN04", "NSHOP02", "NSHOP04"}};
        if (!IsDriver1City(GameLevel)) for (auto name : shopMaterials[GameLevel])
            if (name)
                registerMaterial(name, shopsFeature);
        static constexpr const char *industrialMaterials[][4] = {{"GASFLOOR", "GASPUMP", nullptr, nullptr},
                                                                 {"WAREB1Z", "WARET2Z", "NDOCKS1", "NDOCKS2"},
                                                                 {"WHSE", "PORTACAB", nullptr, nullptr},
                                                                 {nullptr, nullptr, nullptr, nullptr}};
        if (!IsDriver1City(GameLevel)) for (auto name : industrialMaterials[GameLevel])
            if (name)
                registerMaterial(name, industryFeature);
        if (IsDriver1City(GameLevel)) {
            const auto& local = importedMaterials(GameLevel);
            registerMaterial(local.water, waterFeature | coastFeature);
            registerMaterial("SAND", coastFeature);
            // Several LEV pages can carry the same shop texture.
            for (int page = 0; page < tpage_amount; ++page)
                for (int slot = 0; slot < tpage_texamts[page]; ++slot) {
                    const char* name = texturename_buffer + tpage_ids[page][slot].nameoffset;
                    int feature = matchesDriver1Material(name, local.shop) ? shopsFeature :
                                  matchesDriver1Material(name, local.industry) ? industryFeature : 0;
                    if (GameLevel == CITY_FRISCO && (!strcmp(name, "TTRACK") || !strcmp(name, "TTRACK2")))
                        feature |= tramTrackFeature;
                    if (feature) materials.push_back({page, slot, feature});
                }
        }
        if (GameLevel == 2) {
            registerMaterial("MBAYENT", casinoFeature);
            registerMaterial("MONTENT1", casinoFeature);
        }
    }
    QuestSilenceStreets();
}
float QuestWindPhase() { return windPhase; }
float QuestWindStrength() { return windStrength; }
void QuestStepStreets(bool horn) {
    if (!enabled)
        return;
    QuestStepTraffic();
    ++ticks;
    windPhase = fmodf(ticks * .048f, tau);
    windStrength = .009f + .017f * (.5f + .5f * sinf(ticks * .013f));
    gatherTraffic(horn);
    for (auto* p = pUsedPeds; p; p = p->pNext) {
        auto& v = visits[p - pedestrians];
        if (v.point.job != StreetJob::reader || !QuestStreetJobActive(v.point.job) ||
            p->type != PED_ACTION_CIVSIT || p->fpAgitatedState)
            continue;
        ++v.phase;
        v.previousAttention = v.attention;
        if (horn &&
            std::hypot(float(MainPlayer.pos[0] - p->position.vx), float(MainPlayer.pos[2] - p->position.vz)) <
                18 * metre &&
            std::abs(MainPlayer.pos[1] + p->position.vy) < 650)
            v.lookTicks = 47;
        if (v.lookTicks) {
            --v.lookTicks;
            const int toward =
                ratan2(MainPlayer.pos[0] - p->position.vx, MainPlayer.pos[2] - p->position.vz) + 2048;
            p->head_rot = std::clamp(DIFF_ANGLES(p->dir.vy, toward), -480, 480) * v.attention;
        }
        v.attention = std::clamp(v.attention + (v.lookTicks ? .085f : -.035f), 0.f, 1.f);
    }
    for (auto* p = pUsedPeds; p; p = p->pNext) {
        const auto& v = visits[p - pedestrians];
        if (!v.point.conversation || p->fpRestState != stepVisitor || p->fpAgitatedState || p->speed ||
            !hasPartner(v) || QuestIsWitness(*p) || QuestIsWitness(*v.partner))
            continue;
        const unsigned seed = std::min(v.point.seed, v.partnerSeed);
        QuestVoiceTurn(ticks, seed, v.point.seed, seed != v.point.seed, p->position.vx, p->position.vy - 68,
                       p->position.vz);
    }
    // Replays can cut to an independent camera. Interactive events use the
    // driver's surroundings on both recording and playback.
    const bool interactive = StreetPopulationFollowsPlayer();
    const int bx = floorDiv(interactive ? MainPlayer.pos[0] : camera_position.vx, width);
    const int bz = floorDiv(interactive ? MainPlayer.pos[2] : camera_position.vz, width);
    Nearest sea(38), water(38), casino(37), park(44), shops(36), industry(48), avenue(36), canopy(28), shopDoor(32), service(34);
    for (int z = bz - side / 2; z <= bz + side / 2; ++z)
        for (int x = bx - side / 2; x <= bx + side / 2; ++x) {
            auto &b = blocks[slot(z) * side + slot(x)];
            if (b.x != x || b.z != z || (!b.ready && ((ticks + x + z) % 12 == 0 || ticks == 1)))
                populate(b, x, z);
            if (!b.ready)
                continue;
            for (int i = 0; i < b.furnitureCount; ++i) {
                auto& item = b.furniture[i];
                if (!item.loose)
                    item.loose = QuestWakeStreetProp(item.object);
            }
            if (b.shore)
                water.offer(b.water.vx, b.water.vy, b.water.vz);
            if (b.districtFeatures & coastFeature)
                sea.offer(b.coast.vx, b.coast.vy, b.coast.vz);
            if (b.park)
                park.offer(b.centre.vx, b.centre.vy, b.centre.vz);
            if (b.avenue)
                avenue.offer(b.centre.vx, b.centre.vy, b.centre.vz);
            if (b.districtFeatures & shopsFeature)
                shops.offer(b.shops.vx, b.shops.vy, b.shops.vz);
            if (b.districtFeatures & industryFeature)
                industry.offer(b.industry.vx, b.industry.vy, b.industry.vz);
            if (b.entrance)
                casino.offer(b.casino.vx, b.casino.vy, b.casino.vz);
            const float gust =
                (windStrength / .026f) * sinf(windPhase + .00023f * x * width + .00017f * z * width);
            if (b.hasTree)
                canopy.offer(b.tree.vx, b.tree.vy, b.tree.vz, std::abs(gust));
            if (b.front.feature & shopsFeature)
                shopDoor.offer(b.front.base.vx, b.front.base.vy - 100, b.front.base.vz);
            for (int i = 0; i < b.furnitureCount; ++i) {
                const auto& item = b.furniture[i];
                if (item.object.type == streetModel[box]) {
                    const auto& at = item.object.pos;
                    service.offer(at.vx, at.vy - 60, at.vz);
                    break;
                }
            }
            for (int i = 0; i < b.count; ++i)
                step(b.items[i], gust);
        }
    // Havana's sea wall follows the harbour. Rio's surf is heard only at
    // the sandy coast with an actual water tile nearby.
    if (GameLevel == 3)
        sea.d2 = std::max(sea.d2, water.d2);
    districtSounds(sea, casino);
    canopy.sound(StreetSound::leaves, 28, .42f * canopy.speed * canopy.speed, .86f + .22f * canopy.speed);
    if (ticks >= nextStreetCue) {
        Random events{rideSeed ^ ticks * 3266489917u};
        nextStreetCue = ticks + 200 + events.next() % 420;
        const int start = events.next() % 3;
        const Nearest* places[] = {&shopDoor, &service, &avenue};
        const StreetSound sounds[] = {StreetSound::latch, StreetSound::cart, StreetSound::bell};
        for (int i = 0; i < 3; ++i) {
            const int k = (start + i) % 3;
            if (places[k]->d2 >= 30.f * 30 * metre * metre)
                continue;
            const auto& at = *places[k];
            QuestStreetCue(sounds[k], at.x, at.y, at.z, .41f, 32.f, .88f + .22f * events.unit());
            break;
        }
    }
    QuestStepStreetEvents();
    const bool night = gTimeOfDay == TIME_NIGHT;
    for (const auto &zone : parkZones)
        park.offer(std::clamp(int(camera_position.vx), zone.left, zone.right), camera_position.vy,
                   std::clamp(int(camera_position.vz), zone.top, zone.bottom));
    park.sound(StreetSound::park, 44, night ? .12f : .44f, 1.f);
    shops.sound(StreetSound::shops, 36, night ? .18f : .43f, 1.f);
    industry.sound(StreetSound::industry, 48, .39f, 1.f);
    avenue.sound(StreetSound::avenue, 36, night ? .18f : .32f, 1.f);
}
void QuestDrawStreets() {
    if (!enabled)
        return;
    QuestDrawIncident();
    QuestDrawStreetWires();
    QuestDrawTrafficTrails();
    for (const auto& b : blocks) {
        for (int i = 0; i < b.furnitureCount; ++i)
            if (!b.furniture[i].loose)
                QuestDrawStreetProp(b.furniture[i].object);
        for (int i = 0; i < b.count; ++i)
            drawItem(b.items[i]);
    }
}
