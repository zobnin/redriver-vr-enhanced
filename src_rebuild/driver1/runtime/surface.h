#pragma once
#include <cstddef>

struct COLLISION_PACKET;

namespace Driver1 {
struct SpawnRoad;
bool loadReplayBoxes(const void* lump, size_t size);
const COLLISION_PACKET* replayBoxes(int model, int& count);
struct TrafficPoint {
    int x, z, road, heading;
    const SpawnRoad* source;
};
bool haveGround();
bool trafficPoint(int targetX, int targetZ, unsigned index, TrafficPoint& out);
void clearGround();
bool loadGround(const void* lump, size_t size);
// Y increases upwards in handling space. Returns the original tyre friction,
// or zero for a level imported before the native surface data was retained.
int groundContact(int x, int z, int* normal, int& height);
} // namespace Driver1
