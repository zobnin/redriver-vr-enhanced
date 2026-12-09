#pragma once

#include <array>

namespace CityTrees {
// Each row is also one vertex-shader uniform. Both renderers use exactly
// these height, crown width, lean and wind response coefficients.
struct Shape { float height, width, lean, flex; };
static_assert(sizeof(Shape) == 4 * sizeof(float));

// Both the streamed models and the city/shadow batches select from this
// table. Rebuild it before a city's GPU resources and placements are created.
extern std::array<Shape, 64> shapes;
void configure(int percent);
int yaw(int x, int z, int original);

unsigned style(int city, int x, int z, int model, bool grass, bool fullyLit);
} // namespace CityTrees
