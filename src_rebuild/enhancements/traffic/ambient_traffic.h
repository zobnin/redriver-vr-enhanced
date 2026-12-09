#pragma once
#include <cstdint>
struct CityMesh;
void QuestResetTraffic(uint32_t seed, bool enabled);
void QuestStepTraffic();
void QuestPlaceTraffic(CityMesh *traffic);
void QuestDrawTrafficTrails();
void QuestTrafficAssetsReady(const CityMesh *traffic);
