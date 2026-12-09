#pragma once
#include <cstdint>

namespace Driver1 {
// Stored in the in-memory ROADSURF lump of an imported level, little endian.
constexpr uint32_t boxesMagic = 0x31425844; // DXB1: model index, packet count, original 20-byte packets
constexpr uint32_t groundMagic = 0x31475344; // DSG1
constexpr uint32_t groundWithRoadOrigins = 0x32475344; // DSG2 appends the PS1 lane geometry for each straight
struct SpawnRoad {
    int16_t origin;
    uint16_t id;
    int16_t firstLane[2]; // lateral cell at the median for each direction
    uint8_t lanes[2], parking, reserved;
};
static_assert(sizeof(SpawnRoad) == 12);
struct GroundHeader {
    uint32_t magic, width, height, runs, polys;
};
struct GroundModel {
    uint32_t first;
    uint16_t count, flags;
    enum { grass = 1, water = 2 };
};
struct GroundPolygon {
    int32_t xz[4][2], a, b, c, d, numVertices;
};
struct GroundRun {
    uint32_t length, tile;
    int32_t spawnRoad; // D2 straight index, -2 for a parked-car tile, -1 elsewhere
};
static_assert(sizeof(GroundHeader) == 20 && sizeof(GroundModel) == 8 &&
              sizeof(GroundPolygon) == 52 && sizeof(GroundRun) == 12);
}
