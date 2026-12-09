#pragma once

#include <array>

// Include after driver2.h. Colours and radii are shared by the road and local object lighting.
enum class StreetLampKind { Warm, Amber, Cool };
constexpr float streetLampStyles[][4] = {{1, .85f, .65f, 16}, {1, .78f, .16f, 5}, {.93f, .94f, 1, 10}};
inline StreetLampKind QuestStreetLampKind(int type) {
    return type == 2 ? StreetLampKind::Amber : StreetLampKind::Warm;
}
std::array<float, 3> QuestLampSocket(const CELL_OBJECT& object, int x, int y, int z, int yaw);
void QuestResetStreetLamps();
void QuestIndexStreetLamps(CELL_OBJECT& object, int region, int packedIndex);
void QuestUploadStreetLamps();
void QuestUpdateStreetLamps();
bool QuestCityLampsOn();
