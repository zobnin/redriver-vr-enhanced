#include "driver2.h"
#include "C/mission.h"
#include "driver1/ground.h"
#include "surface.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <vector>

namespace Driver1 {
namespace {
GroundHeader header{};
std::array<GroundModel, 1024> models;
std::vector<GroundPolygon> polygons;
struct Tile {
    uint32_t value;
    int road;
};
std::vector<Tile> tiles;
std::vector<SpawnRoad> roadOrigins;
std::vector<COLLISION_PACKET> packets;
struct BoxRange {
    size_t first;
    int count;
};
std::array<BoxRange, 1536> modelBoxes{};

bool contains(const GroundPolygon& p, int x, int z) {
    if (p.numVertices == 4) {
        // The PS1 tests the inclusive rectangle between opposite corners.
        const auto& a = p.xz[0];
        const auto& b = p.xz[2];
        return x >= std::min(a[0], b[0]) && x <= std::max(a[0], b[0]) && z >= std::min(a[1], b[1]) &&
               z <= std::max(a[1], b[1]);
    }
    for (int i = 0; i < p.numVertices; ++i) {
        const auto& a = p.xz[i];
        const auto& b = p.xz[(i + 1) % p.numVertices];
        if ((int64_t(x) - a[0]) * (int64_t(b[1]) - a[1]) < (int64_t(z) - a[1]) * (int64_t(b[0]) - a[0]))
            return false;
    }
    return true;
}

void clearSurface() {
    header = {};
    tiles.clear();
    roadOrigins.clear();
    polygons.clear();
}
} // namespace

void clearGround() {
    header = {};
    std::vector<Tile>().swap(tiles);
    std::vector<SpawnRoad>().swap(roadOrigins);
    std::vector<GroundPolygon>().swap(polygons);
    if (!packets.empty()) {
        std::vector<COLLISION_PACKET>().swap(packets);
        modelBoxes.fill({});
    }
}

bool loadGround(const void* lump, size_t size) {
    clearSurface();
    GroundHeader h;
    if (size < sizeof(h)) return false;
    memcpy(&h, lump, sizeof(h));
    const uint64_t cells = uint64_t(h.width) * h.height;
    const uint64_t baseSize = sizeof(h) + sizeof(models) + uint64_t(h.polys) * sizeof(GroundPolygon) +
                              uint64_t(h.runs) * sizeof(GroundRun);
    if ((h.magic != groundMagic && h.magic != groundWithRoadOrigins) || !cells || h.width > 8192 ||
        h.height > 8192 || cells > 16 * 1024 * 1024 || h.runs > cells || size < baseSize)
        return false;
    const size_t extra = size - baseSize;
    if ((h.magic == groundMagic && extra) || extra % sizeof(SpawnRoad) || extra / sizeof(SpawnRoad) > 8192) return false;
    const auto originCount = extra / sizeof(SpawnRoad);
    const auto* p = static_cast<const unsigned char*>(lump) + sizeof(h);
    memcpy(models.data(), p, sizeof(models));
    p += sizeof(models);
    for (const auto& m : models)
        if (uint64_t(m.first) + m.count > h.polys) return false;
    polygons.resize(h.polys);
    if (h.polys) memcpy(polygons.data(), p, h.polys * sizeof(GroundPolygon));
    p += h.polys * sizeof(GroundPolygon);
    for (const auto& poly : polygons)
        if (poly.numVertices != 3 && poly.numVertices != 4) return false;
    tiles.reserve(cells);
    for (unsigned i = 0; i < h.runs; ++i) {
        GroundRun run;
        memcpy(&run, p, sizeof(run));
        p += sizeof(run);
        if (!run.length || run.length > cells - tiles.size()) return false;
        if (h.magic == groundWithRoadOrigins && run.spawnRoad >= 0 && size_t(run.spawnRoad) >= originCount)
            return false;
        tiles.insert(tiles.end(), run.length, {run.tile, run.spawnRoad});
    }
    if (tiles.size() != cells) return false;
    roadOrigins.resize(originCount);
    if (extra) memcpy(roadOrigins.data(), p, extra);
    for (const auto& road : roadOrigins)
        if (road.origin < -8192 || road.origin > 8192) return false;
    header = h;
    return true;
}

bool loadReplayBoxes(const void* lump, size_t size) {
    const auto* p = static_cast<const unsigned char*>(lump);
    uint32_t magic;
    if (size < sizeof(magic)) return false;
    memcpy(&magic, p, sizeof(magic));
    if (magic != boxesMagic) return false;
    p += sizeof(magic);
    size -= sizeof(magic);
    std::array<BoxRange, 1536> ranges{};
    std::vector<COLLISION_PACKET> decoded;
    static_assert(sizeof(COLLISION_PACKET) == 20);
    while (size) {
        uint32_t fields[2];
        if (size < sizeof(fields)) return false;
        memcpy(fields, p, sizeof(fields));
        p += sizeof(fields);
        size -= sizeof(fields);
        const unsigned model = fields[0], count = fields[1];
        if (model >= ranges.size() || ranges[model].count || !count || count > size / sizeof(COLLISION_PACKET))
            return false;
        const size_t start = decoded.size(), bytes = size_t(count) * sizeof(COLLISION_PACKET);
        decoded.resize(start + count);
        memcpy(decoded.data() + start, p, bytes);
        ranges[model] = {start, int(count)};
        p += bytes;
        size -= bytes;
    }
    modelBoxes = ranges;
    packets.swap(decoded);
    return true;
}

const COLLISION_PACKET* replayBoxes(int model, int& count) {
    if (unsigned(model) >= modelBoxes.size() || !modelBoxes[model].count) return nullptr;
    const auto& range = modelBoxes[model];
    count = range.count;
    return packets.data() + range.first;
}

bool haveGround() {
    return header.width != 0;
}

bool trafficPoint(int targetX, int targetZ, unsigned index, TrafficPoint& out) {
    if (!haveGround()) return false;
    // GetPingPoints walks the distinct rounded offsets of a 19-cell ring.
    // Its origin is half a cell west of the wheel lookup's grid origin.
    const int midX = int(header.width) * 750, midZ = int(header.height) * 750;
    const int cx = (midX + targetX) / 1500, cz = (midZ - targetZ) / 1500;
    int prevX = 0, prevZ = 0;
    for (int angle = 0; angle < 4096; angle += 32) {
        const int dx = FIXEDH(19 * RSIN(angle)), dz = FIXEDH(19 * RCOS(angle));
        if (dx == prevX && dz == prevZ) continue;
        prevX = dx;
        prevZ = dz;
        const int x = cx + dx, z = cz + dz;
        if (unsigned(x) >= header.width || unsigned(z) >= header.height) continue;
        const auto& t = tiles[x + z * header.width];
        if (t.road == -1) continue;
        if (!index--) {
            out = {1500 * x - midX, midZ - 1500 * z, t.road, int(t.value >> 30) * 1024,
                   unsigned(t.road) < roadOrigins.size() ? &roadOrigins[t.road] : nullptr};
            return true;
        }
    }
    return false;
}

int groundContact(int x, int z, int* normal, int& height) {
    if (!header.width) return 0;
    int u = x + (int(header.width) + 1) * 750;
    int v = (int(header.height) + 1) * 750 - z;
    const int cx = u / 1500, cz = v / 1500;
    normal[0] = normal[2] = height = 0;
    normal[1] = 4096;
    if (unsigned(cx) >= header.width || unsigned(cz) >= header.height) return 4096;
    const uint32_t tile = tiles[cx + cz * header.width].value;
    const auto& model = models[(tile >> 16) & 1023];
    height = -int(int16_t(tile & 0xfff8)); // low three bits are road attributes on PS1
    bool found = false;
    if (model.count) {
        int a = u % 1500 - 750, b = v % 1500 - 750;
        const bool swapAxes = tile & (1u << 30), flip = tile & (1u << 31);
        u = swapAxes ? b : a;
        v = swapAxes ? a : -b;
        if (flip) {
            u = -u;
            v = -v;
        }
        for (unsigned j = 0; j < model.count; ++j) {
            const auto& p = polygons[model.first + j];
            if (!contains(p, u, v)) continue;
            height += int((int64_t(u) * p.a + int64_t(v) * p.c) / 4096) - p.d;
            normal[0] = swapAxes ? p.c : p.a;
            normal[1] = p.b;
            normal[2] = swapAxes ? -p.a : p.c;
            if (!flip) {
                normal[0] = -normal[0];
                normal[2] = -normal[2];
            }
            found = true;
            break;
        }
    }
    // The flat surface below Fort Point is a special case in the SF executable.
    if (!found && GameLevel == CITY_FRISCO && x > -345000 && x < -328500 && z > 250500 && z < 267000)
        height = -1500;
    if (model.flags & GroundModel::grass) {
        height += RSIN((u + v) * 2) >> 9;
        return 2048;
    }
    return 4096;
}
} // namespace Driver1
