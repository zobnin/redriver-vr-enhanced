#pragma once
#include "city_gpu.h"

// Contiguous reserved slots in the city mesh table, populated from the player's disc.
enum QuestTrafficModel { trafficPlane, trafficBoat, trafficHelicopter, trafficPatrol, trafficRotor, trafficModelCount };
void QuestAppendTrafficModels(std::vector<CityVertex> &vertices, std::array<const char *, 128> &pages,
                              int firstFreePage, CityMesh *traffic);
// Driver 1 models used by the ambient traffic. The city atlas keeps them although the map places none.
constexpr const char *questNativeTrafficModels[] = {"BOEING", "SPEEDBOAT", "HELICOPTER"};
// Draws one of the city's own models, such as a Driver 1 boat or aircraft, this frame.
void QuestPlaceCityModel(int type, const CityInstance &placement);
// World units per Driver 2 unit: Driver 1 cities are built at 375 units a metre.
float QuestTrafficScale();
