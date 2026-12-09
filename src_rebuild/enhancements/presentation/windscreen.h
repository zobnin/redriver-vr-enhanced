#pragma once

#include <array>
#include <vector>
#include "world_quad.h"

namespace Windscreen {
struct UV { float x, y; };
struct Triangle {
    std::array<int,3> vertex;
    UV origin, ab, ac;
    float inverseArea;
    UV weights(UV p) const;
};
struct Glass {
    std::vector<Triangle> faces;
    float height{}, length{};
    std::array<UV,2> pivots{};
    void add(std::array<int,3> vertices, UV a, UV b, UV c);
    void fitWipers();
};
struct Vertex { QuestEyePoint eye; UV shape; };
void forget(const Glass& glass);
void step(const Glass* glass, int car, int rainIntensity, bool restart);
using DrawBlade = void (*)(QuestEyePoint,QuestEyePoint,QuestEyePoint);
void project(const Glass& glass, const QuestEyePoint* eyeVertices, QuestEyePoint glassOffset, float fraction,
             std::vector<Vertex>& drops, DrawBlade drawBlade);
}
