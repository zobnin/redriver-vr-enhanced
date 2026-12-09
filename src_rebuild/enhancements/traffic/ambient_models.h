#pragma once
#include "city_gpu.h"

// Contiguous reserved slots in the city mesh table, populated from the player's disc.
enum QuestTrafficModel { trafficPlane, trafficBoat, trafficHelicopter, trafficPatrol, trafficRotor, trafficModelCount };
void QuestAppendTrafficModels(std::vector<CityVertex> &vertices, std::array<const char *, 128> &pages,
                              int firstFreePage, CityMesh *traffic);
