#pragma once
#include <array>
#include <cstdint>
struct CityMesh;
constexpr float questSearchlightRadius = 6.f; // Metres at the tracked road surface.
struct HelicopterBeam {
    std::array<float, 3> origin, target; // World units, Y down.
    float strength;
    std::array<float, 3> wallNormal{};
    float wallDistance{}; // Metres from the source along the normal, zero for an unobstructed cone.
};
void QuestResetHelicopters(uint32_t seed);
void QuestStepHelicopters(bool civilianAvailable, bool patrolAvailable);
void QuestPrepareHelicopters(float fraction);
void QuestPlaceHelicopters(CityMesh *traffic);
const HelicopterBeam *QuestHelicopterSearchlight();
void QuestDrawSearchlightShaft();
