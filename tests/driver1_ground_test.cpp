#include "driver2.h"
#include "C/mission.h"
#include "driver1/ground.h"
#include "driver1/model_instance.h"
#include "driver1/runtime/surface.h"
#include "driver1_ground_edges.h"
#include "gte/rcossin_tbl.h"
#include <array>
#include <cstdio>
#include <vector>

int GameLevel = CITY_MIAMI;
using namespace Driver1;

template<class T>
static void append(std::vector<unsigned char>& data, const T& v) {
    auto p = reinterpret_cast<const unsigned char*>(&v);
    data.insert(data.end(), p, p + sizeof v);
}

static std::vector<unsigned char> surface(uint32_t tile, const GroundPolygon& poly, unsigned run = 4) {
    std::vector<unsigned char> data;
    append(data, GroundHeader{groundMagic, 2, 2, 1, 1});
    std::array<GroundModel, 1024> models{};
    models[1].count = 1;
    append(data, models);
    append(data, poly);
    append(data, GroundRun{run, tile, -1});
    return data;
}

static bool contact(int x, int z, int expectedHeight, int nx, int nz) {
    int n[3], h;
    return groundContact(x, z, n, h) == 4096 && h == expectedHeight &&
           n[0] == nx && n[1] == 4096 && n[2] == nz;
}

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "Failed at line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

int main() {
    // Miami's rectangular road tiles meet at right angles at a junction.
    const EdgeSpan longEdge{-795, 795, 0, 0}, shortEdge{-772, 772, 0, 0};
    CHECK(groundEdgeFlags(0, {longEdge}, {shortEdge}) == 1);
    CHECK(groundEdgeFlags(3, {shortEdge}, {longEdge}) == 8);
    CHECK(groundEdgeFlags(0, {longEdge}, {}) == 0);
    CHECK(groundEdgeFlags(0, {longEdge}, {{-772, 772, 0, 30}}) == 0);
    CHECK(groundEdgeFlags(0, {longEdge}, {{-772, -24, 0, 0}, {24, 772, 0, 0}}) == 0);
    CHECK(groundEdgeFlags(0, {longEdge}, {{0, 772, 0, 0}, {-772, 0, 0, 0}}) == 1);

    // Both faces of an IVIEW slab move together regardless of face order.
    const EdgeSpan floor{-780, 780, 0, 0}, ceiling{-780, 780, -750, -750};
    CHECK(groundEdgeFlags(2, {floor, ceiling}, {ceiling, floor}) == 4);
    CHECK(groundEdgeFlags(1, {floor, ceiling}, {floor}) == groundBehind);
    CHECK(groundEdgeFlags(1, {ceiling}, {floor}) == 0);

    // Where the raised kerb ends, keep its geometry and separate the flush asphalt.
    const EdgeSpan asphalt{-669, 772, 0, 0}, kerb{-772, -721, -138, -138};
    CHECK(groundEdgeFlags(1, {asphalt, kerb}, {asphalt, kerb}) == 2);
    CHECK(groundEdgeFlags(1, {asphalt, kerb}, {longEdge}) == groundBehind);
    CHECK(groundEdgeFlags(3, {longEdge}, {asphalt, kerb}) == 0);

    // Los Angeles has an area road tile pointing to a textured instance of ROADR1.
    std::array<MODEL, 3> road{};
    road[0].instance_number = -1;
    road[1].instance_number = 0;
    road[2].instance_number = 1;
    auto modelAt = [&](int index) { return &road[index]; };
    CHECK(geometryOwner(2, 3, modelAt) == 0);
    road[0].instance_number = 1;
    CHECK(geometryOwner(2, 3, modelAt) == -1);
    road[1].instance_number = 3;
    CHECK(geometryOwner(2, 3, modelAt) == -1);

    GroundPolygon slope{{{-250,-250},{-250,250},{250,250},{250,-250}},1024,4096,2048,-7,4};
    const unsigned tile = (1u << 16) | 0xfffb; // signed height -8, with three attribute bits
    auto data = surface(tile, slope);
    CHECK(loadGround(data.data(), data.size()));
    CHECK(contact(128, 64, 79, -1024, -2048));
    CHECK(contact(251, 64, 8, 0, 0));
    data = surface(tile | (1u << 30), slope);
    CHECK(loadGround(data.data(), data.size()));
    CHECK(contact(128, 64, 63, -2048, 1024));
    data = surface(tile | (1u << 31), slope);
    CHECK(loadGround(data.data(), data.size()));
    CHECK(contact(128, 64, -49, 1024, 2048));

    slope.numVertices = 3;
    slope.xz[2][1] = -250;
    data = surface(tile, slope);
    CHECK(loadGround(data.data(), data.size()));
    CHECK(contact(-30, -20, -2, -1024, -2048));
    CHECK(contact(30, 20, 8, 0, 0));

    std::vector<unsigned char> boxes;
    append(boxes, boxesMagic);
    append(boxes, uint32_t(327));
    append(boxes, uint32_t(1));
    COLLISION_PACKET packet{};
    packet.xsize = 170;
    append(boxes, packet);
    CHECK(loadReplayBoxes(boxes.data(), boxes.size()));
    int count = 0;
    CHECK(loadGround(data.data(), data.size()));
    auto box = replayBoxes(327, count);
    CHECK(box && count == 1 && box->xsize == 170);
    CHECK(!loadReplayBoxes(boxes.data(), boxes.size() - 1));
    data = surface(tile, slope, 5);
    CHECK(!loadGround(data.data(), data.size()) && !haveGround());

    data.clear();
    append(data, GroundHeader{groundWithRoadOrigins, 64, 64, 1, 0});
    append(data, std::array<GroundModel, 1024>{});
    append(data, GroundRun{64 * 64, 0, 0});
    append(data, SpawnRoad{-21, 7, {-27, -29}, {2, 1}, 1, 0});
    CHECK(loadGround(data.data(), data.size()));
    TrafficPoint ping{};
    CHECK(trafficPoint(0, 0, 0, ping) && ping.x == 0 && ping.z == -28500);
    CHECK(ping.source && ping.source->id == 7 && ping.source->firstLane[1] == -29);
    CHECK(!loadGround(data.data(), data.size() - sizeof(SpawnRoad)));
    clearGround();
    CHECK(!replayBoxes(327, count));
    return 0;
}
